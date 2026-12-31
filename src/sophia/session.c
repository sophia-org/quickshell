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
enum { CREATE = 1 };
enum { GRANTED = 1, INVALIDATED = 4 };
enum { PREPARED = 1, PRESENTED = 2 };
enum { MAX_TARGETS = 64 };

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
static struct picture pictures[2]; /* One on screen and one for the next frame. */
static allocation site;
static struct sophia_sf_allocation_request asked;
static uint64_t retry_at, asked_until, next_transaction = 2, next_picture = 1;
static uint64_t generation = 1, shown_generation, shown_epoch;
static uint64_t frame_ids[MAX_TARGETS], shown_ids[MAX_TARGETS];
static uint32_t shown_targets;
static volatile sig_atomic_t interrupted;
static struct picture* frame;
static uint32_t frame_targets;
static unsigned presented;
static uint64_t tickets[SOPHIA_SS_SLOTS];
static unsigned ticket_count;
static struct {
	uint64_t generation, qid;
	int due;
} objects[SOPHIA_SF_FOCUSED_LABELS + 1];
static int fetching, thickness, bound, dirty, running;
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
static int send_record(struct sophia_sf_record* r) {
	uint64_t ticket;
	int status = sophia_ss_submit(&session, r, 1, &ticket);
	return took(status, ticket);
}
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

static struct picture* find(enum use use) {
	int i;
	for (i = 0; i < 2; i++)
		if (pictures[i].id && pictures[i].use == use) return &pictures[i];
	return NULL;
}
static struct picture* named(uint64_t id, uint64_t version) {
	int i;
	for (i = 0; i < 2; i++)
		if (pictures[i].id == id && pictures[i].generation == version) return &pictures[i];
	return NULL;
}

static int is_shown(uint64_t id) {
	uint32_t i;
	for (i = 0; i < shown_targets; i++)
		if (shown_ids[i] == id) return 1;
	return 0;
}

static int click(const struct sophia_sf_action* a) {
	static uint64_t last_click;
	struct sophia_sf_record r = {0};
	struct sophia_sf_action_ack* k = &r.value.action_ack;
	const int accepted = a->allocation_id == site.allocation_id
	                  && a->allocation_generation == site.allocation_generation && shown_generation
	                  && a->candidate_generation == shown_generation
	                  && a->presentation_epoch == shown_epoch && a->interaction_generation == 1
	                  && is_shown(a->target_id)
	                  && a->target_generation == 1 && a->action_id == 1 && a->kind == 1 && !a->reason
	                  && a->event_id > last_click;
	int status;
	if (a->kind == 3) return 0; /* Session withdrew it. */
	r.header.kind = SOPHIA_SF_ACTION_ACK;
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
	                                    accepted ? 1 : 2};
	if ((status = send_record(&r)) != 0) return status;
	next_transaction++;
	if (a->event_id > last_click) last_click = a->event_id;
	fprintf(
	    stderr,
	    "quickshell-sophia: click target %llu %s\n",
	    (unsigned long long) a->target_id,
	    accepted ? "accepted" : "stale"
	);
	if (accepted) host.click(host.self, shown_generation, a->target_id);
	return 0;
}

static int allocated(const allocation* a) {
	if (a->status == INVALIDATED || !asked.operation
	    || asked.allocation_request_id != a->allocation_request_id)
	{
		/* Not asked for. Only the loss of its own space ends the bar. */
		if (site.allocation_id && a->allocation_id == site.allocation_id)
			return fail("Session took back the bar");
		fprintf(
		    stderr,
		    "quickshell-sophia: ignored a result for allocation %llu status %u\n",
		    (unsigned long long) a->allocation_id,
		    a->status
		);
		return 0;
	}
	retry_at = 0;
	if (a->status != GRANTED) return fail("Session refused the bar its space");
	site = *a;
	asked.operation = 0;
	fprintf(stderr, "quickshell-sophia: bar granted %ux%u\n", a->pixel_width, a->pixel_height);
	host.granted(host.self, a->pixel_width, a->pixel_height);
	return 0;
}

static int frame_outcome(const struct sophia_sft_outcome* o) {
	int i;
	if (o->candidate.kind == PREPARED) return 0;
	if (!frame) return fail("an outcome for no frame");
	if (o->candidate.kind != PRESENTED) {
		fprintf(stderr, "quickshell-sophia: frame not shown reason %u\n", o->candidate.reason);
		retry_at = now_ms() + RETRY_MS;
		frame = NULL;
		return 0;
	}
	for (i = 0; i < 2; i++) {
		struct picture* p = &pictures[i];
		if (p == frame) p->use = SHOWN;
		else if (p->use == SHOWN) p->use = RETIRING;
	}
	shown_generation = o->candidate.candidate_generation;
	shown_epoch = o->candidate.presentation_epoch;
	shown_targets = frame_targets;
	memcpy(shown_ids, frame_ids, sizeof shown_ids);
	if (!presented++)
		fprintf(stderr, "quickshell-sophia: presented bar with %u targets\n", frame_targets);
	frame = NULL;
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
		dirty = 1;
		retry_at = now_ms() + RETRY_MS;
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
	case SOPHIA_SFT_OUTCOME: return frame_outcome(&e->value.frame.outcome);
	case SOPHIA_SFT_REFUSED:
		if (e->value.frame.refused.request_kind != SOPHIA_SFT_COMMIT)
			return fail("Session refused the frame stream");
		fprintf(stderr, "quickshell-sophia: frame refused reason %u\n", e->value.frame.refused.reason);
		retry_at = now_ms() + RETRY_MS;
		frame = NULL;
		return 0;
	default: return 0;
	}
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
	}
	for (kind = SOPHIA_SF_LIMITS; kind <= SOPHIA_SF_FOCUSED_LABELS; kind++) {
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

static int ask_for_bar(void) {
	const struct sophia_sf_limits* l = sophia_ss_limits(&session);
	const struct sophia_sf_content_output_facts_entry* o = &outputs.outputs[0];
	struct sophia_sf_record r = {0};
	struct sophia_sf_allocation_request* v = &r.value.allocation_request;
	int status;
	r.header.kind = SOPHIA_SF_ALLOCATION_REQUEST;
	v->transaction = v->allocation_request_id = next_transaction;
	v->grant_connection_epoch = l->grant_connection_epoch;
	v->grant_content_epoch = l->grant_content_epoch;
	v->output_id = o->output_id;
	v->output_generation = o->output_generation;
	v->operation = CREATE;
	v->role = 1;
	v->edge = 1;
	v->desired_width = o->local_width;
	v->desired_height = (uint32_t) ((uint64_t) thickness * o->scale_denominator / o->scale_numerator);
	v->desired_height += !v->desired_height;
	if ((status = send_record(&r)) != 0) return status;
	asked = *v;
	asked_until = now_ms() + REPLY_MS;
	next_transaction++;
	return 0;
}

static int commit(struct picture* bar) {
	static struct qs_sophia_target found[MAX_TARGETS];
	struct sophia_sft_commit v = {0};
	struct sophia_sf_candidate* c = &v.candidate;
	uint64_t ticket;
	uint32_t count, most = sophia_ss_limits(&session)->max_candidate_targets;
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
	count = host.targets(host.self, generation, shown_generation, found, most);
	if (count > most) count = most;
	c->grant_connection_epoch = site.grant_connection_epoch;
	c->grant_content_epoch = site.grant_content_epoch;
	c->candidate_generation = generation;
	c->output_id = site.output_id;
	c->output_generation = site.output_generation;
	c->facts_generation = outputs.facts_generation;
	c->pacing_permit = stream;
	c->interaction_generation = 1;
	c->surface_count = c->placement_count = 1;
	c->target_count = (uint16_t) count;
	c->surfaces[0] = (struct sophia_sf_content_surface) {site.allocation_id,
	                                                     site.allocation_generation,
	                                                     site.scale_generation,
	                                                     1,
	                                                     1,
	                                                     site.margin_top,
	                                                     site.margin_right,
	                                                     site.margin_bottom,
	                                                     site.margin_left,
	                                                     site.pixel_height,
	                                                     UINT16_MAX,
	                                                     site.acknowledged_anchor_x,
	                                                     site.acknowledged_anchor_y,
	                                                     site.acknowledged_anchor_width,
	                                                     site.acknowledged_anchor_height};
	c->placements[0] = (struct sophia_sf_content_placement) {bar->id, bar->generation, 0, 0, 0};
	for (i = 0; i < (int) count; i++)
		c->targets[i] = (struct sophia_sf_content_target) {0,
		                                                   1,
		                                                   found[i].id,
		                                                   1,
		                                                   1,
		                                                   found[i].x,
		                                                   found[i].y,
		                                                   found[i].width,
		                                                   found[i].height};
	for (i = 0; i < 2; i++) {
		const struct picture* p = &pictures[i];
		if (p->use == SHOWN && p != bar) {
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
	frame = bar;
	frame_targets = count;
	for (i = 0; i < (int) count; i++) frame_ids[i] = found[i].id;
	return 0;
}

/* Paint the bar and lend it. 1 when it must wait. */
static int draw(void) {
	const size_t bytes = (size_t) site.pixel_width * site.pixel_height * 4;
	struct picture* p = find(FREE);
	uint8_t* pixels;
	int i;
	if (now_ms() < retry_at) return 1;
	for (i = 0; !p && i < 2; i++)
		if (!pictures[i].id) {
			p = &pictures[i];
			p->id = next_picture++;
		}
	if (!p) return 1;
	pixels = sophia_ss_panel_fill(&panel, site.allocation_id, site.allocation_generation, bytes);
	if (!pixels) return fail("the pixel source was not lent");
	host.paint(host.self, pixels, site.pixel_width, site.pixel_height);
	if (sophia_ss_panel_offer(&panel, p->id, ++p->generation))
		return fail("the picture was not offered");
	p->use = LENT;
	return 0;
}

static int advance(void) {
	struct picture* ready;
	int status;
	if (asked.operation && now_ms() >= asked_until)
		return fail("Session did not answer an allocation request");
	if (!site.allocation_id) return outputs.output_count && !asked.operation ? ask_for_bar() : 0;
	if (!bound) {
		status = sophia_ss_panel_bind(
		    &session,
		    &panel,
		    &site,
		    outputs.facts_generation,
		    source,
		    SOPHIA_PANEL_BYTES
		);
		bound = !status;
		return status ? fail("the bar was not bound") : 0;
	}
	if (frame || !sophia_ss_panel_ready(&panel)) return 0;
	ready = find(READY);
	if (ready) return commit(ready);
	if (dirty && (status = draw()) <= 0) {
		if (!status) dirty = 0;
		return status;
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

void qs_sophia_dirty(void) { dirty = 1; }

void qs_sophia_stop(void) {
	if (!running) return;
	running = 0;
	sophia_ss_close(&session);
	if (source) (void) sophia_panel_source_unmap(source);
	sophia_session_pins_close(&pins);
}
