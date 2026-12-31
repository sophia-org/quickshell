/* See launcher.h. The order of the steps is that of Sophia's Bemenu, whose
 * files backend is the reference for this profile. */
#define _POSIX_C_SOURCE 200809L
#include "launcher.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <poll.h>

#include "login.h"
#include "sophia_shell_launcher.h"

enum { QUEUE = 65536, PICTURES = 2, PERMIT_MARGIN_MS = 20, TURN_MS = 50, RETRY_MS = 500 };
enum { TOP = 1 };
enum { GRANTED = 1 };
enum { TAKEN = 2, CANCELLED = 4 };
enum { PREPARED = 1, PRESENTED = 2, REJECTED = 3 };
enum { INVOKED = 1, DISMISSED = 2 };
enum { ACCEPT = 17 };
enum use { FREE, OFFERED, ACCEPTED, RETIRING };

/* What a picture was drawn for. It may be shown only while all of it holds. */
struct key {
	uint64_t opening, revision, catalog, facts, allocation, allocation_generation, version;
};
/* Sophia knows it by its place here, from 1, and by its generation, which counts
 * every loan of it. */
struct picture {
	enum use use;
	uint64_t generation;
	struct key key;
	struct qs_launcher_rows rows;
};

static struct qs_launcher_host host;
static struct sophia_ss session;
static struct sophia_ns native;
static struct sophia_ns_pull pull;
static struct sophia_sf_outputs outputs;
static struct {
	uint64_t generation, qid;
	int due;
} objects[SOPHIA_SF_INDICATORS + 1];
static struct picture pictures[PICTURES];
/* The picture that is lent, the one that Session decides on and the one on
 * screen, or -1. */
static int lent = -1, pending = -1, shown = -1;
static int running, ready, fetching, demanded, permitted;
/* All events were taken, and none waits for room to answer it. */
static int drained;
static uint64_t version, targets_generation;
/* The opening and the facts that space was asked for, and the space in use. */
static uint64_t asked_opening, asked_facts, bound_id, bound_generation;
static uint64_t retry_at;
static uint64_t tickets[SOPHIA_SS_SLOTS];
static unsigned ticket_count;

static int took(uint64_t ticket) {
	if (ticket_count == SOPHIA_SS_SLOTS) return fail("too many records are waiting");
	tickets[ticket_count++] = ticket;
	return 0;
}
static int check_tickets(void) {
	unsigned i = 0;
	while (i < ticket_count) {
		enum sophia_ss_outcome outcome;
		/* One that is no longer kept was settled long ago. */
		const int gone = sophia_ss_outcome(&session, tickets[i], &outcome, NULL);
		if (!gone && (outcome == SOPHIA_SS_REFUSED || outcome == SOPHIA_SS_DROPPED_UNSENT))
			return fail("Session did not take a record");
		if (gone || outcome == SOPHIA_SS_SUBMITTED) tickets[i] = tickets[--ticket_count];
		else i++;
	}
	return 0;
}

static struct key current(void) {
	const struct sophia_sf_native_opening* o = sophia_ns_opening(&native);
	const struct sophia_sf_allocation_result* a = sophia_ns_allocation(&native);
	struct key k = {0};
	if (!o || !a) return k;
	k.opening = o->opening;
	k.revision = sophia_ns_revision(&native);
	k.catalog = o->catalog_generation;
	k.facts = outputs.facts_generation;
	k.allocation = a->allocation_id;
	k.allocation_generation = a->allocation_generation;
	k.version = version;
	return k;
}
static int is_current(const struct picture* p) {
	const struct key k = current();
	return k.opening && !memcmp(&k, &p->key, sizeof k);
}

static int edit(void* user, const struct sophia_sf_native_input* v) {
	(void) user;
	return host.input(host.self, v->kind, (const char*) v->text.data, v->text.size);
}

static int outcome(const struct sophia_sf_candidate_outcome* v) {
	if (pending < 0) return fail("an outcome names no picture");
	if (v->kind == PREPARED) return 0;
	if (v->kind == PRESENTED && sophia_ns_presented(&native)) shown = pending;
	/* One that was overtaken by an edit is followed at once. */
	if (v->kind == REJECTED && is_current(&pictures[pending])) {
		fprintf(stderr, "quickshell-sophia: a picture was refused, reason %u\n", v->reason);
		retry_at = now_ms() + RETRY_MS;
	}
	pending = -1;
	return 0;
}

/* The loan is over, also when the launcher closed during it. */
static int settled(const struct sophia_sf_resource_status* v) {
	if (v->status != TAKEN && v->status != CANCELLED) return 0;
	if (lent < 0 || v->resource_id != (uint64_t) lent + 1
	    || v->resource_generation != pictures[lent].generation)
		return fail("a loan ended that was not made");
	pictures[lent].use = v->status == TAKEN ? ACCEPTED : FREE;
	if (v->status == CANCELLED && sophia_ns_opening(&native)
	    && pictures[lent].key.opening == sophia_ns_opening(&native)->opening)
		retry_at = now_ms() + RETRY_MS;
	lent = -1;
	return 0;
}

static int released(const struct sophia_sf_resource_released* v) {
	const int i = (int) v->resource_id - 1;
	if (i < 0 || i >= PICTURES || pictures[i].generation != v->resource_generation) return 0;
	if (i == pending || i == lent) return fail("a picture in use was given up");
	if (i == shown) shown = -1;
	pictures[i].use = FREE;
	return 0;
}

/* 0 when the event is done with, BUSY when there is no room for the answer. */
static int event(const struct sophia_ns_event* e) {
	const struct sophia_sf_record* r = e->record;
	uint64_t ticket = 0;
	int status = 0;
	switch (e->kind) {
	case SOPHIA_NS_EV_INPUT:
		/* Enter is Sophia's own: it starts what the shown picture selects. */
		status = sophia_ns_input_apply(&native, e->can_activate, edit, NULL, &ticket);
		if (status == SOPHIA_9P_BUSY) return status;
		return status ? fail("an input could not be answered") : 0;
	case SOPHIA_NS_EV_ACTION:
		if (!e->ack_owed) break;
		status = sophia_ns_action_ack(
		    &native,
		    e->can_activate || r->value.action.kind == DISMISSED ? 1 : 2,
		    e->can_activate,
		    &ticket
		);
		if (status == SOPHIA_9P_BUSY) return status;
		return status ? fail("a click could not be answered") : 0;
	case SOPHIA_NS_EV_OPENING:
		retry_at = 0;
		host.opened(host.self);
		break;
	case SOPHIA_NS_EV_CLOSED: host.closed(host.self); break;
	case SOPHIA_NS_EV_ALLOCATION:
		if (e->current && r->value.allocation_result.status == 2)
			fprintf(
			    stderr,
			    "quickshell-sophia: no space for the launcher, reason %u\n",
			    r->value.allocation_result.reason
			);
		break;
	case SOPHIA_NS_EV_PERMIT:
		if (e->current) demanded = permitted = r->value.frame_permit.state == GRANTED;
		break;
	case SOPHIA_NS_EV_CANDIDATE: status = outcome(&r->value.candidate_outcome); break;
	case SOPHIA_NS_EV_RESOURCE: status = settled(&r->value.resource_status); break;
	case SOPHIA_NS_EV_RESOURCE_RELEASED: status = released(&r->value.resource_released); break;
	case SOPHIA_NS_EV_OTHER:
		if (r->header.kind == SOPHIA_SF_OBJECT_PUBLISHED) {
			const struct sophia_sf_object_published* v = &r->value.object_published;
			if (v->object_kind < SOPHIA_SF_LIMITS || v->object_kind > SOPHIA_SF_INDICATORS) break;
			objects[v->object_kind].generation = v->generation;
			objects[v->object_kind].qid = v->qid;
			objects[v->object_kind].due = 1;
		}
		break;
	default: break;
	}
	if (status) return status;
	return sophia_ns_done(&native) ? fail("the connection ended") : 0;
}

static int install(const struct sophia_sf_catalog* c) {
	struct qs_launcher_app* list = calloc((size_t) c->entry_count + 1, sizeof *list);
	uint32_t i;
	if (!list) return fail("no memory for the applications");
	for (i = 0; i < c->entry_count; i++) {
		struct sophia_sf_catalog_entry e;
		if (sophia_sf_catalog_entry_at(c, i, &e)) {
			free(list);
			return fail("the applications could not be read");
		}
		list[i].slot = e.slot;
		list[i].available = e.available;
		list[i].label = (const char*) e.label.data;
		list[i].label_bytes = e.label.size;
		list[i].keywords = (const char*) e.keywords.data;
		list[i].keywords_bytes = e.keywords.size;
	}
	/* During an opening for an older catalog, the SDK lets no more pictures out
	 * until the next one. So these rows can never answer for the old ones. */
	host.catalog(host.self, list, c->entry_count);
	free(list);
	return sophia_ns_catalog(&native, c->generation) ? fail("the connection ended") : 0;
}

/* Everything announced is read, as Session waits for that. */
static int fetch(void) {
	const struct sophia_sf_record* o;
	int kind, status;
	if (fetching) {
		status = sophia_ss_object_result(&session, &o);
		if (status == SOPHIA_9P_BUSY) return 0;
		if (status && status != SOPHIA_9P_AGAIN) return fail("an object could not be read");
		fetching = 0;
		if (!status && o->header.kind == SOPHIA_SF_OUTPUTS) {
			outputs = o->value.outputs;
			if (sophia_ns_facts(&native, outputs.facts_generation)) return fail("the connection ended");
		}
		if (!status && o->header.kind == SOPHIA_SF_CATALOG && install(&o->value.catalog)) return -1;
	}
	for (kind = SOPHIA_SF_LIMITS; kind <= SOPHIA_SF_INDICATORS; kind++) {
		if (!objects[kind].due) continue;
		status =
		    sophia_ss_object(&session, (uint16_t) kind, objects[kind].generation, objects[kind].qid);
		if (status == SOPHIA_9P_BUSY) return 0;
		if (status) return fail("an object could not be asked for");
		objects[kind].due = 0;
		fetching = 1;
		return 0;
	}
	return 0;
}

static uint64_t least(uint64_t a, uint64_t b) { return a < b ? a : b; }

/* What Session would refuse is cut off: it gives an answer, not a smaller size. */
static int fit(
    const struct sophia_sf_content_output_facts_entry* o,
    uint64_t width,
    uint64_t height,
    struct sophia_ns_allocation_params* out
) {
	const struct sophia_sf_limits* l = sophia_ss_limits(&session);
	const uint64_t n = o->scale_numerator, d = o->scale_denominator;
	uint64_t area, slack, margin;
	if (!l || !n || !d) return -1;
	/* With a fractional scale, rounding outwards can add a pixel to each side. */
	slack = d > 1;
	area = o->local_width * n / d * (o->local_height * n / d);
	area = area / 100 * l->max_content_coverage_percent;
	area = least(area, least(l->max_resource_bytes, SOPHIA_PANEL_BYTES) / 4);
	width = least(width, least(l->max_width_px, l->max_popout_extent_px) - slack);
	height = least(height, least(l->max_height_px, l->max_popout_extent_px) - slack);
	width = least(width * d / n, o->local_width);
	if (!width) return -1;
	area /= width * n / d + 2 * slack;
	height = least(height, area > slack ? area - slack : 0);
	height = least(height * d / n, o->local_height);
	if (!height) return -1;
	margin = least((o->local_height - height) / 2, l->max_margin_logical);
	memset(out, 0, sizeof *out);
	out->edge = TOP;
	out->width = (uint32_t) width;
	out->height = (uint32_t) height;
	out->margin_top = (int16_t) margin;
	return 0;
}

/* Once for each opening: Session's answer would be the same again. */
static int ask(const struct sophia_ns_obligations* o) {
	const struct sophia_sf_native_opening* opening = sophia_ns_opening(&native);
	const struct sophia_sf_content_output_facts_entry* output = NULL;
	struct sophia_ns_allocation_params params;
	uint32_t width = 0, height = 0, i;
	uint64_t ticket = 0;
	int status;
	if (!opening || sophia_ns_allocation(&native) || o->allocation_due_ms || o->awaiting_invalidation
	    || o->needs_facts || o->needs_catalog || lent >= 0
	    || (asked_opening == opening->opening && asked_facts == outputs.facts_generation))
		return 0;
	for (i = 0; i < outputs.output_count && i < 16; i++)
		if (outputs.outputs[i].output_id == opening->output_id
		    && outputs.outputs[i].output_generation == opening->output_generation)
			output = &outputs.outputs[i];
	if (!output) return 0;
	host.size(host.self, &width, &height);
	if (!width || !height) return 0;
	if (!fit(output, width, height, &params)) {
		status = sophia_ns_allocate(&native, &params, now_ms(), &ticket);
		if (status == SOPHIA_9P_BUSY) return 0;
		if (status) return fail("space could not be asked for");
		if (took(ticket)) return -1;
	} else fprintf(stderr, "quickshell-sophia: the launcher does not fit on the output\n");
	asked_opening = opening->opening;
	asked_facts = outputs.facts_generation;
	return 0;
}

/* The loan belongs to one space. The last one was returned before this was asked for. */
static int bind_loan(void) {
	const struct sophia_sf_allocation_result* a = sophia_ns_allocation(&native);
	int status;
	if (a && (a->allocation_id != bound_id || a->allocation_generation != bound_generation)
	    && lent < 0 && asked_facts == outputs.facts_generation)
	{
		status = bound_id ? sophia_ns_pull_rebind(&native)
		                  : sophia_ns_pull_bind(&native, &pull, qs_login.source, SOPHIA_PANEL_BYTES);
		if (status == SOPHIA_9P_BUSY) return 0;
		/* Session starts the launcher again for the new place. */
		if (status == SOPHIA_LAUNCHER_PLACE_CHANGED) return fail("the output changed");
		if (status) return fail("the space given is not suitable");
		bound_id = a->allocation_id;
		bound_generation = a->allocation_generation;
	}
	return 0;
}

static int retire(void) {
	int i, status;
	for (i = 0; i < PICTURES; i++) {
		uint64_t ticket = 0;
		if (pictures[i].use != ACCEPTED || i == pending || is_current(&pictures[i])
		    || (i == shown && sophia_ns_presented(&native)))
			continue;
		status = sophia_ns_retire(&native, (uint64_t) i + 1, pictures[i].generation, &ticket);
		if (status == SOPHIA_9P_BUSY) return 0;
		if (status) return fail("a picture could not be given up");
		if (took(ticket)) return -1;
		pictures[i].use = RETIRING;
		if (i == shown) shown = -1;
	}
	return 0;
}

/* A new picture is due: the shown one is not of the newest edit, or it changed
 * without one. */
static int due(const struct sophia_ns_obligations* o) {
	return o->needs_candidate
	    || (!o->needs_catalog && !o->needs_facts && pending < 0 && shown >= 0
	        && sophia_ns_presented(&native) && sophia_ns_allocation(&native)
	        && !is_current(&pictures[shown]));
}

static int offer(const struct sophia_ns_obligations* o) {
	const struct sophia_sf_allocation_result* a = sophia_ns_allocation(&native);
	const void* pixels;
	uint8_t* source;
	struct picture* p = NULL;
	size_t bytes;
	int i, status;
	if (lent >= 0 || !sophia_ns_pull_ready(&native) || !drained || o->needs_facts || !due(o) || !a
	    || a->allocation_id != bound_id
	    || a->allocation_generation != bound_generation || asked_facts != outputs.facts_generation
	    || now_ms() < retry_at)
		return 0;
	for (i = PICTURES - 1; i >= 0; i--) {
		if (pictures[i].use == FREE) p = &pictures[i];
		else if (pictures[i].use != RETIRING && is_current(&pictures[i])) return 0;
	}
	if (!p) return 0;
	memset(&p->rows, 0, sizeof p->rows);
	pixels = host.paint(host.self, a->pixel_width, a->pixel_height, &p->rows);
	if (!pixels) return 0;
	i = (int) (p - pictures);
	bytes = (size_t) a->pixel_width * a->pixel_height * 4;
	source = sophia_ns_pull_fill(&native, bytes);
	if (!source) return fail("a picture could not be drawn");
	memcpy(source, pixels, bytes);
	status = sophia_ns_pull_offer(&native, (uint64_t) i + 1, p->generation + 1);
	if (status) {
		/* Without room for the request, draw again on a later turn. */
		sophia_ns_pull_abort(&native);
		return status == SOPHIA_9P_BUSY ? 0 : fail("a picture could not be lent");
	}
	p->generation++;
	p->key = current();
	p->use = OFFERED;
	lent = i;
	return 0;
}

static int show(const struct sophia_ns_obligations* o) {
	struct sophia_ns_scene scene;
	const struct qs_launcher_rows* rows;
	uint64_t ticket = 0, now = now_ms();
	uint32_t i;
	int next = -1, status;
	for (i = 0; i < PICTURES; i++)
		if (pictures[i].use == ACCEPTED && is_current(&pictures[i])) next = (int) i;
	if (next < 0 || !sophia_ns_pull_ready(&native) || pending >= 0 || !due(o) || now < retry_at) return 0;
	if (!demanded) {
		status = sophia_ns_demand(&native, 1, now, &ticket);
		if (status == SOPHIA_9P_BUSY) return 0;
		if (status) return fail("a frame could not be asked for");
		demanded = 1;
		permitted = 0;
		return took(ticket);
	}
	/* Session ends a permit that is not used, and then another can be asked for. */
	if (!permitted || o->permit_expires_ms <= now + PERMIT_MARGIN_MS) return 0;
	rows = &pictures[next].rows;
	memset(&scene, 0, sizeof scene);
	scene.placement_count = 1;
	scene.placements[0].resource_id = (uint64_t) next + 1;
	scene.placements[0].resource_generation = pictures[next].generation;
	scene.row_count = (uint16_t) rows->count;
	scene.selected = rows->selected;
	for (i = 0; i < rows->count; i++) {
		struct sophia_sf_content_target* t = &scene.targets[i];
		scene.rows[i] = rows->row[i].slot;
		t->target_id = i + 1;
		t->target_generation = targets_generation + 1;
		t->bounds_x = rows->row[i].x;
		t->bounds_y = rows->row[i].y;
		t->bounds_width = rows->row[i].width;
		t->bounds_height = rows->row[i].height;
	}
	status = sophia_ns_present(&native, &scene, now, &ticket);
	if (status == SOPHIA_9P_BUSY) return 0;
	if (status) return fail("a frame was not valid");
	targets_generation++;
	pending = next;
	demanded = permitted = 0;
	return took(ticket);
}

static int advance(void) {
	struct sophia_ns_obligations o;
	if (sophia_ns_obligations(&native, &o)) return fail("the connection ended");
	/* The edit was made and its answer lost. Nothing can put that right. */
	if (o.lost_acks) return fail("Session did not take an answer");
	return retire() || ask(&o) || bind_loan() || offer(&o) || show(&o) ? -1 : 0;
}

int qs_launcher_start(const struct qs_launcher_host* h) {
	const size_t bytes = sophia_ss_storage_bytes(MSIZE, QUEUE);
	struct sophia_ss_config config = {
	    .offer = sophia_launcher_hello(),
	    .profile = SOPHIA_SF_LAUNCHER,
	    .msize = MSIZE,
	    .queue_slots = 8,
	    .queue_bytes = QUEUE,
	    .object_capacity = SOPHIA_SF_MAX_RECORD
	};
	void* storage;
	if (running) return -1;
	host = *h;
	if (qs_login_start("launcher")) return -1;
	storage = malloc(bytes);
	config.object_storage = malloc(SOPHIA_SF_MAX_RECORD);
	if (!storage || !config.object_storage
	    || sophia_ss_open_attached(&session, &qs_login.role, qs_login.root, &config, storage, bytes))
		return fail("the shell session did not start");
	running = 1;
	return sophia_ss_poll_fd(&session);
}

short qs_launcher_events(void) { return running ? sophia_ss_poll_events(&session) : 0; }

/* Closed, and nothing is left to do. */
static int idle(void) {
	int i;
	if (!ready || !drained || fetching || demanded || lent >= 0 || pending >= 0
	    || ticket_count || sophia_ns_opening(&native))
		return 0;
	for (i = 0; i < PICTURES; i++)
		if (pictures[i].use != FREE) return 0;
	for (i = 0; i <= SOPHIA_SF_INDICATORS; i++)
		if (objects[i].due) return 0;
	return 1;
}

int qs_launcher_timeout(void) {
	const int wait = running ? sophia_ss_timeout(&session, now_ms()) : -1;
	if (idle()) return wait;
	/* Some steps follow from others without an event on the descriptor. */
	return wait < 0 || wait > TURN_MS ? TURN_MS : wait;
}

int qs_launcher_turn(void) {
	static const struct sophia_ns_config config = {1, PERMIT_MARGIN_MS};
	struct pollfd fd = {sophia_ss_poll_fd(&session), sophia_ss_poll_events(&session), 0};
	struct sophia_ns_event e;
	int status;
	if (!running) return -1;
	if (poll(&fd, 1, 0) < 0 && errno != EINTR) return fail("poll");
	if (sophia_ss_dispatch(&session, fd.revents, 1 << 20, now_ms()))
		return fail("the connection ended");
	if (sophia_ss_state(&session) != SOPHIA_SS_READY) return 0;
	if (!ready) {
		status = sophia_ns_init(&native, &session, &config);
		if (status == SOPHIA_9P_BUSY) return 0;
		if (status) return fail("the launcher session did not start");
		ready = 1;
	}
	if (sophia_ns_service(&native, now_ms())) return fail("the connection ended");
	if (check_tickets()) return -1;
	while (!(status = sophia_ns_next(&native, now_ms(), &e)) && !(status = event(&e))) {}
	if (status != SOPHIA_9P_AGAIN && status != SOPHIA_9P_BUSY) return fail("an event was not valid");
	/* An edit that waits already counts for Session: draw nothing without it. */
	drained = status == SOPHIA_9P_AGAIN;
	if (fetch() || advance()) return -1;
	if (sophia_ss_ack(&session) < 0) return fail("events could not be acknowledged");
	return 0;
}

void qs_launcher_dirty(void) { version++; }

void qs_launcher_stop(void) {
	if (!running) return;
	running = 0;
	sophia_ss_close(&session);
	qs_login_end();
}
