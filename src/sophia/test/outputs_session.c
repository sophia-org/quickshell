/* outputs.c and the real SDK against the SDK's own scripted Session: two bars on one
 * connection. Run it in the SDK's source, where that Session has its records. */
#define _GNU_SOURCE
#define main sdk_main
#include "tests/r22_session_test.c"
#undef main
#include "../outputs.h"
#include <stdlib.h>
#include <unistd.h>

enum { THICKNESS = 24, INDICATOR = 70, INDICATOR_ACTION = 71, GENERATION = 4 };

/* What the host was told and asked. */
static struct {
	struct qs_sophia_output outputs[3];
	unsigned told, count, granted[QS_SOPHIA_MOST_SURFACES], painted[QS_SOPHIA_MOST_SURFACES];
	unsigned clicks, closed, workspaces;
	uint64_t clicked_in, clicked;
	int workspace_target;
} seen;
/* What Session was sent. */
static struct {
	unsigned submits, writes, requests, releases, acks, activations, frames[2], offers;
	uint64_t allocation, popout, candidate[2], event, parent;
	unsigned disposition;
	uint32_t height[2];
	int cancel, popout_shown[2];
	uint8_t offer[16][128], opened[2][512];
} sent_to;

static void on_outputs(void* self, const struct qs_sophia_output* list, uint32_t count) {
	(void) self;
	memcpy(seen.outputs, list, count * sizeof *list);
	seen.count = count;
	seen.told++;
}
static void on_granted(void* self, uint32_t surface, uint32_t width, uint32_t height) {
	(void) self;
	assert(
	    surface == QS_SOPHIA_POPOUT
	        ? width == 200 && height == 120
	        : width == 1920 && height == (surface == QS_SOPHIA_BAR_2 ? 2 * THICKNESS : THICKNESS)
	);
	seen.granted[surface]++;
	qs_outputs_dirty(surface);
}
static void on_closed(void* self, uint64_t id) {
	(void) self;
	(void) id;
	seen.closed++;
}
static void on_workspaces(void* self, const struct qs_sophia_workspace* list, uint32_t count) {
	(void) self;
	assert(count == 1 && list->id == INDICATOR && list->action == INDICATOR_ACTION && list->output == 2);
	seen.workspaces++;
}
static void on_paint(void* self, uint32_t surface, uint8_t* pixels, uint32_t width, uint32_t height) {
	(void) self;
	/* Each bar has a source of its own, and a popout that of its bar. */
	assert(pixels == memory[surface == QS_SOPHIA_BAR ? 0 : 1]);
	memset(pixels, (int) surface + 1, (size_t) width * height * 4);
	seen.painted[surface]++;
}
/* One item on each surface, with the same id on both bars. */
static uint32_t on_targets(
    void* self,
    uint32_t bar,
    uint64_t generation,
    uint64_t shown,
    int popout,
    struct qs_sophia_target* out,
    uint32_t max
) {
	uint32_t n = 0;
	(void) self;
	(void) shown;
	(void) max;
	assert(generation > sent_to.candidate[0] && generation > sent_to.candidate[1]);
	if (popout) out[n++] = (struct qs_sophia_target) {QS_SOPHIA_POPOUT, 20, 0, 0, 5, 5, 0, 0};
	out[n++] = (struct qs_sophia_target) {bar, 10, 0, 0, 5, 5, 0, 0};
	if (seen.workspace_target && bar == QS_SOPHIA_BAR_2)
		out[n++] = (struct qs_sophia_target) {bar, INDICATOR, 9, 0, 5, 5, INDICATOR_ACTION, 0};
	return n;
}
static void on_click(void* self, uint64_t generation, uint64_t id) {
	(void) self;
	seen.clicks++;
	seen.clicked_in = generation;
	seen.clicked = id;
}

/* answer() of the SDK's Session leaves out the margins, which a grant repeats. */
static void grant(struct rig* r, const uint8_t* q) {
	uint8_t b[208];
	grant_to(b, q, 1, 0, sent_to.allocation, 1);
	memcpy(b + 32 + 140, q + 32 + 120, 8);
	/* The output that has two pixels to a unit: width, height and scale. */
	if (peer_get(q + 32 + 24, 8) == 2) {
		peer_put(b + 32 + 120, 2 * peer_get(b + 32 + 120, 4), 4);
		peer_put(b + 32 + 124, 2 * peer_get(b + 32 + 124, 4), 4);
		peer_put(b + 32 + 128, 2, 4);
	}
	peer_put(b + 24, ++r->p.sequence, 8);
	peer_raw(&r->p, b, sizeof b);
}

/* Session's answer to one record. */
static void submitted(struct rig* r, const uint8_t* q) {
	const unsigned kind = (unsigned) peer_get(q + 6, 2), n = (unsigned) peer_get(q, 4);
	unsigned b;
	switch (kind) {
	case SOPHIA_SF_ALLOCATION_REQUEST:
		if (peer_get(q + 80, 2) == 3) {
			sent_to.releases++;
			answer(r, q, 3, 0, sent_to.popout, 1);
			sent_to.popout = 0;
			return;
		}
		b = (unsigned) peer_get(q + 82, 2);
		sent_to.requests++;
		sent_to.allocation = sent_to.allocation ? sent_to.allocation + 1 : 0x61;
		/* The desired height, before the margins. */
		if (b != 2) sent_to.height[sent_to.requests - 1] = (uint32_t) peer_get(q + 32 + 116, 4);
		if (b == 2) {
			sent_to.popout = sent_to.allocation;
			sent_to.parent = peer_get(q + 32 + 72, 8);
		}
		/* The popout's source is that of the bar it names. */
		show(
		    r,
		    b == 2 ? 2 : (unsigned) sent_to.allocation - 0x61,
		    q,
		    sent_to.allocation,
		    b == 2 ? 2 : (unsigned) peer_get(q + 32 + 136, 8),
		    b
		);
		if (b == 2) peer_put(targets + 40 + 64 * 2 + 48, 2, 8);
		if (b == 2 || sent_to.allocation == 0x62) {
			uint8_t* at = targets + 40 + 64 * (b == 2 ? 2 : 1);
			peer_put(at + 32, 2 * peer_get(at + 32, 8), 8);
			peer_put(at + 40, 2 * peer_get(at + 40, 8), 8);
		}
		grant(r, q);
		return;
	case SOPHIA_SFT_OPEN:
		b = (unsigned) peer_get(q + 88, 8) - 1;
		memcpy(sent_to.opened[b], q, 512);
		stream(r, SOPHIA_SFT_OPENED, q);
		return;
	case SOPHIA_SFT_COMMIT:
		b = (unsigned) peer_get(q + 88, 8) - 1;
		sent_to.frames[b]++;
		sent_to.candidate[b] = peer_get(q + 64, 8);
		outcome(r, q, 1);
		outcome(r, q, sent_to.cancel ? 3 : 2);
		if (sent_to.cancel) return;
		if (peer_get(q + 44, 2) & 2) picture(r, sent_to.offer[peer_get(q + n - 16, 8)], 0);
		return;
	case SOPHIA_SF_RESOURCE_RETIRE: picture(r, sent_to.offer[peer_get(q + 56, 8)], 0); return;
	case SOPHIA_SF_ACTION_ACK:
		sent_to.acks++;
		assert(peer_get(q + 32 + 104, 8) == sent_to.event);
		sent_to.disposition = (unsigned) peer_get(q + 32 + 112, 2);
		return;
	case SOPHIA_SF_INDICATOR_ACTIVATE:
		sent_to.activations++;
		/* After its click was consumed. */
		assert(sent_to.disposition == 1 && peer_get(q + 80, 8) == sent_to.event);
		assert(peer_get(q + 48, 8) == GENERATION && peer_get(q + 56, 8) == 2);
		assert(peer_get(q + 64, 8) == INDICATOR && peer_get(q + 72, 8) == INDICATOR_ACTION);
		return;
	default: fprintf(stderr, "kind %u\n", kind); assert(!"a record that nothing needs");
	}
}

static void run(struct rig* r) {
	unsigned i;
	for (i = 0; i < 120; i++) {
		rig_step(r);
		assert(sophia_ss_state(&r->s) == SOPHIA_SS_READY && !qs_outputs_step());
		while (sent_to.writes < r->p.ring_writes) {
			uint8_t o[128];
			memcpy(o, r->p.ring_bytes[sent_to.writes++], 128);
			sent_to.offers++;
			memcpy(sent_to.offer[peer_get(o + 40, 8)], o, 128);
			control(r, o, Q);
			picture(r, o, 2);
			control(r, o, R);
		}
		if (sent_to.submits != r->p.submits) {
			uint8_t q[512];
			memcpy(q, r->p.staged, 512);
			assert(r->p.submits == sent_to.submits + 1);
			sent_to.submits = r->p.submits;
			submitted(r, q);
		}
	}
}

/* A press on a target of a bar's last frame, or with target 0 outside the popout. */
static void press(struct rig* r, unsigned binding, uint64_t target, uint64_t generation, uint64_t act) {
	uint8_t b[152] = {0};
	px.session = &r->s;
	place(b, binding, sent_to.candidate[binding - 1], target);
	peer_put(b + 120, generation, 8);
	peer_put(b + 128, act, 8);
	if (!target) peer_put(b + 96, sent_to.popout, 8);
	peer_put(b + 136, ++sent_to.event, 8);
	peer_put(b + 144, target ? 1 : 2, 2);
	tell(r, SOPHIA_SF_ACTION, b, sizeof b);
}

static void serve_workspaces(struct rig* r) {
	static uint8_t file[512], rows[46 + 66];
	const struct sophia_sf_indicator_output_status status = {.output_id = 2};
	const struct sophia_sf_indicator_entry entry = {
	    .output_id = 2,
	    .indicator = INDICATOR,
	    .action = INDICATOR_ACTION,
	    .label = {.data = (const uint8_t*) "1", .size = 1}
	};
	struct sophia_sf_record v = {.header = {SOPHIA_SF_INDICATORS, PEER_EPOCH, 0, 0}};
	size_t n = 0;
	assert(!sophia_sf_indicator_status_encode(rows, &status));
	assert(!sophia_sf_indicator_entry_encode(rows + 46, &entry));
	v.value.indicators = (struct sophia_sf_indicators) {
	    .transaction = 1,
	    .connection_epoch = PEER_EPOCH,
	    .generation = GENERATION,
	    .status_count = 1,
	    .indicator_count = 1,
	    .rows = rows,
	    .rows_bytes = sizeof rows
	};
	assert(!sophia_sf_encode(file, sizeof file, &v, &n));
	r->p.object_data[SOPHIA_SF_INDICATORS] = file;
	r->p.object_bytes[SOPHIA_SF_INDICATORS] = n;
	r->p.object_qids[SOPHIA_SF_INDICATORS] = 0x401;
	peer_published(&r->p, SOPHIA_SF_INDICATORS, GENERATION, 0x401);
}

int main(void) {
	const struct qs_sophia_host host = {
	    .outputs = on_outputs,
	    .granted = on_granted,
	    .closed = on_closed,
	    .workspaces = on_workspaces,
	    .paint = on_paint,
	    .targets = on_targets,
	    .click = on_click
	};
	struct qs_sophia_popout popout = {
	    .id = 1,
	    .x = 300,
	    .gap = 6,
	    .width = 200,
	    .height = 120,
	    .bar = QS_SOPHIA_BAR_2
	};
	struct rig r;
	static uint8_t outputs[152];
	unsigned frames, offers;
	load();
	extensions = SF_R20_POINTER;
	open_ready(&r);
	qs_outputs_start(&r.s, &host, THICKNESS, sources, 3);
	program = 1;
	/* The second output has as many pixels, at scale 2. */
	assert(row("outputs-5")->size == sizeof outputs);
	memcpy(outputs, row("outputs-5")->bytes, sizeof outputs);
	peer_put(outputs + 112 + 16, 1920 / 2, 4);
	peer_put(outputs + 112 + 20, 1080 / 2, 4);
	peer_put(outputs + 112 + 24, 2, 4);
	serve(&r, SOPHIA_SF_OUTPUTS, "outputs-5", 0x501);
	r.p.object_data[SOPHIA_SF_OUTPUTS] = outputs;
	serve(&r, BINDINGS, "bindings-2", 0x902);
	say(&r, "say-outputs-5");
	say(&r, "say-bindings-2");
	sent_to.submits = r.p.submits;

	/* A grant, a picture and a frame for each. */
	run(&r);
	assert(seen.told == 1 && seen.count == 2 && seen.outputs[0].id == 1 && seen.outputs[1].id == 2);
	assert(seen.outputs[1].surface == QS_SOPHIA_BAR_2 && seen.outputs[1].width == 1920);
	assert(seen.outputs[1].height == 1080);
	assert(seen.outputs[0].scale == 1 && seen.outputs[1].scale == 2);
	/* A bar asks for its thickness in the desktop, whatever the scale. */
	assert(sent_to.height[0] == THICKNESS && sent_to.height[1] == THICKNESS);
	assert(seen.granted[QS_SOPHIA_BAR] == 1 && seen.granted[QS_SOPHIA_BAR_2] == 1);
	assert(sent_to.requests == 2 && sent_to.frames[0] == 1 && sent_to.frames[1] == 1);

	/* A new picture on one alone. */
	qs_outputs_dirty(QS_SOPHIA_BAR);
	run(&r);
	assert(sent_to.frames[0] == 2 && sent_to.frames[1] == 1);

	/* The same id on both bars. The frame says whose it is. */
	press(&r, 2, 10, 1, 1);
	run(&r);
	assert(seen.clicks == 1 && seen.clicked == 10 && seen.clicked_in == sent_to.candidate[1]);
	assert(sent_to.acks == 1 && sent_to.disposition == 1);
	press(&r, 1, 10, 1, 1);
	run(&r);
	assert(seen.clicks == 2 && seen.clicked_in == sent_to.candidate[0]);
	press(&r, 1, 11, 1, 1); /* no such target */
	run(&r);
	assert(seen.clicks == 2 && sent_to.acks == 3 && sent_to.disposition == 2);

	/* The popout of the second bar, a click on it, and a press outside. */
	qs_outputs_popout(&popout);
	run(&r);
	assert(sent_to.requests == 3 && seen.granted[QS_SOPHIA_POPOUT] == 1);
	assert(seen.painted[QS_SOPHIA_POPOUT] == 1 && sent_to.frames[1] == 2 && sent_to.frames[0] == 2);
	press(&r, 2, 0, 0, 0);
	run(&r);
	assert(seen.closed == 1 && sent_to.frames[1] == 3 && sent_to.releases == 1);

	/* Session stops a frame, as at a lock. The same picture goes again after the pause,
	 * without another painting, and the other bar goes on. */
	rejected = 11;
	sent_to.cancel = 1;
	offers = sent_to.offers;
	qs_outputs_dirty(QS_SOPHIA_BAR_2);
	run(&r);
	assert(sent_to.frames[1] == 4 && sent_to.offers == offers + 1 && qs_outputs_retry());
	sent_to.cancel = 0;
	frames = sent_to.frames[0];
	qs_outputs_dirty(QS_SOPHIA_BAR);
	run(&r);
	assert(sent_to.frames[0] == frames + 1 && sent_to.frames[1] == 4);
	offers = sent_to.offers;
	(void) usleep(1100000);
	run(&r);
	assert(sent_to.frames[1] == 5 && sent_to.offers == offers && !qs_outputs_retry());

	/* The same for the frame that takes a popout down: one each pause, and its space goes
	 * back only once it is off the screen. */
	popout.id = 2;
	qs_outputs_popout(&popout);
	run(&r);
	assert(sent_to.frames[1] == 6 && seen.granted[QS_SOPHIA_POPOUT] == 2);
	sent_to.cancel = 1;
	qs_outputs_popout(NULL);
	run(&r);
	run(&r);
	run(&r);
	printf("%u frames to take the popout down in 360 passes\n", sent_to.frames[1] - 6);
	assert(sent_to.frames[1] == 7 && sent_to.releases == 1 && qs_outputs_retry());
	sent_to.cancel = 0;
	(void) usleep(1100000);
	run(&r);
	assert(sent_to.frames[1] == 8 && sent_to.releases == 2 && !qs_outputs_retry());

	/* A workspace: the click is consumed, and then asks for it. */
	serve_workspaces(&r);
	run(&r);
	assert(seen.workspaces == 1);
	seen.workspace_target = 1;
	qs_outputs_dirty(QS_SOPHIA_BAR_2);
	run(&r);
	press(&r, 2, INDICATOR, 2, INDICATOR_ACTION);
	run(&r);
	assert(sent_to.activations == 1 && sent_to.disposition == 1 && seen.clicks == 2);
	assert(seen.told == 1);
	puts("two bars, clicks, one popout, a cancelled frame and a workspace passed");
	return 0;
}
