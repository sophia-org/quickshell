/* session.c against a small Session in the same process. Its part of the SDK is
 * replaced here, so the fake sees each call and can refuse a wrong one. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../login.h"
#include "sophia_shell_panel.h"
#include "sophia_shell_session.h"
#ifdef SOPHIA_TARGET_POINTER
#include "r20/panel.h"
#endif

static int failures;
#define CHECK(what)                                                                                \
	do {                                                                                             \
		if (!(what)) {                                                                                 \
			fprintf(stderr, "line %d: %s\n", __LINE__, #what);                                           \
			failures++;                                                                                  \
		}                                                                                              \
	} while (0)

enum { WIDTH = 640, THICKNESS = 24, BYTES = 4194304 };

struct shown {
	uint64_t id, generation;
	int accepted;
};
static struct {
	struct sophia_sf_limits limits;
	struct sophia_sf_record events[32];
	unsigned count;
	/* The last request, and the space given out. */
	struct sophia_sf_allocation_request request;
	struct sophia_sf_indicator_activate activate;
	unsigned activations;
	/* The object served next, and whether it is asked for. */
	struct sophia_sf_record object;
	int object_asked;
	uint64_t next_allocation, bar, popout;
	int bound_popout;
	/* Pictures by resource id, the surface each belongs to, and the screen. */
	uint64_t generations[16];
	int surfaces[16];
	uint64_t screen[2], filling, last_offer;
	int credit, open_stream, hold_frames, hold_pictures;
	struct sophia_sft_commit frame;
	uint32_t flags[64];
	struct sophia_sf_action_ack answered;
	struct sophia_sf_action clicked;
	int busy;
	unsigned frames, acks, stale, released;
	uint8_t pixels[BYTES];
} fake;

static struct sophia_sf_record* push(uint16_t kind) {
	struct sophia_sf_record* r = &fake.events[fake.count++];
	if (fake.count > 32) exit(99);
	memset(r, 0, sizeof *r);
	r->header.kind = kind;
	return r;
}
static void result(uint64_t request, uint64_t id, uint16_t status) {
	struct sophia_sf_allocation_result* a =
	    &push(SOPHIA_SF_ALLOCATION_RESULT)->value.allocation_result;
	a->allocation_request_id = request;
	a->allocation_id = id;
	a->allocation_generation = 1;
	a->status = status;
	a->pixel_width = fake.request.desired_width;
	a->pixel_height = fake.request.desired_height;
}

static const struct sophia_sf_limits* fake_limits(const struct sophia_ss* s) {
	(void) s;
	return &fake.limits;
}
static int fake_submit(
    struct sophia_ss* s,
    const struct sophia_sf_record* r,
    uint32_t count,
    uint64_t* ticket
) {
	(void) s;
	*ticket = 1;
#ifdef SOPHIA_TARGET_POINTER
	/* The answer went on its own, and has to be there first. */
	if (r->header.kind == SOPHIA_SF_INDICATOR_ACTIVATE) {
		const struct sophia_sf_indicator_activate* v = &r->value.indicator_activate;
		if (fake.busy) return fake.busy--, SOPHIA_9P_BUSY;
		CHECK(count == 1 && fake.answered.disposition == 1 && v->event_id == fake.answered.event_id);
		CHECK(v->indicator == fake.answered.target_id && v->action == fake.answered.action_id);
		CHECK(v->transaction > fake.answered.transaction);
		fake.activate = *v;
		fake.activations++;
		return 0;
	}
	CHECK(count == 1 && r->header.kind != SOPHIA_SF_ACTION_ACK);
#endif
	if (r->header.kind == SOPHIA_SF_ACTION_ACK && count == 2) {
		/* Session wants the request and its click to agree. */
		const struct sophia_sf_action_ack* k = &r[0].value.action_ack;
		const struct sophia_sf_indicator_activate* v = &r[1].value.indicator_activate;
		CHECK(r[1].header.kind == SOPHIA_SF_INDICATOR_ACTIVATE && k->disposition == 1);
		CHECK(v->event_id == k->event_id && v->indicator == k->target_id && v->action == k->action_id);
		CHECK(v->output_id == k->output_id && v->connection_epoch == k->grant_connection_epoch);
		CHECK(v->transaction > k->transaction);
		fake.activate = *v;
		fake.activations++;
	} else CHECK(count == 1);
	if (r->header.kind == SOPHIA_SF_ALLOCATION_REQUEST) fake.request = r->value.allocation_request;
	if (r->header.kind == SOPHIA_SF_ACTION_ACK) {
		fake.acks++;
		fake.stale += r->value.action_ack.disposition == 2;
	}
	return 0;
}
static int fake_object(struct sophia_ss* s, uint16_t kind, uint64_t version, uint64_t qid) {
	(void) s;
	(void) version;
	(void) qid;
	CHECK(kind == fake.object.header.kind && !fake.object_asked);
	fake.object_asked = 1;
	return 0;
}
static int fake_object_result(struct sophia_ss* s, const struct sophia_sf_record** o) {
	(void) s;
	CHECK(fake.object_asked);
	fake.object_asked = 0;
	*o = &fake.object;
	return 0;
}
static int fake_ready(const struct sophia_ss_panel* p) {
	(void) p;
	return 1;
}
static int fake_bind(
    struct sophia_ss* s,
    struct sophia_ss_panel* p,
    const struct sophia_sf_allocation_result* bar,
    uint64_t topology,
    void* source,
    size_t bytes
) {
	(void) s;
	(void) p;
	(void) topology;
	(void) source;
	(void) bytes;
	return bar->allocation_id != fake.bar;
}
static int fake_popout(struct sophia_ss_panel* p, const struct sophia_sf_allocation_result* a) {
	(void) p;
	CHECK(a->allocation_id == fake.popout && !fake.bound_popout);
	fake.bound_popout = 1;
	return 0;
}
static int fake_release(struct sophia_ss_panel* p, uint64_t id, uint64_t version) {
	(void) p;
	(void) id;
	CHECK(version == 1 && fake.bound_popout);
	fake.bound_popout = 0;
	return 0;
}
static uint8_t* fake_fill(struct sophia_ss_panel* p, uint64_t id, uint64_t version, size_t bytes) {
	(void) p;
	CHECK(version == 1 && bytes <= BYTES);
	CHECK(id == fake.bar || (id == fake.popout && fake.bound_popout));
	fake.filling = id;
	return fake.pixels;
}
static int fake_offer(struct sophia_ss_panel* p, uint64_t id, uint64_t version) {
	const int surface = fake.filling != fake.bar;
	struct sophia_sf_resource_status* v;
	(void) p;
	CHECK(id < 16 && version == fake.generations[id] + 1);
	/* New ids rise over both surfaces, and each stays with its own. */
	if (version == 1) {
		CHECK(id > fake.last_offer);
		fake.last_offer = id;
		fake.surfaces[id] = surface;
	}
	CHECK(fake.surfaces[id] == surface && fake.screen[surface] != id);
	fake.generations[id] = version;
	if (fake.hold_pictures) return 0;
	v = &push(SOPHIA_SF_RESOURCE_STATUS)->value.resource_status;
	v->resource_id = id;
	v->resource_generation = version;
	v->status = 2;
	return 0;
}
static int fake_open(struct sophia_ss_panel* p, uint64_t t, uint64_t stream_id, uint64_t* ticket) {
	(void) p;
	(void) t;
	(void) stream_id;
	*ticket = 1;
	fake.open_stream = fake.credit = 1;
	return 0;
}
static int fake_drained(const struct sophia_ss_frame_stream* s) {
	(void) s;
	return !fake.open_stream;
}
static int fake_credit(const struct sophia_ss_panel* p) {
	(void) p;
	return fake.credit;
}
static void released(uint64_t id) {
	struct sophia_sf_resource_released* v =
	    &push(SOPHIA_SF_RESOURCE_RELEASED)->value.resource_released;
	v->resource_id = id;
	v->resource_generation = fake.generations[id];
}
/* Show the frame, or cancel it, and give the credit back. */
static void decide(int show) {
	const struct sophia_sf_candidate* c = &fake.frame.candidate;
	struct sophia_sft_outcome* o = &push(SOPHIA_SFT_OUTCOME)->value.frame.outcome;
	o->candidate.kind = show ? 2 : 3;
	o->candidate.reason = show ? 0 : 11;
	o->candidate.candidate_generation = c->candidate_generation;
	o->candidate.presentation_epoch = ++fake.frames;
	fake.credit = 1;
	if (!show) return;
	fake.screen[0] = c->placements[0].resource_id;
	fake.screen[1] = c->surface_count == 2 ? c->placements[1].resource_id : 0;
	if (fake.frame.has_retire) released(fake.frame.retire.resource_id);
}
static int
fake_commit(struct sophia_ss_panel* p, const struct sophia_sft_commit* v, uint64_t* ticket) {
	const struct sophia_sf_candidate* c = &v->candidate;
	const uint64_t bar = c->placements[0].resource_id;
	const uint64_t popout = c->surface_count == 2 ? c->placements[1].resource_id : 0;
	const uint64_t gone = v->has_retire ? v->retire.resource_id : 0;
	int i, j;
	(void) p;
	*ticket = 1;
	CHECK(fake.credit && c->surface_count == c->placement_count);
	CHECK(c->surfaces[0].allocation_id == fake.bar && !fake.surfaces[bar]);
	if (popout) CHECK(c->surfaces[1].allocation_id == fake.popout && fake.surfaces[popout] == 1);
	/* One picture changes, and what it replaces is given up with it. */
	CHECK((bar != fake.screen[0]) + (popout != fake.screen[1]) <= 1);
	if (bar != fake.screen[0]) CHECK(gone == fake.screen[0]);
	else if (popout != fake.screen[1]) CHECK(gone == fake.screen[1]);
	/* The bar's targets, then the popout's. */
	for (i = 0; i < c->target_count; i++) {
		CHECK(c->targets[i].surface_index < c->surface_count);
		if (i) CHECK(c->targets[i].surface_index >= c->targets[i - 1].surface_index);
		for (j = 0; j < i; j++)
			CHECK(c->targets[i].target_id != c->targets[j].target_id
			      || c->targets[i].target_generation != c->targets[j].target_generation
			      || c->targets[i].action_id != c->targets[j].action_id);
	}
	fake.frame = *v;
	fake.credit = 0;
	if (!fake.hold_frames) decide(1);
	return 0;
}
static int fake_retire(
    struct sophia_ss_panel* p,
    const struct sophia_sf_resource_retire* v,
    uint64_t* ticket
) {
	(void) p;
	*ticket = 1;
	CHECK(v->resource_id != fake.screen[0] && v->resource_id != fake.screen[1]);
	released(v->resource_id);
	return 0;
}

#ifdef SOPHIA_TARGET_POINTER
static struct sf_r20_limits fake_pointer_limits;
static struct sf_r20_pointer fake_pointer;
static unsigned fake_owed;
static int fake_withdrawn;
static const struct sf_r20_limits* fake_r20_limits(const struct sophia_ss* s) {
	(void) s;
	return &fake_pointer_limits;
}
static const struct sf_r20_pointer* fake_r20_pointer(const struct sophia_ss* s) {
	(void) s;
	return &fake_pointer;
}
static int fake_r20_commit(
    struct sophia_ss_panel* p,
    const struct sophia_sft_commit* v,
    const struct sf_r20_target* rows,
    size_t count,
    uint64_t* ticket
) {
	struct sophia_sft_commit all = *v;
	size_t i;
	CHECK(!v->candidate.target_count && count <= 64);
	all.candidate.target_count = (uint16_t) count;
	for (i = 0; i < count; i++) {
		all.candidate.targets[i] = rows[i].target;
		fake.flags[i] = rows[i].flags;
	}
	return fake_commit(p, &all, ticket);
}
static int fake_r20_ack(struct sophia_ss* s, uint64_t transaction, uint64_t* ticket) {
	(void) s;
	CHECK(transaction);
	if (!fake_owed) return SOPHIA_9P_AGAIN;
	if (fake.busy) return fake.busy--, SOPHIA_9P_BUSY;
	*ticket = 1;
	fake_owed--;
	return 0;
}
static int fake_r20_answer(
    struct sophia_ss* s,
    uint64_t transaction,
    uint64_t event_id,
    uint16_t disposition,
    uint64_t* ticket
) {
	const struct sophia_sf_action* a = &fake.clicked;
	(void) s;
	if (fake_withdrawn) return SOPHIA_9P_AGAIN;
	CHECK(a->event_id == event_id && transaction);
	*ticket = 1;
	fake.answered = (struct sophia_sf_action_ack) {
	    .transaction = transaction,
	    .target_id = a->target_id,
	    .action_id = a->action_id,
	    .event_id = event_id,
	    .disposition = disposition
	};
	fake.acks++;
	fake.stale += disposition == 2;
	return 0;
}
#define sf_r20_panel_limits fake_r20_limits
#define sf_r20_panel_pointer fake_r20_pointer
#define sf_r20_panel_commit fake_r20_commit
#define sf_r20_panel_ack fake_r20_ack
#define sf_r20_panel_answer fake_r20_answer
#endif
/* The real clock, moved on by a test. */
static uint64_t skipped;
static uint64_t fake_now(void) { return now_ms() + skipped; }
static int sdk_wait = -1;
static int fake_timeout(const struct sophia_ss* s, uint64_t now) {
	(void) s;
	(void) now;
	return sdk_wait;
}
#define now_ms fake_now
#define sophia_ss_timeout fake_timeout
#define sophia_ss_limits fake_limits
#define sophia_ss_submit fake_submit
#define sophia_ss_object fake_object
#define sophia_ss_object_result fake_object_result
#define sophia_ss_panel_ready fake_ready
#define sophia_ss_panel_bind fake_bind
#define sophia_ss_panel_popout fake_popout
#define sophia_ss_panel_release_popout fake_release
#define sophia_ss_panel_fill fake_fill
#define sophia_ss_panel_offer fake_offer
#define sophia_ss_panel_open fake_open
#define sophia_ss_frame_drained fake_drained
#define sophia_ss_panel_has_credit fake_credit
#define sophia_ss_panel_commit fake_commit
#define sophia_ss_panel_retire fake_retire
#include "../session.c"

static struct {
	unsigned granted[2], painted[2], clicks;
	uint64_t closed, clicked;
	/* The workspaces heard of, and the one to put in the bar. */
	unsigned lists, count;
	struct qs_sophia_workspace first, area;
	char name[33];
	/* What the popout's target follows, and what came of it. */
	uint32_t follows;
	uint64_t pressed;
	unsigned drags, releases, cancelled;
	double x, y;
	int vertical, horizontal;
} seen;

static void on_granted(void* self, uint32_t surface, uint32_t width, uint32_t height) {
	(void) self;
	(void) width;
	(void) height;
	seen.granted[surface]++;
	qs_sophia_dirty(surface);
}
static void on_closed(void* self, uint64_t id) {
	(void) self;
	seen.closed = id;
}
static void
on_paint(void* self, uint32_t surface, uint8_t* pixels, uint32_t width, uint32_t height) {
	(void) self;
	(void) pixels;
	(void) width;
	(void) height;
	seen.painted[surface]++;
}
static void on_workspaces(void* self, const struct qs_sophia_workspace* list, uint32_t count) {
	(void) self;
	seen.lists++;
	seen.count = count;
	if (!count) return;
	seen.first = list[0];
	snprintf(seen.name, sizeof seen.name, "%.*s", (int) list[0].name_bytes, list[0].name);
}
static uint32_t on_targets(
    void* self,
    uint32_t bar,
    uint64_t version,
    uint64_t shown,
    int popout,
    struct qs_sophia_target* out,
    uint32_t max
) {
	(void) self;
	(void) version;
	(void) shown;
	(void) max;
	CHECK(bar == BAR);
	uint32_t n = 0;
	if (popout) out[n++] = (struct qs_sophia_target) {POPOUT, 20, 0, 0, 5, 5, 0, seen.follows};
	out[n++] = (struct qs_sophia_target) {BAR, 10, 0, 0, 5, 5, 0, 0};
	if (seen.area.id)
		out[n++] = (struct qs_sophia_target) {BAR, seen.area.id, 10, 0, 5, 5, seen.area.action, 0};
	return n;
}
static void on_click(void* self, uint64_t version, uint64_t id) {
	(void) self;
	(void) version;
	seen.clicks++;
	seen.clicked = id;
}

static void on_press(void* self, uint64_t version, uint64_t id) {
	(void) self;
	CHECK(version == shown_generation);
	seen.pressed = id;
}
static void on_drag(void* self, double x, double y) {
	(void) self;
	seen.drags++;
	seen.x = x;
	seen.y = y;
}
static void on_release(void* self, int cancelled) {
	(void) self;
	seen.releases++;
	seen.cancelled += cancelled != 0;
}
static void on_steps(void* self, uint64_t version, uint64_t id, int vertical, int horizontal) {
	(void) self;
	CHECK(version == shown_generation && id == 20);
	seen.vertical += vertical;
	seen.horizontal += horizontal;
}

static int deliver(void) {
	unsigned i, count = fake.count;
	struct sophia_sf_record events[32];
	memcpy(events, fake.events, sizeof events);
	fake.count = 0;
	ticket_count = 0;
	for (i = 0; i < count; i++) {
		if (events[i].header.kind == SOPHIA_SF_ACTION) fake.clicked = events[i].value.action;
		if (event(&events[i])) return -1;
	}
	return 0;
}
/* Session answers the last request. */
static void answer(uint16_t status) {
	const struct sophia_sf_allocation_request* r = &fake.request;
	uint64_t id = r->operation == RELEASE ? r->prior_id : ++fake.next_allocation;
	if (r->operation == RELEASE) {
		CHECK(id == fake.popout && !fake.screen[1]);
		if (status == RELEASED) {
			fake.popout = 0;
			fake.released++;
		}
	} else if (status == GRANTED && r->role == 1) fake.bar = id;
	else if (status == GRANTED) {
		CHECK(!fake.popout && r->parent_id == fake.bar && r->parent_presentation_epoch == fake.frames);
		CHECK(r->anchor_x + (int64_t) r->anchor_width <= WIDTH && r->anchor_height == THICKNESS);
		fake.popout = id;
	}
	result(r->allocation_request_id, id, status);
	fake.request.operation = 0;
}
/* Run until nothing moves. Answers requests unless told not to. */
static void settle(int answers) {
	int i;
	for (i = 0; i < 40; i++) {
		CHECK(!deliver());
		CHECK(!fetch());
		CHECK(advance() >= 0);
		if (answers && fake.request.operation)
			answer(fake.request.operation == RELEASE ? RELEASED : GRANTED);
	}
	CHECK(!fake.count);
}
static void action(uint64_t allocation_id, uint64_t target, uint16_t kind) {
	static uint64_t next;
	struct sophia_sf_action* a = &push(SOPHIA_SF_ACTION)->value.action;
	a->candidate_generation = shown_generation;
	a->presentation_epoch = shown_epoch;
	a->allocation_id = allocation_id;
	a->allocation_generation = 1;
	a->event_id = ++next;
	a->kind = kind;
	if (kind == DISMISSED) return;
	a->interaction_generation = a->target_generation = a->action_id = 1;
	a->target_id = target;
}
static void want(uint64_t id) {
	const struct qs_sophia_popout p = {id, 300, 6, 200, 100, BAR};
	qs_sophia_popout(id ? &p : NULL);
}

/* A result that nobody asked for ends the bar only when it takes the bar. */
static void unasked_results(void) {
	CHECK(!advance() && fake.request.operation == CREATE && fake.request.role == 1);
	result(0, 90, INVALIDATED);
	result(99, 91, GRANTED);
	CHECK(!deliver() && asked.operation && !sites[BAR].allocation_id);
	settle(1);
	CHECK(sites[BAR].allocation_id == fake.bar && fake.screen[0] && seen.painted[BAR] == 1);
	result(0, 90, INVALIDATED);
	result(99, 91, GRANTED);
	CHECK(!deliver());
	result(0, fake.bar, INVALIDATED);
	CHECK(deliver() == -1);
}

static void opens_and_closes(void) {
	want(1);
	settle(1);
	CHECK(fake.screen[1] && seen.granted[POPOUT] == 1 && shown_count == 2);
	CHECK(fake.request.desired_width == 200 && fake.request.anchor_x == 300);
	CHECK(fake.request.margin_top == 6);

	/* A click names its own surface. The same target on the other is stale. */
	action(fake.popout, 20, INVOKED);
	settle(1);
	CHECK(seen.clicks == 1 && seen.clicked == 20 && !fake.stale);
	action(fake.bar, 20, INVOKED);
	settle(1);
	CHECK(seen.clicks == 1 && fake.stale == 1);

	/* Both can go on changing. */
	seen.painted[BAR] = seen.painted[POPOUT] = 0;
	qs_sophia_dirty(BAR);
	qs_sophia_dirty(POPOUT);
	settle(1);
	CHECK(seen.painted[BAR] == 1 && seen.painted[POPOUT] == 1);

	want(0);
	settle(1);
	CHECK(!fake.popout && !fake.screen[1] && fake.released == 1 && !granted_popout);
	CHECK(shown_count == 1);
}

static void switches(void) {
	const unsigned releases = fake.released;
	want(2);
	settle(1);
	want(3);
	settle(1);
	CHECK(fake.screen[1] && granted_popout == 3 && fake.released == releases + 1);
	/* Changed again while the request is on its way: the newest one counts. */
	want(4);
	settle(0);
	CHECK(fake.request.operation == RELEASE);
	answer(RELEASED);
	settle(0);
	CHECK(fake.request.operation == CREATE);
	/* The request names the frame on screen, so a changing bar waits for it. */
	qs_sophia_dirty(BAR);
	settle(0);
	want(5);
	settle(1);
	CHECK(granted_popout == 5 && fake.screen[1]);
	want(0);
	settle(1);
	CHECK(!fake.popout);
}

/* The bar goes on as before after each way that Session can end a popout. */
static void still_works(void) {
	const unsigned painted = seen.painted[BAR];
	CHECK(!granted_popout && !fake.screen[1] && !wanted.id);
	qs_sophia_dirty(BAR);
	settle(1);
	CHECK(seen.painted[BAR] == painted + 1 && fake.screen[0]);
}

static void press_outside(void) {
	const unsigned acks = fake.acks, stale = fake.stale;
	want(6);
	settle(1);
	action(fake.popout, 0, DISMISSED);
	settle(1);
	CHECK(seen.closed == 6 && fake.acks == acks + 1 && fake.stale == stale && !fake.popout);
	still_works();

	/* Session's own withdrawal passes the release on the way. */
	want(7);
	settle(1);
	action(fake.popout, 0, DISMISSED);
	settle(0);
	CHECK(fake.request.operation == RELEASE);
	result(0, fake.popout, INVALIDATED);
	answer(REFUSED);
	fake.popout = 0;
	settle(1);
	still_works();
}

static void cancel_picture(const struct picture* p) {
	struct sophia_sf_resource_status* v = &push(SOPHIA_SF_RESOURCE_STATUS)->value.resource_status;
	v->resource_id = p->id;
	v->resource_generation = p->generation;
	v->status = 3;
}

static void taken_away(void) {
	CHECK(!is_popout(&pictures[BAR][0]) && !is_popout(&pictures[BAR][1]));
	CHECK(is_popout(&pictures[POPOUT][0]) && is_popout(&pictures[POPOUT][1]));

	/* While shown, as by a lock. */
	want(8);
	settle(1);
	result(0, fake.popout, INVALIDATED);
	settle(1);
	CHECK(seen.closed == 8 && !fake.bound_popout);
	fake.popout = 0;
	still_works();

	/* Before anything was painted, and with a new one already wanted. */
	want(9);
	settle(0);
	answer(GRANTED);
	CHECK(!deliver());
	result(0, fake.popout, INVALIDATED);
	fake.popout = 0;
	want(10);
	settle(1);
	CHECK(seen.closed == 9 && granted_popout == 10 && fake.screen[1]);

	/* While a frame with it is being decided. */
	fake.hold_frames = 1;
	qs_sophia_dirty(POPOUT);
	settle(1);
	CHECK(frame[POPOUT] != NULL);
	result(0, fake.popout, INVALIDATED);
	fake.popout = 0;
	fake.hold_frames = 0;
	decide(0);
	/* The bar does not wait for it. */
	settle(1);
	CHECK(seen.closed == 10);
	still_works();

	/* While its picture is lent. */
	fake.hold_pictures = 1;
	want(20);
	settle(1);
	CHECK(find(POPOUT, LENT) != NULL && !fake.screen[1]);
	result(0, fake.popout, INVALIDATED);
	fake.popout = 0;
	fake.hold_pictures = 0;
	cancel_picture(find(POPOUT, LENT));
	settle(1);
	CHECK(seen.closed == 20);
	still_works();

	/* The bar's own picture: only the bar is painted again, after a wait. */
	fake.hold_pictures = 1;
	qs_sophia_dirty(BAR);
	settle(1);
	CHECK(find(BAR, LENT) != NULL && !find(POPOUT, LENT));
	fake.hold_pictures = 0;
	const int popout_dirty = dirty[POPOUT];
	cancel_picture(find(BAR, LENT));
	CHECK(!deliver());
	CHECK(dirty[BAR] && dirty[POPOUT] == popout_dirty && retry_at > now_ms());
	retry_at = 0;
	settle(1);
	CHECK(!dirty[BAR] && find(BAR, SHOWN) != NULL);
	still_works();

	/* A popout that stays waits like the bar. */
	fake.hold_pictures = 1;
	want(21);
	settle(1);
	fake.hold_pictures = 0;
	cancel_picture(find(POPOUT, LENT));
	settle(1);
	CHECK(retry_at > now_ms() && !fake.screen[1]);
	retry_at = 0;
	settle(1);
	CHECK(fake.screen[1]);
	want(0);
	settle(1);
	still_works();
}

static void refused(void) {
	const uint64_t before = fake.next_allocation;
	const struct qs_sophia_popout large = {12, 0, 0, 1025, 10, BAR};
	want(11);
	settle(0);
	answer(REFUSED);
	settle(1);
	CHECK(seen.closed == 11);
	still_works();

	/* One that Sophia would refuse is not asked for. */
	fake.next_allocation = before;
	qs_sophia_popout(&large);
	settle(1);
	CHECK(seen.closed == 12 && fake.next_allocation == before);
	still_works();
	fake.next_allocation += 100;
}

static void serve(uint64_t version, unsigned count, const struct sophia_sf_indicator_entry* list) {
	static uint8_t rows[46 + 4 * 66];
	const struct sophia_sf_indicator_output_status status = {7, 0, {(const uint8_t*) "tile", 4}};
	struct sophia_sf_indicators* v = &fake.object.value.indicators;
	struct sophia_sf_object_published* p;
	unsigned i;
	CHECK(!sophia_sf_indicator_status_encode(rows, &status));
	for (i = 0; i < count; i++)
		CHECK(!sophia_sf_indicator_entry_encode(rows + 46 + i * 66, &list[i]));
	fake.object.header.kind = SOPHIA_SF_INDICATORS;
	*v = (struct sophia_sf_indicators) {0};
	v->generation = version;
	v->status_count = 1;
	v->indicator_count = (uint16_t) count;
	v->rows = rows;
	v->rows_bytes = 46 + (size_t) count * 66;
	p = &push(SOPHIA_SF_OBJECT_PUBLISHED)->value.object_published;
	p->object_kind = SOPHIA_SF_INDICATORS;
	p->generation = version;
}
static void invoke_workspace(uint64_t id, uint64_t act) {
	struct sophia_sf_action* a;
	action(fake.bar, id, INVOKED);
	a = &fake.events[fake.count - 1].value.action;
	a->output_id = 7;
	a->grant_connection_epoch = 3;
	a->target_generation = 2;
	a->action_id = act;
}

static void reads_workspaces(void) {
	const uint16_t state = QS_SOPHIA_ACTIVE | QS_SOPHIA_OCCUPIED;
	/* The second is on another output. */
	const struct sophia_sf_indicator_entry list[] = {
	    {7, 10, 1, 0, state, {(const uint8_t*) "web", 3}},
	    {8, 11, 2, 1, 0, {(const uint8_t*) "2", 1}}
	};
	const unsigned clicks = seen.clicks, stale = fake.stale;

	/* Not before the output is known. */
	outputs.output_count = 0;
	serve(4, 2, list);
	CHECK(!deliver() && !fetch() && !fake.object_asked);
	outputs.output_count = 1;
	settle(1);
	CHECK(seen.lists == 1 && seen.count == 1 && !strcmp(seen.name, "web"));
	CHECK(seen.first.id == 10 && seen.first.action == 1 && seen.first.state == state);

	/* Its id and action are those of an item of our own. */
	seen.area = seen.first;
	qs_sophia_dirty(BAR);
	settle(1);
	CHECK(shown_count == 2);
	invoke_workspace(10, 1);
	settle(1);
	CHECK(fake.activations == 1 && fake.activate.snapshot_generation == 4);
	CHECK(fake.activate.indicator == 10 && fake.activate.output_id == 7);
	CHECK(seen.clicks == clicks && fake.stale == stale);
	action(fake.bar, 10, INVOKED);
	settle(1);
	CHECK(seen.clicks == clicks + 1 && seen.clicked == 10 && fake.activations == 1);

	/* Another action is not the one on screen. */
	invoke_workspace(10, 5);
	settle(1);
	CHECK(fake.activations == 1 && fake.stale == stale + 1 && seen.clicks == clicks + 1);

	/* The newest set counts, and may be empty. */
	serve(5, 0, list);
	invoke_workspace(10, 1);
	CHECK(!deliver());
	CHECK(fake.activations == 2 && fake.activate.snapshot_generation == 4);
	settle(1);
	CHECK(seen.lists == 2 && !seen.count);
	invoke_workspace(10, 1);
	settle(1);
	CHECK(fake.activations == 3 && fake.activate.snapshot_generation == 5);
	seen.area.id = 0;
	qs_sophia_dirty(BAR);
	settle(1);
}

#ifdef SOPHIA_TARGET_POINTER
static int point(uint16_t kind) {
	struct sophia_sf_record e = {0};
	e.header.kind = fake_pointer.header.kind = kind;
	fake_owed += kind == SF_R20_POINTER_DRAG || kind == SF_R20_POINTER_STEPS;
	return event(&e) || acknowledge_pointer();
}
static void follows_the_pointer(void) {
	const unsigned clicks = seen.clicks, acks = fake.acks, activations = fake.activations;
	uint64_t before;
	seen.follows = QS_SOPHIA_DRAG_X | QS_SOPHIA_STEPS_VERTICAL;
	want(70);
	settle(1);
	/* Nothing is asked for without the right to it. */
	CHECK(shown_count == 2 && !qs_sophia_pointer() && !fake.flags[0] && !fake.flags[1]);
	fake_pointer_limits.press_granted = 1;
	CHECK(qs_sophia_pointer() == (QS_SOPHIA_STEPS_VERTICAL | QS_SOPHIA_STEPS_HORIZONTAL));
	fake_pointer_limits.drag_granted = 1;
	fake_pointer_limits.drag_axis_steps = 1000;
	qs_sophia_dirty(BAR);
	settle(1);
	CHECK(!fake.flags[0]);
	CHECK(fake.flags[1] == (SF_R20_PRESS | SF_R20_DRAG_X | SF_R20_STEPS_VERTICAL));

	memset(&fake_pointer, 0, sizeof fake_pointer);
	fake_pointer.value.press.place.candidate_generation = shown_generation;
	fake_pointer.value.press.place.target_id = 20;
	CHECK(!point(SF_R20_POINTER_PRESS) && seen.pressed == 20);
	memset(&fake_pointer, 0, sizeof fake_pointer);
	fake_pointer.value.drag.x = 250;
	fake.busy = 1;
	CHECK(!point(SF_R20_POINTER_DRAG) && seen.drags == 1 && seen.x == 0.25 && seen.y == 0);
	/* A full session leaves the ack for the next turn. */
	CHECK(fake_owed == 1 && !acknowledge_pointer() && !fake_owed);
	fake_pointer.value.drag.x = 1000;
	CHECK(!point(SF_R20_POINTER_DRAG) && seen.x == 1 && !fake_owed);
	memset(&fake_pointer, 0, sizeof fake_pointer);
	fake_pointer.value.press_end.outcome = 2;
	CHECK(!point(SF_R20_POINTER_PRESS_END) && seen.releases == 1 && !seen.cancelled);
	fake_pointer.value.press_end.outcome = 3;
	CHECK(!point(SF_R20_POINTER_PRESS_END) && seen.releases == 2 && seen.cancelled == 1);
	memset(&fake_pointer, 0, sizeof fake_pointer);
	fake_pointer.value.steps.place.candidate_generation = shown_generation;
	fake_pointer.value.steps.place.target_id = 20;
	fake_pointer.value.steps.vertical = -2;
	CHECK(!point(SF_R20_POINTER_STEPS) && seen.vertical == -2 && !seen.horizontal && !fake_owed);
	CHECK(seen.clicks == clicks && fake.acks == acks);

	/* The workspace waits while the session is full, and is asked for once. */
	seen.area = (struct qs_sophia_workspace) {.id = 10, .action = 1};
	qs_sophia_dirty(BAR);
	settle(1);
	fake.busy = 1;
	invoke_workspace(10, 1);
	CHECK(!deliver() && fake.activations == activations && fake.acks == acks + 1);
	CHECK(!activate() && !activate() && fake.activations == activations + 1);
	/* A click that Session withdrew gets no answer and does nothing. */
	fake_withdrawn = 1;
	before = next_transaction;
	invoke_workspace(10, 1);
	CHECK(!deliver() && !activate() && fake.activations == activations + 1);
	CHECK(next_transaction == before);
	fake_withdrawn = 0;
	seen.area.id = 0;
	seen.follows = 0;
	want(0);
	settle(1);
}
#endif

/* A pause ends when it is due, however many events come during it. */
static void retries_when_due(void) {
	const unsigned before = fake.frames;
	int i, wait, last = 1001;
	retry_at = 0;
	/* With no retry to make, only the SDK shortens the wait. */
	CHECK(qs_sophia_timeout() == 1000);
	sdk_wait = 2000;
	CHECK(qs_sophia_timeout() == 1000);
	sdk_wait = 5;
	CHECK(qs_sophia_timeout() == 5);
	sdk_wait = -1;

	fake.hold_frames = 1;
	qs_sophia_dirty(BAR);
	settle(1);
	CHECK(frame[BAR]);
	decide(0);
	settle(1);
	/* Session cancelled it. Events that have nothing to do with it follow. */
	for (i = 0; i < 9; i++) {
		CHECK(!deliver() && !advance() && !frame[BAR]);
		wait = qs_sophia_timeout();
		CHECK(wait > 0 && wait < last && wait <= 1000 - 100 * i);
		last = wait;
		skipped += 100;
	}
	/* What the SDK needs sooner still comes first. */
	sdk_wait = 3;
	CHECK(qs_sophia_timeout() == 3);
	sdk_wait = -1;
	/* It falls due after a step that was too early: one turn at once, not a loop. */
	CHECK(!advance() && !frame[BAR]);
	skipped += 200;
	CHECK(!qs_sophia_timeout() && qs_sophia_timeout() == 1000);
	settle(1);
	CHECK(frame[BAR]);
	fake.hold_frames = 0;
	decide(1);
	settle(1);
	CHECK(fake.frames == before + 2 && !retry_at);

	/* A press outside the popout still ends the pause early. */
	want(31);
	settle(1);
	CHECK(fake.screen[1]);
	fake.hold_frames = 1;
	qs_sophia_dirty(BAR);
	settle(1);
	CHECK(frame[BAR]);
	decide(0);
	settle(1);
	CHECK(!frame[BAR] && retry_at && qs_sophia_timeout() > 900);
	fake.hold_frames = 0;
	action(fake.popout, 0, DISMISSED);
	settle(1);
	CHECK(!retry_at && !fake.screen[1] && !dirty[BAR] && qs_sophia_timeout() == 1000);
	still_works();
}

int main(void) {
	host = (struct qs_sophia_host) {
	    .granted = on_granted,
	    .closed = on_closed,
	    .workspaces = on_workspaces,
	    .paint = on_paint,
	    .targets = on_targets,
	    .click = on_click,
	    .press = on_press,
	    .drag = on_drag,
	    .release = on_release,
	    .steps = on_steps
	};
	running = 1;
	fake.limits.max_candidate_targets = 64;
	fake.limits.max_popout_extent_px = 1024;
	fake.limits.max_margin_logical = 64;
	thickness = THICKNESS;
	outputs.output_count = 1;
	outputs.outputs[0].output_id = 7;
	outputs.outputs[0].local_width = WIDTH;
	outputs.outputs[0].scale_numerator = outputs.outputs[0].scale_denominator = 1;
	unasked_results();
	opens_and_closes();
	reads_workspaces();
	switches();
	press_outside();
	taken_away();
	refused();
	retries_when_due();
#ifdef SOPHIA_TARGET_POINTER
	follows_the_pointer();
#endif
	fprintf(stderr, "%d failed\n", failures);
	return failures != 0;
}
