/* See outputs.h. The steps are those of examples/bars/bars.c in the C SDK. */
#define _POSIX_C_SOURCE 200809L
#include "outputs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "login.h"

#ifdef QS_SOPHIA_OUTPUT_BAR

enum { RETRY_MS = 1000, MAX_TARGETS = 64, SOURCES = SOPHIA_OB_MAX_SOURCES };
enum { CREATE = 1, RELEASE = 3 };
enum { BAR = SOPHIA_OB_BAR, POPOUT = SOPHIA_OB_POPOUT };
enum { GRANTED = 1, INVALIDATED = 4 };
enum { PREPARED = 1, PRESENTED = 2 };
enum { INVOKED = 1, DISMISSED = 2, CANCELLED = 3 };
enum { ACCEPTED = 2 };

struct scene {
	uint64_t generation;
	uint32_t count;
	struct qs_sophia_target targets[MAX_TARGETS];
};
/* The bar that uses a source. */
struct bar {
	uint64_t binding, request, retry_at;
	uint32_t reserve;
	int dirty, hiding; /* the last frame sent takes the popout down */
	/* The role of what is painted and not yet offered, of what is lent, and of the
	 * last one painted, or 0. */
	uint32_t filled, lent, last;
	uint64_t allocation; /* of what is painted */
	struct scene sent, shown;
};

static const uint32_t surfaces[SOURCES] = {QS_SOPHIA_BAR, QS_SOPHIA_BAR_2, QS_SOPHIA_BAR_3};
static struct sophia_ss* session;
static struct qs_sophia_host host;
static uint32_t thickness, source_count;
static uint8_t* const* sources;
static int fetching;
/* NULL until the session is ready. */
static struct sophia_ob* ob;
static struct bar bars[SOURCES];
/* What the host was told of each source. No binding means that it has no output. */
static struct qs_sophia_output told[SOURCES];
/* The popout to show, and the one on its way, open or closing. */
static struct qs_sophia_popout wanted;
static struct {
	uint64_t id, binding, request, allocation;
	int dirty, closing, ended;
} popout;
/* The set of workspaces that the host has, and a click that asks for one of them. */
static uint64_t workspaces_generation, activation;
static uint64_t tickets[SOPHIA_SS_SLOTS];
static unsigned ticket_count;
static struct {
	uint64_t generation, qid;
	int due;
} objects[SOPHIA_SF_OBJECT_KINDS + 1];

/* 1 if it went, 0 if it must wait, or -1. */
static int took(int status, const uint64_t* ticket) {
	if (status == SOPHIA_9P_BUSY) return 0;
	if (status || ticket_count == SOPHIA_SS_SLOTS) return fail("a record was not valid");
	tickets[ticket_count++] = *ticket;
	return 1;
}
static int check_tickets(void) {
	unsigned i = 0;
	while (i < ticket_count) {
		enum sophia_ss_outcome outcome;
		if (sophia_ss_outcome(session, tickets[i], &outcome, NULL)) return fail("a record was lost");
		if (outcome == SOPHIA_SS_SUBMITTED) tickets[i] = tickets[--ticket_count];
		else if (outcome == SOPHIA_SS_ADMITTED_LOCAL || outcome == SOPHIA_SS_IN_FLIGHT) i++;
		else return fail("Session did not take a record");
	}
	return 0;
}

/* What is held on this binding in this role. */
static int held(uint64_t binding, uint32_t role, struct sophia_ob_target* out) {
	return binding && sophia_ob_held(ob, binding, role, out);
}
static int holds_bar(uint64_t binding) {
	struct sophia_ob_target t;
	return held(binding, BAR, &t);
}
/* Still Bound, as far as all that was announced says. Otherwise what Session refuses
 * for it is no error. */
static int bound(uint64_t binding) {
	struct sophia_ob_binding row;
	uint32_t i;
	if (!sophia_ob_current(ob)) return 0;
	for (i = 0; sophia_ob_get_binding(ob, i, &row); i++)
		if (row.binding_generation == binding) return row.state == SOPHIA_OB_BOUND;
	return 0;
}
/* The bar that the host knows by this binding, or NULL. */
static struct bar* with_binding(uint64_t binding) {
	uint32_t i;
	for (i = 0; i < SOURCES; i++)
		if (binding && bars[i].binding == binding && told[i].binding == binding) return &bars[i];
	return NULL;
}
static int same(const struct sophia_ob_name* a, const struct sophia_ob_name* b) {
	return a->id == b->id && a->generation == b->generation;
}

static void popout_closed(uint64_t id) {
	if (!id) return;
	if (wanted.id == id) wanted.id = 0;
	host.closed(host.self, id);
}

static const struct sophia_sf_content_output_facts_entry* facts(uint64_t output) {
	const struct sophia_sf_outputs* o = sophia_ob_outputs(ob);
	uint32_t i;
	for (i = 0; o && i < o->output_count; i++)
		if (o->outputs[i].output_id == output) return &o->outputs[i];
	return NULL;
}

/* Tell the host which outputs have a bar, once both files agree. */
static void tell(void) {
	struct qs_sophia_output now[SOURCES], list[SOURCES];
	struct sophia_ob_binding row;
	uint32_t i, count = 0;
	if (!sophia_ob_current(ob)) return;
	memset(now, 0, sizeof now);
	for (i = 0; sophia_ob_get_binding(ob, i, &row); i++) {
		const struct sophia_sf_content_output_facts_entry* o = facts(row.output_id);
		if (row.state != SOPHIA_OB_BOUND || !o) continue;
		now[row.source - 1] = (struct qs_sophia_output) {
		    .surface = surfaces[row.source - 1],
		    .id = row.output_id,
		    .binding = row.binding_generation,
		    .width = (uint32_t) ((uint64_t) o->local_width * o->scale_numerator / o->scale_denominator),
		    .height =
		        (uint32_t) ((uint64_t) o->local_height * o->scale_numerator / o->scale_denominator),
		    .scale = (double) o->scale_numerator / o->scale_denominator
		};
	}
	for (i = 0; i < SOURCES && now[i].binding == told[i].binding; i++)
		;
	if (i == SOURCES) return;
	memcpy(told, now, sizeof told);
	for (i = 0; i < SOURCES; i++)
		if (told[i].binding) list[count++] = told[i];
	host.outputs(host.self, list, count);
}

static int workspaces(const struct sophia_sf_indicators* v) {
	enum { MOST = 256, STATUS_BYTES = 46, ENTRY_BYTES = 66 };
	static struct qs_sophia_workspace list[MOST];
	const uint8_t* row = v->rows + (size_t) v->status_count * STATUS_BYTES;
	uint32_t i, count = 0;
	for (i = 0; i < v->indicator_count && i < MOST; i++, row += ENTRY_BYTES) {
		struct sophia_sf_indicator_entry e;
		if (sophia_sf_indicator_entry_decode(row, &e)) return fail("a workspace was not valid");
		list[count++] = (struct qs_sophia_workspace) {
		    e.indicator,
		    e.action,
		    e.state_bits,
		    (const char*) e.label.data,
		    e.label.size,
		    e.output_id
		};
	}
	workspaces_generation = v->generation;
	host.workspaces(host.self, list, count);
	return 0;
}

static int fetch(void) {
	const struct sophia_sf_record* o;
	int kind, status;
	if (fetching) {
		status = sophia_ss_object_result(session, &o);
		if (status == SOPHIA_9P_BUSY) return 0;
		/* AGAIN: a newer one replaced it, and its own announcement follows. */
		if (status && status != SOPHIA_9P_AGAIN) return fail("an object could not be read");
		fetching = 0;
		if (!status && o->header.kind == SOPHIA_SF_INDICATORS && workspaces(&o->value.indicators))
			return -1;
	}
	tell();
	for (kind = SOPHIA_SF_LIMITS; kind <= (int) SOPHIA_SF_OBJECT_KINDS; kind++) {
		if (!objects[kind].due) continue;
		status = sophia_ss_object(session, (uint16_t) kind, objects[kind].generation, objects[kind].qid);
		if (status == SOPHIA_9P_BUSY) return 0;
		if (status) return fail("an object could not be asked for");
		objects[kind].due = 0;
		fetching = 1;
		return 0;
	}
	return 0;
}

/* A workspace's id is Sophia's, and may equal one of our own. The generation keeps
 * the two apart, as each is only ever used for one kind. */
static uint64_t target_generation(const struct qs_sophia_target* t) { return t->action ? 2 : 1; }
static uint64_t target_action(const struct qs_sophia_target* t) { return t->action ? t->action : 1; }

/* 1 when the answer must wait for room. */
static int click(const struct sophia_sf_action* a) {
	const int on_popout = popout.allocation && popout.allocation == a->allocation_id;
	const int dismissed = on_popout && a->kind == DISMISSED;
	const struct qs_sophia_target* target = NULL;
	const struct bar* v = NULL;
	struct sophia_ob_stream s;
	uint64_t ticket;
	uint32_t i;
	int accepted, status;
	if (a->kind == CANCELLED) return 0; /* Session withdrew it. */
	if (on_popout) v = popout.closing ? NULL : with_binding(popout.binding);
	for (i = 0; !on_popout && !v && i < SOURCES; i++) {
		struct sophia_ob_target t;
		if (held(bars[i].binding, BAR, &t) && t.allocation_id == a->allocation_id
		    && t.allocation_generation == a->allocation_generation)
			v = with_binding(bars[i].binding);
	}
	for (i = 0; v && !target && i < v->shown.count; i++) {
		const struct qs_sophia_target* t = &v->shown.targets[i];
		if ((t->surface == QS_SOPHIA_POPOUT) == on_popout && t->id == a->target_id
		    && target_generation(t) == a->target_generation && target_action(t) == a->action_id)
			target = t;
	}
	accepted = target && a->kind == INVOKED && !a->reason
	        && a->candidate_generation == v->shown.generation
	        && sophia_ob_get_stream(ob, v->binding, &s) && a->presentation_epoch == s.presentation_epoch;
	/* One workspace at a time: the call names the click that it follows. */
	if (accepted && target->action && activation) return 1;
	status = sophia_ob_answer(ob, a->event_id, accepted || dismissed, &ticket);
	if (status == SOPHIA_9P_AGAIN) return 0; /* Session withdrew it before this answer. */
	if ((status = took(status, &ticket)) <= 0) return status ? -1 : 1;
	if (dismissed) {
		popout.closing = 1;
		popout_closed(popout.id);
		return 0;
	}
	fprintf(
	    stderr,
	    "quickshell-sophia: click output %llu target %llu %s\n",
	    (unsigned long long) a->output_id,
	    (unsigned long long) a->target_id,
	    accepted ? "accepted" : "stale"
	);
	if (accepted && target->action) activation = a->event_id;
	else if (accepted) host.click(host.self, a->candidate_generation, a->target_id);
	return 0;
}

/* Sophia takes the request for a workspace only after the click that made it was
 * consumed. */
static int activate(void) {
	uint64_t ticket;
	int status;
	if (!activation) return 0;
	status = sophia_ob_activate(ob, activation, workspaces_generation, &ticket);
	if (status != SOPHIA_9P_AGAIN && (status = took(status, &ticket)) <= 0) return status;
	activation = 0;
	return 0;
}

uint32_t qs_outputs_pointer(void) {
	struct sophia_ob_limits l;
	uint32_t mask = 0;
	if (!ob || !sophia_ob_get_limits(session, &l) || !l.press) return 0;
	mask |= QS_SOPHIA_STEPS_VERTICAL | QS_SOPHIA_STEPS_HORIZONTAL;
	if (l.drag && l.drag_axis_steps) mask |= QS_SOPHIA_DRAG_X | QS_SOPHIA_DRAG_Y;
	return mask;
}
/* The SDK has checked each record against the ones before it. */
static int pointer(void) {
	struct sophia_ob_pointer e;
	struct sophia_ob_limits l;
	if (!sophia_ob_get_pointer(ob, &e) || !sophia_ob_get_limits(session, &l))
		return fail("a pointer record could not be read");
	switch (e.kind) {
	case SOPHIA_OB_EVENT_PRESS: host.press(host.self, e.candidate_generation, e.target_id); return 0;
	case SOPHIA_OB_EVENT_DRAG:
		host.drag(host.self, (double) e.x / l.drag_axis_steps, (double) e.y / l.drag_axis_steps);
		return 0;
	case SOPHIA_OB_EVENT_PRESS_END: host.release(host.self, e.outcome == 3); return 0;
	case SOPHIA_OB_EVENT_STEPS:
		host.steps(host.self, e.candidate_generation, e.target_id, e.vertical, e.horizontal);
		return 0;
	default: return 0; /* Nothing asks for hover. */
	}
}
static int acknowledge_pointer(void) {
	while (ticket_count < SOPHIA_SS_SLOTS) {
		uint64_t ticket;
		int status = sophia_ob_ack(ob, &ticket);
		if (status == SOPHIA_9P_AGAIN) return 0;
		if ((status = took(status, &ticket)) <= 0) return status;
	}
	return 0;
}

static int allocated(const struct sophia_sf_allocation_result* a) {
	uint32_t i;
	if (a->status == INVALIDATED) {
		if (popout.allocation && a->allocation_id == popout.allocation) {
			popout.closing = popout.ended = 1;
			popout_closed(popout.id);
			return 0;
		}
		for (i = 0; i < SOURCES; i++)
			if (bars[i].shown.generation && bound(bars[i].binding) && !holds_bar(bars[i].binding))
				return fail("Session took back a bar");
		return 0;
	}
	if (popout.request && popout.request == a->allocation_request_id) {
		popout.request = 0;
		/* Released, or refused because Session had already taken it back. */
		if (popout.allocation) popout.ended = 1;
		else if (a->status == GRANTED) {
			popout.allocation = a->allocation_id;
			if (popout.id == wanted.id)
				host.granted(host.self, QS_SOPHIA_POPOUT, a->pixel_width, a->pixel_height);
		} else {
			const uint64_t id = popout.id;
			fprintf(stderr, "quickshell-sophia: popout refused reason %u\n", a->reason);
			memset(&popout, 0, sizeof popout);
			popout_closed(id);
		}
		return 0;
	}
	for (i = 0; i < SOURCES; i++) {
		struct bar* v = &bars[i];
		if (!v->request || v->request != a->allocation_request_id) continue;
		v->request = 0;
		if (a->status != GRANTED)
			return bound(v->binding) ? fail("Session refused a bar its space") : 0;
		v->reserve = a->pixel_height < a->allowed_reservation_extent ? a->pixel_height
		                                                             : a->allowed_reservation_extent;
		fprintf(
		    stderr,
		    "quickshell-sophia: bar of output %llu granted %ux%u\n",
		    (unsigned long long) a->output_id,
		    a->pixel_width,
		    a->pixel_height
		);
		if (with_binding(v->binding))
			host.granted(host.self, surfaces[i], a->pixel_width, a->pixel_height);
		return 0;
	}
	return fail("an answer to no request");
}

/* The picture that was lent is not to be had. Paint it again, after a pause. */
static void not_lent(struct bar* v) {
	if (v->lent == POPOUT) popout.dirty = 1;
	else v->dirty = 1;
	v->lent = 0;
	v->retry_at = now_ms() + RETRY_MS;
}

static int status_of(const struct sophia_sf_resource_status* s) {
	uint32_t i;
	for (i = 0; i < SOURCES; i++) {
		struct sophia_ob_loan l;
		if (!bars[i].lent || !sophia_ob_get_loan(ob, i + 1, &l) || l.name.id != s->resource_id
		    || l.name.generation != s->resource_generation)
			continue;
		if (s->status == ACCEPTED) {
			bars[i].lent = 0;
			return 0;
		}
		fprintf(stderr, "quickshell-sophia: picture cancelled reason %u\n", s->reason);
		not_lent(&bars[i]);
	}
	return 0;
}

static int outcome(const struct sophia_sft_outcome* o) {
	/* In these events the facts are the binding. */
	struct bar* v = with_binding(o->facts_generation);
	if (!v || o->candidate.kind == PREPARED) return 0;
	if (o->candidate.kind != PRESENTED) {
		/* As at a lock. The picture is still good, so the same one goes again after a pause.
		 * The first frame without a closing popout need not wait for one. */
		fprintf(stderr, "quickshell-sophia: frame not shown reason %u\n", o->candidate.reason);
		if (v->hiding || !popout.closing || popout.binding != v->binding)
			v->retry_at = now_ms() + RETRY_MS;
		return 0;
	}
	if (!v->shown.generation)
		fprintf(
		    stderr,
		    "quickshell-sophia: presented the bar of output %llu with %u targets\n",
		    (unsigned long long) o->candidate.output_id,
		    v->sent.count
		);
	v->shown = v->sent;
	return 0;
}

static int refused(const struct sophia_sft_refused* r) {
	uint32_t i;
	for (i = 0; i < SOURCES; i++) {
		struct sophia_ob_stream s;
		if (!sophia_ob_get_stream(ob, bars[i].binding, &s) || s.stream_id != r->stream_id
		    || !bound(bars[i].binding))
			continue;
		if (r->request_kind != SOPHIA_SFT_COMMIT) return fail("Session refused a frame stream");
		fprintf(stderr, "quickshell-sophia: frame refused reason %u\n", r->reason);
		/* One that crossed the end of its stream goes again on the next. */
		if (s.open) bars[i].retry_at = now_ms() + RETRY_MS;
	}
	return 0;
}

/* 0, 1 to hear it again later, or -1. */
static int event(const struct sophia_sf_record* e) {
	switch (e->header.kind) {
	case SOPHIA_SF_OBJECT_PUBLISHED: {
		const struct sophia_sf_object_published* v = &e->value.object_published;
		if (v->object_kind > SOPHIA_SF_OBJECT_KINDS) return fail("an unknown object");
		objects[v->object_kind].generation = v->generation;
		objects[v->object_kind].qid = v->qid;
		objects[v->object_kind].due = 1;
		return 0;
	}
	case SOPHIA_SF_ALLOCATION_RESULT: return allocated(&e->value.allocation_result);
	case SOPHIA_SF_RESOURCE_STATUS: return status_of(&e->value.resource_status);
	case SOPHIA_SF_ACTION: return click(&e->value.action);
	case SOPHIA_OB_EVENT_HOVER:
	case SOPHIA_OB_EVENT_PRESS:
	case SOPHIA_OB_EVENT_PRESS_END:
	case SOPHIA_OB_EVENT_DRAG:
	case SOPHIA_OB_EVENT_STEPS: return pointer();
	case SOPHIA_SF_INDICATOR_ACTIVATION_OUTCOME:
		if (e->value.indicator_activation_outcome.status)
			fprintf(
			    stderr,
			    "quickshell-sophia: workspace not changed, status %u reason %u\n",
			    e->value.indicator_activation_outcome.status,
			    e->value.indicator_activation_outcome.reason
			);
		return 0;
	case SOPHIA_SFT_OUTCOME: return outcome(&e->value.frame.outcome);
	case SOPHIA_SFT_REFUSED: return refused(&e->value.frame.refused);
	default: return 0;
	}
}

static int request(const struct sophia_sf_allocation_request* want, uint64_t binding, uint64_t* id) {
	uint64_t ticket, given;
	int status = sophia_ob_request(ob, want, binding, &given, &ticket);
	if ((status = took(status, &ticket)) > 0) *id = given;
	return status;
}
/* Not zero. All sizes of session.h are in pixels, but the bar's thickness is not. */
static uint32_t logical(const struct sophia_sf_content_output_facts_entry* o, uint32_t pixels) {
	const uint64_t v = (uint64_t) pixels * o->scale_denominator / o->scale_numerator;
	return v ? (uint32_t) v : 1;
}

static int ask_bar(uint32_t i) {
	const struct sophia_sf_content_output_facts_entry* o = facts(told[i].id);
	struct sophia_sf_allocation_request want = {
	    .transaction = 1,
	    .operation = CREATE,
	    .role = BAR,
	    .edge = 1
	};
	if (!o || !sophia_ob_may_ask(ob, bars[i].binding)) return 0;
	want.desired_width = o->local_width;
	want.desired_height = thickness;
	return request(&want, bars[i].binding, &bars[i].request);
}

static int ask_popout(void) {
	const struct sophia_sf_limits* l = sophia_ss_limits(session);
	const struct sophia_sf_content_output_facts_entry* o;
	struct sophia_ob_stream s;
	struct sophia_ob_target t;
	struct sophia_sf_allocation_request want = {
	    .transaction = 1,
	    .operation = CREATE,
	    .role = POPOUT,
	    .edge = 1,
	    .anchor_width = 1
	};
	uint64_t binding;
	uint32_t i, gap;
	int status;
	for (i = 0; i < SOURCES && surfaces[i] != wanted.bar; i++)
		;
	binding = i < SOURCES && with_binding(bars[i].binding) ? bars[i].binding : 0;
	/* It names the frame that is on screen. */
	if (!held(binding, BAR, &t) || !sophia_ob_get_stream(ob, binding, &s) || !s.shown[0].id
	    || s.next[0].id || !(o = facts(t.output_id)))
		return 0;
	if (!wanted.width || !wanted.height || wanted.width > l->max_popout_extent_px
	    || wanted.height > l->max_popout_extent_px
	    || (uint64_t) wanted.width * wanted.height * 4 > l->max_resource_bytes)
	{
		fprintf(
		    stderr,
		    "quickshell-sophia: a popout of %ux%u is not possible\n",
		    wanted.width,
		    wanted.height
		);
		popout_closed(wanted.id);
		return 1;
	}
	/* It hangs from the whole height of the bar and starts where the anchor does. */
	gap = wanted.gap ? logical(o, wanted.gap) : 0;
	want.parent_id = t.allocation_id;
	want.parent_presentation_epoch = s.presentation_epoch;
	want.anchor_x = (int32_t) (wanted.x < t.width ? wanted.x : t.width - 1);
	want.anchor_height = t.height;
	want.margin_top = (int16_t) (gap < l->max_margin_logical ? gap : l->max_margin_logical);
	want.desired_width = logical(o, wanted.width);
	want.desired_height = logical(o, wanted.height);
	if ((status = request(&want, 0, &popout.request)) > 0) {
		popout.id = wanted.id;
		popout.binding = binding;
	}
	return status;
}

/* Off the screen first, then its pictures back, then its space. */
static int close_popout(void) {
	const struct sophia_sf_allocation_request want = {
	    .transaction = 1,
	    .operation = RELEASE,
	    .prior_id = popout.allocation
	};
	struct sophia_ob_stream s;
	struct sophia_ob_picture p;
	uint64_t ticket, after;
	if ((sophia_ob_get_stream(ob, popout.binding, &s) && (s.shown[1].id || s.next[1].id))
	    || popout.request)
		return 0;
	for (after = 0; sophia_ob_next_picture(ob, after, &p); after = p.name.id) {
		if (!p.retiring && p.role == POPOUT) {
			const int status = sophia_ob_retire(ob, p.name.id, &ticket);
			return took(status, &ticket);
		}
	}
	if (sophia_ob_popout_busy(ob)) return 0;
	if (!popout.ended) return request(&want, 0, &popout.request);
	memset(&popout, 0, sizeof popout);
	return 1;
}

/* The next frame of this bar, if there is something to show. */
static int show(uint32_t i) {
	struct bar* v = &bars[i];
	const int mine = popout.allocation && popout.binding == v->binding;
	static struct sophia_ob_area rows[MAX_TARGETS];
	static struct scene next;
	struct sophia_ob_target t;
	struct sophia_ob_stream s = {0}; /* As it is before the first one. */
	struct sophia_ob_picture p, q;
	struct sophia_ob_scene scene = {.binding_generation = v->binding, .areas = rows};
	const uint32_t may = qs_outputs_pointer();
	uint64_t ticket;
	uint32_t n, most = sophia_ss_limits(session)->max_candidate_targets;
	int status, on, open, with_popout;
	/* The places of the newest painting are only right for a frame once it is accepted. A
	 * popout that is asked for names the frame on screen. */
	open = sophia_ob_get_stream(ob, v->binding, &s) && !s.closed;
	if (!held(v->binding, BAR, &t) || v->filled || v->lent || s.next[0].id || now_ms() < v->retry_at
	    || (popout.request && !popout.allocation && popout.binding == v->binding))
		return 0;
	on = s.shown[0].id != 0;
	/* One changed picture in each frame. A closing popout goes first. */
	if (mine && popout.closing && s.shown[1].id) scene.change = SOPHIA_OB_HIDE_POPOUT;
	else if (sophia_ob_newest(ob, t.allocation_id, &p) && !same(&p.name, &s.shown[0]))
		scene.change = SOPHIA_OB_SHOW_BAR;
	else if (mine && !popout.closing && on && sophia_ob_newest(ob, popout.allocation, &q)
	         && !same(&q.name, &s.shown[1]))
		scene.change = SOPHIA_OB_SHOW_POPOUT;
	else return 0;
	/* Session closes a stream that idles. */
	if (!open) {
		status = sophia_ob_open(ob, v->binding, &ticket);
		return took(status, &ticket);
	}
	if (!s.open || !s.credit) return 0;

	with_popout = scene.change == SOPHIA_OB_SHOW_POPOUT
	           || (scene.change == SOPHIA_OB_SHOW_BAR && s.shown[1].id);
	if (most > MAX_TARGETS) most = MAX_TARGETS;
	next.generation = sophia_ob_last_candidate(ob) + 1;
	next.count = host.targets(
	    host.self,
	    surfaces[i],
	    next.generation,
	    v->shown.generation,
	    with_popout,
	    next.targets,
	    most
	);
	/* Those of the bar first. */
	for (n = 0; scene.area_count < next.count && n < 2 * next.count; n++) {
		const struct qs_sophia_target* from = &next.targets[n % next.count];
		const uint16_t at = from->surface == QS_SOPHIA_POPOUT;
		const uint32_t follows = from->action ? 0 : from->pointer & may;
		if (at != n / next.count) continue;
		rows[scene.area_count].target = (struct sophia_sf_content_target
		) {at,
		   1,
		   from->id,
		   target_generation(from),
		   target_action(from),
		   from->x,
		   from->y,
		   from->width,
		   from->height};
		rows[scene.area_count++].flags = (follows ? SOPHIA_OB_PRESS : 0)
		                          | (follows & QS_SOPHIA_DRAG_X ? SOPHIA_OB_DRAG_X : 0)
		                          | (follows & QS_SOPHIA_DRAG_Y ? SOPHIA_OB_DRAG_Y : 0)
		                          | (follows & QS_SOPHIA_STEPS_VERTICAL ? SOPHIA_OB_STEPS_VERTICAL : 0)
		                          | (follows & QS_SOPHIA_STEPS_HORIZONTAL ? SOPHIA_OB_STEPS_HORIZONTAL : 0);
	}
	scene.reservation_extent = v->reserve;
	status = sophia_ob_commit(ob, &scene, &ticket);
	if ((status = took(status, &ticket)) <= 0) return status;
	if (sophia_ob_last_candidate(ob) != next.generation) return fail("a frame has another number");
	v->sent = next;
	v->hiding = scene.change == SOPHIA_OB_HIDE_POPOUT;
	return 1;
}

/* Paints and lends the next picture of this source. */
static int draw(uint32_t i) {
	struct bar* v = &bars[i];
	struct sophia_ob_target t;
	uint8_t* pixels;
	int status;
	if (v->filled && !held(v->binding, v->filled, &t)) {
		/* It ended before its picture could go. */
		sophia_ob_abort(ob, v->allocation);
		v->filled = 0;
		return 1;
	}
	if (v->lent || (!v->filled && !held(v->binding, BAR, &t))) return 0;
	if (!v->filled) {
		struct sophia_ob_stream s = {0};
		struct sophia_ob_picture p;
		const int mine = popout.allocation && popout.binding == v->binding && !popout.closing;
		const int shown = sophia_ob_get_stream(ob, v->binding, &s);
		/* What was painted before goes on screen first. */
		const int bar = v->dirty
		             && (!sophia_ob_newest(ob, t.allocation_id, &p) || (shown && same(&p.name, &s.shown[0])));
		const int pop = mine && popout.dirty
		             && (!sophia_ob_newest(ob, popout.allocation, &p) || same(&p.name, &s.shown[1]));
		const uint32_t role = pop && (!bar || v->last != POPOUT) ? POPOUT : BAR;
		if ((!bar && !pop) || s.next[0].id || now_ms() < v->retry_at
		    || !with_binding(v->binding))
			return 0;
		pixels = held(v->binding, role, &t) ? sophia_ob_fill(ob, t.allocation_id) : NULL;
		if (!pixels) return 0; /* Session has not said where yet, or no name has come back. */
		host.paint(
		    host.self,
		    role == POPOUT ? QS_SOPHIA_POPOUT : surfaces[i],
		    pixels,
		    t.width,
		    t.height
		);
		if (role == POPOUT) popout.dirty = 0;
		else v->dirty = 0;
		v->filled = v->last = role;
		v->allocation = t.allocation_id;
	}
	status = sophia_ob_offer(ob, v->allocation);
	if (status == SOPHIA_9P_BUSY) return 0;
	if (status && status != SOPHIA_9P_AGAIN) return fail("a picture was not offered");
	v->lent = v->filled;
	v->filled = 0;
	if (status) not_lent(v); /* Its space has changed. */
	return 1;
}

/* 1 if anything was done. */
static int advance(void) {
	uint32_t i;
	int status = 0;
	for (i = 0; i < SOURCES && !status; i++) {
		struct bar* v = &bars[i];
		if (told[i].binding && v->binding != told[i].binding && !v->lent && !v->filled && !v->request) {
			memset(v, 0, sizeof *v);
			v->binding = told[i].binding;
		}
		if (with_binding(v->binding) && !v->request && !holds_bar(v->binding)) status = ask_bar(i);
	}
	for (i = 0; i < SOURCES && !status; i++) {
		/* The write of an offer was refused, so no event tells of it. */
		struct sophia_ob_loan l;
		if (bars[i].lent && sophia_ob_get_loan(ob, i + 1, &l) && !l.open) {
			if (sophia_ob_offer_error(ob) == EINVAL && bound(bars[i].binding))
				return fail("Session did not take a picture");
			not_lent(&bars[i]);
		}
		if (with_binding(bars[i].binding)) status = show(i);
		if (!status) status = draw(i);
	}
	if (popout.allocation && popout.id != wanted.id) popout.closing = 1;
	if (!status && popout.allocation && popout.closing) status = close_popout();
	if (!status && wanted.id && !popout.allocation && !popout.request) status = ask_popout();
	return status;
}

void qs_outputs_start(
    struct sophia_ss* s,
    const struct qs_sophia_host* h,
    uint32_t bar_thickness,
    uint8_t* const* from,
    uint32_t count
) {
	session = s;
	host = *h;
	thickness = bar_thickness;
	sources = from;
	source_count = count;
}

int qs_outputs_step(void) {
	const struct sophia_sf_record* e;
	int status = 0;
	if (!ob) {
		const size_t bytes = sophia_ob_storage_bytes();
		void* storage = malloc(bytes); /* As long as the session, and so the process. */
		if (!storage || sophia_ob_attach(&ob, session, sources, source_count, storage, bytes))
			return fail("the pixel sources are not those that Session grants");
	}
	if (check_tickets()) return -1;
	while (!sophia_ss_event(session, &e) && !(status = event(e)))
		if (sophia_ss_consume(session)) return fail("the connection ended");
	if (status < 0 || activate() < 0 || fetch() || acknowledge_pointer() < 0) return -1;
	while ((status = advance()) > 0)
		;
	if (status < 0) return -1;
	if (sophia_ss_ack(session) < 0) return fail("events could not be acknowledged");
	return 0;
}

uint64_t qs_outputs_retry(void) {
	const uint64_t now = now_ms();
	uint64_t first = 0;
	uint32_t i;
	for (i = 0; i < SOURCES; i++)
		if (bars[i].retry_at > now && (!first || bars[i].retry_at < first)) first = bars[i].retry_at;
	return first;
}

void qs_outputs_dirty(uint32_t surface) {
	uint32_t i;
	if (surface == QS_SOPHIA_POPOUT) popout.dirty = 1;
	for (i = 0; i < SOURCES; i++)
		if (surfaces[i] == surface) bars[i].dirty = 1;
}

void qs_outputs_popout(const struct qs_sophia_popout* next) {
	wanted = next ? *next : (struct qs_sophia_popout) {0};
}

#endif
