/* See session.h. The steps and their order are those of examples/panel/main.c
 * in the C SDK; read that first. */
#define _POSIX_C_SOURCE 200809L
#include "session.h"
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include "sophia_desktop_connection.h"
#include "sophia_launch_auth.h"
#include "sophia_shell_panel.h"
#include "sophia_shell_session.h"

enum { MSIZE = 8192, QUEUE = 65536, OBJECTS = 65536, REPLY_MS = 5000, RETRY_MS = 1000 };
enum { CREATE = 1, RELEASE = 3 };
enum { GRANTED = 1, REFUSED = 2, RELEASED = 3, INVALIDATED = 4 };
enum { PREPARED = 1, PRESENTED = 2 };
enum { INVOKED = 1, DISMISSED = 2, CANCELLED = 3 };
enum { MAX_TARGETS = 64 };
enum { BAR = QS_SOPHIA_BAR, POPOUT = QS_SOPHIA_POPOUT, SURFACES = QS_SOPHIA_SURFACES };

enum use { FREE, LENT, READY, SHOWN, RETIRING };
struct picture {
	uint64_t id, generation;
	enum use use;
};
typedef struct sophia_sf_allocation_result allocation;

static struct qs_sophia_host host;
static struct sophia_9p_client role, relay;
static struct sophia_la_client auth;
static struct sophia_session_pins pins = {{-1, -1}};
static struct sophia_ss session;
static struct sophia_ss_panel panel;
static struct sophia_sf_outputs outputs;
/* For each surface, one on screen and one for the next frame. */
static struct picture pictures[SURFACES][2];
static allocation sites[SURFACES];
static struct sophia_sf_allocation_request asked;
static uint64_t retry_at, asked_until, next_transaction = 2, next_picture = 1;
static uint64_t generation = 1, shown_generation, shown_epoch;
static struct qs_sophia_target frame_targets[MAX_TARGETS], shown_targets[MAX_TARGETS];
static uint32_t frame_count, shown_count;
/* The set of workspaces that the host has. */
static uint64_t workspaces_generation;
static volatile sig_atomic_t interrupted;
/* The frame that Session is deciding on, or one with no pictures. */
static struct picture* frame[SURFACES];
static unsigned presented;
static uint64_t tickets[SOPHIA_SS_SLOTS];
static unsigned ticket_count;
static struct {
	uint64_t generation, qid;
	int due;
} objects[SOPHIA_SF_FOCUSED_LABELS + 1];
static int fetching, thickness, bound, dirty[SURFACES], running;
/* The popout to show, and the one that has space. No id means none. */
static struct qs_sophia_popout wanted;
static uint64_t asked_popout, granted_popout;
/* Session took the space back. Its pictures still have to be given up. */
static int popout_dismissed, popout_bound;
static uint32_t last_drawn;
static uint64_t stream;
static void* source;

static int fail(const char* what) {
	fprintf(stderr, "quickshell-sophia: %s\n", what);
	return -1;
}
static uint64_t now_ms(void) {
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t)) exit(EXIT_FAILURE);
	return (uint64_t) t.tv_sec * 1000 + (uint64_t) t.tv_nsec / 1000000;
}
static long number(const char* name, long least) {
	const char* value = getenv(name);
	long n;
	if (!value || !*value || value[strspn(value, "0123456789")]) return -1;
	errno = 0;
	n = strtol(value, NULL, 10);
	return errno || n < least || n > INT_MAX ? -1 : n;
}

static int login(uint32_t* root) {
	static unsigned char relay_storage[9 * 4096];
	struct sophia_desktop_endpoint endpoint;
	struct sophia_desktop_connection connection = {.fd = -1};
	const long channel = number("SOPHIA_LAUNCH_AUTH_FD", 3);
	const long pixels = number("SOPHIA_PIXEL_SOURCE_FD", 3);
	const size_t bytes = sophia_9p_storage_bytes(MSIZE, SOPHIA_SS_REQUESTS);
	void* storage = malloc(bytes);
	uint64_t until = now_ms() + REPLY_MS;
	int state;
	thickness = (int) number("SOPHIA_SHELL_BAR_THICKNESS", 1);
	if (sophia_desktop_shell_environment(&endpoint)) return fail("no shell endpoint");
	if (channel < 0 || pixels < 0 || channel == pixels || thickness < 0 || !storage)
		return fail("the launch descriptors are missing");
	if (sophia_panel_source_map((int) pixels, &source))
		return fail("the pixel source is not suitable");
	if (fcntl((int) channel, F_SETFD, FD_CLOEXEC) || fcntl((int) pixels, F_SETFD, FD_CLOEXEC))
		return fail("the launch descriptors cannot be kept private");
	state = sophia_desktop_connection_begin(&connection, endpoint.path);
	while (state == SOPHIA_DESKTOP_CONNECTING || state == SOPHIA_DESKTOP_CONNECT_RETRY) {
		struct pollfd fd = {connection.fd, 0, 0};
		if (interrupted) return fail("stopped during sign-in");
		if (now_ms() >= until) return fail("Session did not accept the connection");
		fd.events = sophia_desktop_connection_events(&connection);
		(void) poll(&fd, 1, SOPHIA_DESKTOP_CONNECT_RETRY_MS);
		state = state == SOPHIA_DESKTOP_CONNECTING
		          ? sophia_desktop_connection_finish(&connection, fd.revents)
		          : sophia_desktop_connection_begin(&connection, endpoint.path);
	}
	if (state != SOPHIA_DESKTOP_CONNECTED) return fail("the shell endpoint refused the connection");
	state = sophia_desktop_connection_take(&connection);
	if (sophia_session_pins_open(&pins, state, (int) channel))
		return fail("the endpoint and the launcher are not one Session");
	if (sophia_9p_init(&role, state, MSIZE, SOPHIA_SS_REQUESTS, SOPHIA_SS_FIDS, storage, bytes)
	    || sophia_9p_init(&relay, (int) channel, 4096, 4, 8, relay_storage, sizeof relay_storage)
	    || sophia_la_init(&auth, &role, &relay, "shell", "bar", now_ms()))
		return fail("sign-in did not start");
	while (!sophia_la_ready(&auth)) {
		struct pollfd fds[2] = {{role.fd, POLLIN, 0}, {relay.fd, POLLIN, 0}};
		if (interrupted) return fail("stopped during sign-in");
		if (now_ms() >= until + REPLY_MS) return fail("sign-in did not finish");
		if (sophia_9p_wants_write(&role)) fds[0].events |= POLLOUT;
		if (sophia_9p_wants_write(&relay)) fds[1].events |= POLLOUT;
		if ((poll(fds, 2, 20) < 0 && errno != EINTR) || sophia_la_service(&auth, now_ms(), 65536))
			return fail("sign-in was refused");
	}
	*root = sophia_la_root(&auth);
	return 0;
}

/* Never call this with the function that writes the ticket as its first
 * argument: the order in which arguments are evaluated is unspecified. */
static int took(int status, uint64_t ticket) {
	if (!status && ticket_count == SOPHIA_SS_SLOTS) return fail("too many records are waiting");
	if (!status) tickets[ticket_count++] = ticket;
	return !status || status == SOPHIA_9P_BUSY ? status : fail("a record was not valid");
}
/* All of them or none. */
static int send_records(const struct sophia_sf_record* r, uint32_t count) {
	uint64_t ticket = 0;
	uint32_t i;
	int status = sophia_ss_submit(&session, r, count, &ticket);
	if (status) return took(status, ticket);
	for (i = 0; i < count; i++)
		if (took(0, ticket + i)) return -1;
	return 0;
}
static int send_record(const struct sophia_sf_record* r) { return send_records(r, 1); }
static int check_tickets(void) {
	unsigned i = 0;
	while (i < ticket_count) {
		enum sophia_ss_outcome outcome;
		if (sophia_ss_outcome(&session, tickets[i], &outcome, NULL)) return fail("a record was lost");
		if (outcome == SOPHIA_SS_SUBMITTED) tickets[i] = tickets[--ticket_count];
		else if (outcome == SOPHIA_SS_ADMITTED_LOCAL || outcome == SOPHIA_SS_IN_FLIGHT) i++;
		else return fail("Session did not take a record");
	}
	return 0;
}

static struct picture* find(uint32_t surface, enum use use) {
	int i;
	for (i = 0; i < 2; i++)
		if (pictures[surface][i].id && pictures[surface][i].use == use) return &pictures[surface][i];
	return NULL;
}
static struct picture* named(uint64_t id, uint64_t version) {
	int i;
	for (i = 0; i < SURFACES * 2; i++) {
		struct picture* p = &pictures[i / 2][i % 2];
		if (p->id == id && p->generation == version) return p;
	}
	return NULL;
}

/* A workspace's id is Sophia's, and may equal one of our own. The generation
 * keeps the two apart, as each is only ever used for one kind. */
static uint64_t target_generation(const struct qs_sophia_target* t) { return t->action ? 2 : 1; }
static uint64_t target_action(const struct qs_sophia_target* t) { return t->action ? t->action : 1; }
static const struct qs_sophia_target* shown(uint32_t surface, const struct sophia_sf_action* a) {
	uint32_t i;
	for (i = 0; i < shown_count; i++) {
		const struct qs_sophia_target* t = &shown_targets[i];
		if (t->surface == surface && t->id == a->target_id
		    && target_generation(t) == a->target_generation && target_action(t) == a->action_id)
			return t;
	}
	return NULL;
}
static int same_site(const allocation* a, uint64_t id, uint64_t version) {
	return id && a->allocation_id == id && a->allocation_generation == version;
}
/* Whether the popout on record is the one to show, and still has its space. */
static int live(void) {
	return granted_popout && granted_popout == wanted.id && !popout_dismissed;
}
static void popout_closed(uint64_t id) {
	if (wanted.id == id) wanted.id = 0;
	host.closed(host.self, id);
}

static int click(const struct sophia_sf_action* a) {
	static uint64_t last_click;
	struct sophia_sf_record r[2] = {0};
	struct sophia_sf_action_ack* k = &r[0].value.action_ack;
	const int popout = granted_popout && !popout_dismissed
	                && same_site(&sites[POPOUT], a->allocation_id, a->allocation_generation);
	const int bar = same_site(&sites[BAR], a->allocation_id, a->allocation_generation);
	/* A press outside the popout. Session takes the space back by itself. */
	const int dismissed = popout && a->kind == DISMISSED;
	const struct qs_sophia_target* target = shown(popout ? POPOUT : BAR, a);
	const int accepted = (bar || popout) && shown_generation
	                  && a->candidate_generation == shown_generation
	                  && a->presentation_epoch == shown_epoch && a->interaction_generation == 1
	                  && target && a->kind == INVOKED && !a->reason && a->event_id > last_click;
	const int workspace = accepted && target->action;
	int status;
	if (a->kind == CANCELLED) return 0; /* Session withdrew it. */
	r[0].header.kind = SOPHIA_SF_ACTION_ACK;
	*k = (struct sophia_sf_action_ack) {next_transaction,
	                                    a->grant_connection_epoch,
	                                    a->grant_content_epoch,
	                                    a->output_id,
	                                    a->output_generation,
	                                    a->candidate_generation,
	                                    a->presentation_epoch,
	                                    a->interaction_generation,
	                                    a->allocation_id,
	                                    a->allocation_generation,
	                                    a->target_id,
	                                    a->target_generation,
	                                    a->action_id,
	                                    a->event_id,
	                                    accepted || dismissed ? 1 : 2};
	/* Sophia takes the request for a workspace only with the click that made it. */
	r[1].header.kind = SOPHIA_SF_INDICATOR_ACTIVATE;
	r[1].value.indicator_activate =
	    (struct sophia_sf_indicator_activate) {next_transaction + 1,
	                                           a->grant_connection_epoch,
	                                           workspaces_generation,
	                                           a->output_id,
	                                           a->target_id,
	                                           a->action_id,
	                                           a->event_id};
	if ((status = send_records(r, workspace ? 2 : 1)) != 0) return status;
	next_transaction += workspace ? 2 : 1;
	if (a->event_id > last_click) last_click = a->event_id;
	if (dismissed) {
		fputs("quickshell-sophia: a press outside closes the popout\n", stderr);
		retry_at = 0;
		popout_closed(granted_popout);
		return 0;
	}
	fprintf(
	    stderr,
	    "quickshell-sophia: click target %llu %s\n",
	    (unsigned long long) a->target_id,
	    accepted ? "accepted" : "stale"
	);
	if (accepted && !workspace) host.click(host.self, shown_generation, a->target_id);
	return 0;
}

static int allocated(const allocation* a) {
	const uint16_t operation = asked.operation, surface = (uint16_t) (asked.role - 1);
	if (a->status == INVALIDATED || !operation
	    || asked.allocation_request_id != a->allocation_request_id)
	{
		/* Not asked for. Only the loss of its own space ends the bar. A lock or a
		 * launcher takes the popout. */
		if (sites[BAR].allocation_id && a->allocation_id == sites[BAR].allocation_id)
			return fail("Session took back the bar");
		if ((a->status == INVALIDATED || a->status == RELEASED) && granted_popout && !popout_dismissed
		    && same_site(&sites[POPOUT], a->allocation_id, a->allocation_generation))
		{
			if (popout_bound
			    && sophia_ss_panel_release_popout(&panel, a->allocation_id, a->allocation_generation))
				return fail("the popout was already gone");
			popout_dismissed = 1;
			popout_bound = 0;
			retry_at = 0;
			fputs("quickshell-sophia: Session took the popout\n", stderr);
			popout_closed(granted_popout);
			return 0;
		}
		fprintf(
		    stderr,
		    "quickshell-sophia: ignored a result for allocation %llu status %u\n",
		    (unsigned long long) a->allocation_id,
		    a->status
		);
		return 0;
	}
	retry_at = 0;
	asked.operation = 0;
	if (operation == RELEASE) {
		/* A refusal crossed Session's own dismissal. The space is gone. */
		if (a->status == REFUSED && popout_dismissed) return 0;
		if (a->status != RELEASED) return fail("Session did not take the popout's space");
		if (popout_bound
		    && sophia_ss_panel_release_popout(&panel, a->allocation_id, a->allocation_generation))
			return fail("the popout was already gone");
		granted_popout = 0;
		popout_bound = 0;
		return 0;
	}
	if (a->status != GRANTED) {
		if (surface == BAR) return fail("Session refused the bar its space");
		fprintf(stderr, "quickshell-sophia: popout refused reason %u\n", a->reason);
		popout_closed(asked_popout);
		return 0;
	}
	sites[surface] = *a;
	if (surface == POPOUT) {
		granted_popout = asked_popout;
		popout_dismissed = popout_bound = dirty[POPOUT] = 0;
	}
	fprintf(
	    stderr,
	    "quickshell-sophia: %s granted %ux%u\n",
	    surface == POPOUT ? "popout" : "bar",
	    a->pixel_width,
	    a->pixel_height
	);
	if (surface == BAR || live()) host.granted(host.self, surface, a->pixel_width, a->pixel_height);
	return 0;
}

/* Equality, because < and > between the two rows are not defined in C. */
static int is_popout(const struct picture* p) {
	return p == &pictures[POPOUT][0] || p == &pictures[POPOUT][1];
}

/* Session said no. Wait before trying again, unless what it stopped was a popout
 * that is on its way out: the bar goes on without it at once. */
static void refused_picture(int of_popout) {
	if (!of_popout || live()) retry_at = now_ms() + RETRY_MS;
}

static int frame_outcome(const struct sophia_sft_outcome* o) {
	int i;
	if (o->candidate.kind == PREPARED) return 0;
	if (!frame[BAR]) return fail("an outcome for no frame");
	if (o->candidate.kind != PRESENTED) {
		fprintf(stderr, "quickshell-sophia: frame not shown reason %u\n", o->candidate.reason);
		refused_picture(frame[POPOUT] != NULL);
		frame[BAR] = frame[POPOUT] = NULL;
		return 0;
	}
	for (i = 0; i < SURFACES * 2; i++) {
		struct picture* p = &pictures[i / 2][i % 2];
		if (p == frame[BAR] || p == frame[POPOUT]) p->use = SHOWN;
		else if (p->use == SHOWN) p->use = RETIRING;
	}
	shown_generation = o->candidate.candidate_generation;
	shown_epoch = o->candidate.presentation_epoch;
	shown_count = frame_count;
	memcpy(shown_targets, frame_targets, sizeof shown_targets);
	if (!presented++)
		fprintf(stderr, "quickshell-sophia: presented bar with %u targets\n", frame_count);
	frame[BAR] = frame[POPOUT] = NULL;
	return 0;
}

static int event(const struct sophia_sf_record* e) {
	struct picture* p;
	switch (e->header.kind) {
	case SOPHIA_SF_OBJECT_PUBLISHED: {
		const struct sophia_sf_object_published* v = &e->value.object_published;
		if (v->object_kind > SOPHIA_SF_FOCUSED_LABELS) return fail("an unknown object");
		objects[v->object_kind].generation = v->generation;
		objects[v->object_kind].qid = v->qid;
		objects[v->object_kind].due = 1;
		return 0;
	}
	case SOPHIA_SF_ALLOCATION_RESULT: return allocated(&e->value.allocation_result);
	case SOPHIA_SF_RESOURCE_STATUS: {
		const struct sophia_sf_resource_status* v = &e->value.resource_status;
		p = named(v->resource_id, v->resource_generation);
		if (!p || p->use != LENT) return fail("a status for an unknown picture");
		if (v->status == 2) {
			p->use = READY;
			return 0;
		}
		fprintf(stderr, "quickshell-sophia: picture cancelled reason %u\n", v->reason);
		p->use = FREE;
		dirty[is_popout(p) ? POPOUT : BAR] = 1;
		refused_picture(is_popout(p));
		return 0;
	}
	case SOPHIA_SF_RESOURCE_RELEASED:
		p = named(
		    e->value.resource_released.resource_id,
		    e->value.resource_released.resource_generation
		);
		if (!p || p->use != RETIRING) return fail("Session released a picture still in use");
		p->use = FREE;
		return 0;
	case SOPHIA_SF_ACTION: return click(&e->value.action);
	case SOPHIA_SF_INDICATOR_ACTIVATION_OUTCOME:
		if (e->value.indicator_activation_outcome.status)
			fprintf(
			    stderr,
			    "quickshell-sophia: workspace not changed, status %u reason %u\n",
			    e->value.indicator_activation_outcome.status,
			    e->value.indicator_activation_outcome.reason
			);
		return 0;
	case SOPHIA_SFT_OUTCOME: return frame_outcome(&e->value.frame.outcome);
	case SOPHIA_SFT_REFUSED:
		if (e->value.frame.refused.request_kind != SOPHIA_SFT_COMMIT)
			return fail("Session refused the frame stream");
		fprintf(stderr, "quickshell-sophia: frame refused reason %u\n", e->value.frame.refused.reason);
		refused_picture(frame[POPOUT] != NULL);
		frame[BAR] = frame[POPOUT] = NULL;
		return 0;
	default: return 0;
	}
}

static int workspaces(const struct sophia_sf_indicators* v) {
	enum { MOST = 256, STATUS_BYTES = 46, ENTRY_BYTES = 66 };
	static struct qs_sophia_workspace list[MOST];
	const uint8_t* row = v->rows + (size_t) v->status_count * STATUS_BYTES;
	uint32_t i, count = 0;
	for (i = 0; i < v->indicator_count && i < MOST; i++, row += ENTRY_BYTES) {
		struct sophia_sf_indicator_entry e;
		if (sophia_sf_indicator_entry_decode(row, &e)) return fail("a workspace was not valid");
		if (e.output_id != outputs.outputs[0].output_id) continue;
		list[count++] = (struct qs_sophia_workspace) {
		    e.indicator,
		    e.action,
		    e.state_bits,
		    (const char*) e.label.data,
		    e.label.size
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
		status = sophia_ss_object_result(&session, &o);
		if (status == SOPHIA_9P_BUSY) return 0;
		if (status && status != SOPHIA_9P_AGAIN) return fail("an object could not be read");
		fetching = 0;
		if (!status && o->header.kind == SOPHIA_SF_OUTPUTS) {
			if (outputs.output_count && outputs.facts_generation != o->value.outputs.facts_generation)
				return fail("the outputs changed, so the panel must start again");
			outputs = o->value.outputs;
			if (outputs.output_count != 1) return fail("this profile needs exactly one output");
		}
		if (!status && o->header.kind == SOPHIA_SF_INDICATORS && workspaces(&o->value.indicators))
			return -1;
	}
	for (kind = SOPHIA_SF_LIMITS; kind <= SOPHIA_SF_FOCUSED_LABELS; kind++) {
		if (!objects[kind].due) continue;
		/* Which workspaces are ours depends on the output. */
		if (kind == SOPHIA_SF_INDICATORS && !outputs.output_count) continue;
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

static int ask(uint16_t operation, uint32_t surface) {
	const struct sophia_sf_limits* l = sophia_ss_limits(&session);
	const struct sophia_sf_content_output_facts_entry* o = &outputs.outputs[0];
	const allocation* bar = &sites[BAR];
	struct sophia_sf_record r = {0};
	struct sophia_sf_allocation_request* v = &r.value.allocation_request;
	int status;
#define LOGICAL(pixels) ((uint64_t) (pixels) * o->scale_denominator / o->scale_numerator)
	r.header.kind = SOPHIA_SF_ALLOCATION_REQUEST;
	v->transaction = v->allocation_request_id = next_transaction;
	v->grant_connection_epoch = l->grant_connection_epoch;
	v->grant_content_epoch = l->grant_content_epoch;
	v->output_id = o->output_id;
	v->output_generation = o->output_generation;
	v->operation = operation;
	v->role = (uint16_t) (surface + 1);
	v->edge = 1;
	if (operation == RELEASE) {
		v->prior_id = sites[surface].allocation_id;
		v->prior_generation = sites[surface].allocation_generation;
	} else if (surface == BAR) {
		v->desired_width = o->local_width;
		v->desired_height = (uint32_t) LOGICAL(thickness);
		v->desired_height += !v->desired_height;
	} else {
		/* It hangs from the whole height of the bar and starts where the anchor does. */
		const uint32_t x = wanted.x < bar->pixel_width ? wanted.x : bar->pixel_width - 1;
		const uint64_t gap = LOGICAL(wanted.gap);
		v->parent_id = bar->allocation_id;
		v->parent_generation = bar->allocation_generation;
		v->parent_presentation_epoch = shown_epoch;
		v->anchor_x = (int32_t) x;
		v->anchor_width = 1;
		v->anchor_height = bar->pixel_height;
		v->margin_top = (int16_t) (gap < l->max_margin_logical ? gap : l->max_margin_logical);
		v->desired_width = (uint32_t) LOGICAL(wanted.width);
		v->desired_width += !v->desired_width;
		v->desired_height = (uint32_t) LOGICAL(wanted.height);
		v->desired_height += !v->desired_height;
	}
#undef LOGICAL
	if ((status = send_record(&r)) != 0) return status;
	asked = *v;
	if (surface == POPOUT) asked_popout = wanted.id;
	asked_until = now_ms() + REPLY_MS;
	next_transaction++;
	return 0;
}

static int commit(struct picture* bar, struct picture* popout) {
	static struct qs_sophia_target found[MAX_TARGETS];
	struct picture* const next[SURFACES] = {bar, popout};
	struct sophia_sft_commit v = {0};
	struct sophia_sf_candidate* c = &v.candidate;
	uint64_t ticket;
	uint32_t count, surface, n = 0, most = sophia_ss_limits(&session)->max_candidate_targets;
	int i, status;
	if (now_ms() < retry_at) return 0;
	if (sophia_ss_frame_drained(&panel.stream)) {
		status = sophia_ss_panel_open(&panel, next_transaction, next_transaction, &ticket);
		status = took(status, ticket);
		if (!status) stream = next_transaction++;
		return status;
	}
	if (!sophia_ss_panel_has_credit(&panel)) return 0;
	if (most > MAX_TARGETS) most = MAX_TARGETS;
	count = host.targets(host.self, generation, shown_generation, popout != NULL, found, most);
	if (count > most) count = most;
	c->grant_connection_epoch = sites[BAR].grant_connection_epoch;
	c->grant_content_epoch = sites[BAR].grant_content_epoch;
	c->candidate_generation = generation;
	c->output_id = sites[BAR].output_id;
	c->output_generation = sites[BAR].output_generation;
	c->facts_generation = outputs.facts_generation;
	c->pacing_permit = stream;
	c->interaction_generation = 1;
	c->surface_count = c->placement_count = popout ? 2 : 1;
	c->target_count = (uint16_t) count;
	for (surface = 0; surface < c->surface_count; surface++) {
		const allocation* a = &sites[surface];
		c->surfaces[surface] = (struct sophia_sf_content_surface) {a->allocation_id,
		                                                           a->allocation_generation,
		                                                           a->scale_generation,
		                                                           (uint16_t) (surface + 1),
		                                                           1,
		                                                           a->margin_top,
		                                                           a->margin_right,
		                                                           a->margin_bottom,
		                                                           a->margin_left,
		                                                           surface == BAR ? a->pixel_height : 0,
		                                                           surface == BAR ? UINT16_MAX : 0,
		                                                           a->acknowledged_anchor_x,
		                                                           a->acknowledged_anchor_y,
		                                                           a->acknowledged_anchor_width,
		                                                           a->acknowledged_anchor_height};
		c->placements[surface] = (struct sophia_sf_content_placement
		) {next[surface]->id, next[surface]->generation, (uint16_t) surface, 0, 0};
		for (i = 0; i < (int) count; i++) {
			if (found[i].surface != surface) continue;
			c->targets[n] = (struct sophia_sf_content_target) {(uint16_t) surface,
			                                                   1,
			                                                   found[i].id,
			                                                   target_generation(&found[i]),
			                                                   target_action(&found[i]),
			                                                   found[i].x,
			                                                   found[i].y,
			                                                   found[i].width,
			                                                   found[i].height};
			frame_targets[n++] = found[i];
		}
	}
	for (i = 0; i < SURFACES * 2; i++) {
		const struct picture* p = &pictures[i / 2][i % 2];
		if (p->use == SHOWN && p != bar && p != popout) {
			v.has_retire = 1;
			v.retire = (struct sophia_sft_retire) {next_transaction + 1, p->id, p->generation};
		}
	}
	c->transaction = next_transaction;
	status = sophia_ss_panel_commit(&panel, &v, &ticket);
	status = took(status, ticket);
	if (status) return status;
	next_transaction += 2;
	generation++;
	frame[BAR] = bar;
	frame[POPOUT] = popout;
	frame_count = n;
	return 0;
}

/* Paint one whole surface and lend it. 1 when it must wait. */
static int draw(uint32_t surface) {
	const allocation* a = &sites[surface];
	const size_t bytes = (size_t) a->pixel_width * a->pixel_height * 4;
	struct picture* p = find(surface, FREE);
	uint8_t* pixels;
	int i;
	if (now_ms() < retry_at) return 1;
	for (i = 0; !p && i < 2; i++)
		if (!pictures[surface][i].id) {
			p = &pictures[surface][i];
			p->id = next_picture++;
		}
	if (!p) return 1;
	pixels = sophia_ss_panel_fill(&panel, a->allocation_id, a->allocation_generation, bytes);
	if (!pixels) return fail("the pixel source was not lent");
	host.paint(host.self, surface, pixels, a->pixel_width, a->pixel_height);
	if (sophia_ss_panel_offer(&panel, p->id, ++p->generation))
		return fail("the picture was not offered");
	p->use = LENT;
	dirty[surface] = 0;
	last_drawn = surface;
	return 0;
}

/* Give the popout's space back once its pictures are gone, then ask for the
 * space of the next one. 1 when there is nothing to do yet. */
static int arrange(void) {
	const struct sophia_sf_limits* l = sophia_ss_limits(&session);
	if (asked.operation) return 1;
	if (granted_popout && !live()) {
		if (find(POPOUT, LENT) || find(POPOUT, READY) || find(POPOUT, SHOWN) || find(POPOUT, RETIRING))
			return 1;
		if (!popout_dismissed) return ask(RELEASE, POPOUT);
		granted_popout = 0;
	}
	if (granted_popout || !wanted.id || !find(BAR, SHOWN)) return 1;
	if (!wanted.width || !wanted.height || wanted.width > l->max_popout_extent_px
	    || wanted.height > l->max_popout_extent_px
	    || (uint64_t) wanted.width * wanted.height * 4 > SOPHIA_PANEL_BYTES)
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
	return ask(CREATE, POPOUT);
}

/* The next step, one at a time. */
static int advance(void) {
	struct picture *ready, *on_bar, *fresh, *on_popout;
	uint32_t surface;
	int i, status;
	if (asked.operation && now_ms() >= asked_until)
		return fail("Session did not answer an allocation request");
	if (!sites[BAR].allocation_id)
		return outputs.output_count && !asked.operation ? ask(CREATE, BAR) : 0;
	if (!bound) {
		status = sophia_ss_panel_bind(
		    &session,
		    &panel,
		    &sites[BAR],
		    outputs.facts_generation,
		    source,
		    SOPHIA_PANEL_BYTES
		);
		bound = !status;
		return status ? fail("the bar was not bound") : 0;
	}
	if (frame[BAR] || !sophia_ss_panel_ready(&panel)) return 0;
	/* The request names the frame that is on screen. Do not replace it now. */
	if (asked.operation == CREATE) return 0;

	/* A picture for a popout that has gone will never be shown. */
	fresh = find(POPOUT, READY);
	if (fresh && !live()) {
		struct sophia_sf_resource_retire v = {
		    next_transaction,
		    sites[BAR].grant_connection_epoch,
		    sites[BAR].grant_content_epoch,
		    fresh->id,
		    fresh->generation
		};
		uint64_t ticket;
		status = sophia_ss_panel_retire(&panel, &v, &ticket);
		status = took(status, ticket);
		if (!status) {
			next_transaction++;
			fresh->use = RETIRING;
		}
		return status;
	}
	/* One changed picture in each frame. A closing popout goes first. */
	ready = find(BAR, READY);
	on_bar = find(BAR, SHOWN);
	on_popout = find(POPOUT, SHOWN);
	if (on_popout && !live() && on_bar) return commit(on_bar, NULL);
	if (ready) return commit(ready, live() ? on_popout : NULL);
	if (fresh && on_bar) return commit(on_bar, fresh);

	if ((status = arrange()) <= 0) return status;
	if (live() && !popout_bound) {
		if (sophia_ss_panel_popout(&panel, &sites[POPOUT])) return fail("the popout was not bound");
		popout_bound = 1;
		return 0;
	}
	/* In turn, starting with a popout that has just opened. */
	surface = live() && (!on_popout || last_drawn == BAR) ? POPOUT : BAR;
	for (i = 0; i < SURFACES; i++, surface = !surface) {
		if (!dirty[surface] || (surface == POPOUT && !live())) continue;
		if ((status = draw(surface)) <= 0) return status;
	}
	return 0;
}

void qs_sophia_private(void) {
	const long channel = number("SOPHIA_LAUNCH_AUTH_FD", 3);
	const long pixels = number("SOPHIA_PIXEL_SOURCE_FD", 3);
	if (channel >= 0) (void) fcntl((int) channel, F_SETFD, FD_CLOEXEC);
	if (pixels >= 0) (void) fcntl((int) pixels, F_SETFD, FD_CLOEXEC);
}

void qs_sophia_interrupt(void) { interrupted = 1; }

int qs_sophia_interrupted(void) { return interrupted != 0; }

int qs_sophia_start(const struct qs_sophia_host* h) {
	const size_t bytes = sophia_ss_storage_bytes(MSIZE, QUEUE);
	struct sophia_ss_config config = {
	    .profile = SOPHIA_SF_BAR,
	    .msize = MSIZE,
	    .queue_slots = 16,
	    .queue_bytes = QUEUE,
	    .object_capacity = OBJECTS
	};
	void* storage = malloc(bytes);
	uint32_t root = 0;
	if (running) return -1;
	host = *h;
	if (login(&root)) return -1;
	config.offer = sophia_panel_hello();
	config.object_storage = malloc(OBJECTS);
	if (!storage || !config.object_storage
	    || sophia_ss_open_attached(&session, &role, root, &config, storage, bytes))
		return fail("the shell session did not start");
	running = 1;
	return sophia_ss_poll_fd(&session);
}

const struct sophia_la_client* qs_sophia_login(void) { return &auth; }

short qs_sophia_events(void) { return running ? sophia_ss_poll_events(&session) : 0; }

int qs_sophia_timeout(void) {
	const int wait = running ? sophia_ss_timeout(&session, now_ms()) : -1;
	/* A retry after a cancelled frame is not something the SDK knows of. */
	return wait < 0 || wait > 1000 ? 1000 : wait;
}

int qs_sophia_turn(void) {
	struct pollfd fd = {sophia_ss_poll_fd(&session), sophia_ss_poll_events(&session), 0};
	const struct sophia_sf_record* e;
	int status = 0;
	if (!running) return -1;
	if (poll(&fd, 1, 0) < 0 && errno != EINTR) return fail("poll");
	if (sophia_ss_dispatch(&session, fd.revents, 1 << 20, now_ms()))
		return fail("the connection ended");
	if (sophia_ss_state(&session) != SOPHIA_SS_READY) return 0;
	if (check_tickets()) return -1;
	while (!sophia_ss_event(&session, &e) && !(status = event(e)))
		if (sophia_ss_consume(&session)) return fail("the connection ended");
	if (status < 0 || fetch() || advance() < 0) return -1;
	if (sophia_ss_ack(&session) < 0) return fail("events could not be acknowledged");
	return 0;
}

void qs_sophia_dirty(uint32_t surface) { dirty[surface] = 1; }

void qs_sophia_popout(const struct qs_sophia_popout* popout) {
	wanted = popout ? *popout : (struct qs_sophia_popout) {0};
}

void qs_sophia_stop(void) {
	if (!running) return;
	running = 0;
	sophia_ss_close(&session);
	if (source) (void) sophia_panel_source_unmap(source);
	sophia_session_pins_close(&pins);
}
