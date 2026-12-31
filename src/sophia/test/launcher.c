/* launcher.c and the real C SDK against a small Session on the other end of a
 * socket, which checks what it is sent. The bytes go through the peer that the
 * SDK has for its own tests. Each case is a process, as a launcher has one
 * session in its life. */
#define _GNU_SOURCE
#undef NDEBUG
#include "tests/shell_session_peer.h"

#include <sys/wait.h>

#include "sophia_shell_launcher.h"

/* So many offers find no room for the request. */
static int busy_offers;
static int offer_or_busy(struct sophia_ns* n, uint64_t id, uint64_t generation) {
	return busy_offers && busy_offers-- ? SOPHIA_9P_BUSY : sophia_ns_pull_offer(n, id, generation);
}
#define sophia_ns_pull_offer offer_or_busy
#include "../launcher.c"

#define CHECK(what)                                                                                \
	do {                                                                                             \
		if (!(what)) {                                                                                 \
			fprintf(stderr, "line %d: %s\n", __LINE__, #what);                                           \
			exit(1);                                                                                     \
		}                                                                                              \
	} while (0)

enum { ROOT = 41, FACTS = 9, OUTPUT = 2, OUTPUT_GENERATION = 7 };

static struct {
	struct peer peer;
	unsigned submits;
	uint8_t limits[1024], outputs[4096], catalogs[8192], discovery[88];
	uint64_t transaction, opening, catalog, revision;
	/* Space given out, and the last request for it. */
	struct sophia_sf_native_allocation_request request;
	unsigned requests, demands;
	uint64_t allocation;
	/* The loan, what is on screen and who has the keys. */
	uint64_t frame, id, generation, shown_id, shown_generation, epoch, lease;
	struct sophia_sf_role_candidate candidate;
	struct sophia_sf_native_binding focus;
	unsigned offers, presented, acks, stale, activations;
	struct sophia_sf_native_activate activate;
	/* What to do instead of the usual. */
	int refuse_space, cancel_loans, keep_loan, reject_frames;
} fake;

/* The host. */
static struct {
	unsigned opened, closed, catalogs, paints, inputs;
	uint32_t applications, width, height;
	char first[32], query[64];
	int empty;
	uint32_t pixels[1024 * 512];
	struct qs_launcher_rows rows;
} ui;

struct qs_login qs_login;
int qs_login_start(const char* component) {
	const size_t bytes = sophia_9p_storage_bytes(MSIZE, SOPHIA_SS_REQUESTS);
	int fds[2];
	CHECK(!strcmp(component, "launcher"));
	CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, fds));
	CHECK(!sophia_9p_init(
	    &qs_login.role,
	    fds[0],
	    MSIZE,
	    SOPHIA_SS_REQUESTS,
	    SOPHIA_SS_FIDS,
	    malloc(bytes),
	    bytes
	));
	/* As a finished sign-in leaves it. */
	qs_login.role.phase = 2;
	qs_login.role.fid_count = 1;
	qs_login.role.fids[0] = qs_login.root = ROOT;
	qs_login.source = calloc(1, SOPHIA_PANEL_BYTES);
	fake.peer.fd = fds[1];
	peer_bind(&fake.peer, ROOT, F_ROOT);
	return 0;
}
void qs_login_end(void) {}

static void words(uint8_t* out, const uint64_t* v, size_t count) {
	size_t i;
	for (i = 0; i < count; i++) peer_put(out + 8 * i, v[i], 8);
}
static uint64_t grant(void) { return native.limits.grant_content_epoch; }
#define GRANT .transaction = ++fake.transaction, .grant_connection_epoch = PEER_EPOCH, .grant_content_epoch = grant()

static void push(uint16_t kind, struct sophia_sf_record* r) {
	uint8_t b[4096];
	size_t n;
	r->header.kind = kind;
	r->header.epoch = PEER_EPOCH;
	r->header.sequence = 1;
	if (sophia_sf_encode(b, sizeof b, r, &n)) {
		fprintf(stderr, "this test's Session made a wrong record of kind %u\n", kind);
		exit(1);
	}
	peer_record(&fake.peer, r);
}
static void object(uint16_t kind, uint64_t generation, uint8_t* bytes, size_t n) {
	fake.peer.object_data[kind] = bytes;
	fake.peer.object_bytes[kind] = n;
	fake.peer.object_qids[kind] = generation * 100 + kind;
}
static void publish_catalog(uint64_t generation) {
	static const char* const names[] = {"Files", "Terminal", "Zebra"};
	struct sophia_sf_record r = {.header = {.kind = SOPHIA_SF_CATALOG, .epoch = PEER_EPOCH}};
	uint8_t rows[3 * 656];
	size_t n;
	unsigned i;
	for (i = 0; i < 3; i++) {
		struct sophia_sf_catalog_entry e = {.slot = (uint16_t) (i + 1), .available = 1};
		/* A later catalog begins with another application. */
		const char* name = names[(i + generation - 1) % 3];
		e.label.size = (uint16_t) strlen(name);
		e.label.data = (const uint8_t*) name;
		CHECK(!sophia_sf_catalog_entry_encode(rows + 656 * i, &e));
	}
	r.value.catalog = (struct sophia_sf_catalog) {
	    .transaction = ++fake.transaction,
	    .connection_epoch = PEER_EPOCH,
	    .generation = generation,
	    .entry_count = 3,
	    .rows = rows,
	    .rows_bytes = sizeof rows
	};
	CHECK(!sophia_sf_encode(fake.catalogs, sizeof fake.catalogs, &r, &n));
	object(SOPHIA_SF_CATALOG, generation, fake.catalogs, n);
	peer_published(&fake.peer, SOPHIA_SF_CATALOG, generation, generation * 100 + SOPHIA_SF_CATALOG);
	fake.catalog = generation;
}

static void open_launcher(void) {
	fake.revision = 1;
	push(
	    SOPHIA_SF_NATIVE_OPENING,
	    &(struct sophia_sf_record) {
	        .value.native_opening =
	            {GRANT,
	             .opening = ++fake.opening,
	             .output_id = OUTPUT,
	             .output_generation = OUTPUT_GENERATION,
	             .catalog_generation = fake.catalog,
	             .state_revision = 1}
	    }
	);
}
static void free_space(void) {
	if (!fake.allocation) return;
	push(
	    SOPHIA_SF_ALLOCATION_RESULT,
	    &(struct sophia_sf_record) {
	        .value.allocation_result =
	            {GRANT,
	             .status = 4,
	             .reason = 12,
	             .output_id = OUTPUT,
	             .output_generation = OUTPUT_GENERATION,
	             .allocation_id = fake.allocation,
	             .allocation_generation = 1}
	    }
	);
	fake.allocation = 0;
}
static void close_launcher(uint16_t reason) {
	push(
	    SOPHIA_SF_NATIVE_CLOSED,
	    &(struct sophia_sf_record) {
	        .value.native_closed = {GRANT, .opening = fake.opening, .reason = reason}
	    }
	);
	free_space();
}
static void type(uint16_t kind, const char* text) {
	struct sophia_sf_record r = {0};
	struct sophia_sf_native_input* v = &r.value.native_input;
	static uint64_t events;
	v->binding = fake.focus;
	v->binding.transaction = ++fake.transaction;
	v->event_id = ++events;
	v->issued_mono_usec = now_ms() * 1000;
	v->kind = kind;
	/* Every edit makes a new revision at once, seen or not. */
	v->state_revision = kind == ACCEPT ? fake.revision : ++fake.revision;
	v->text.size = (uint16_t) strlen(text);
	v->text.data = (const uint8_t*) text;
	push(SOPHIA_SF_NATIVE_INPUT, &r);
}
static void click(unsigned row) {
	const struct sophia_sf_content_target* t = &fake.candidate.content.targets[row];
	push(
	    SOPHIA_SF_ACTION,
	    &(struct sophia_sf_record) {
	        .value.action =
	            {GRANT,
	             .output_id = OUTPUT,
	             .output_generation = OUTPUT_GENERATION,
	             .candidate_generation = fake.candidate.content.candidate_generation,
	             .presentation_epoch = fake.epoch,
	             .interaction_generation = 1,
	             .allocation_id = fake.allocation,
	             .allocation_generation = 1,
	             .target_id = t->target_id,
	             .target_generation = t->target_generation,
	             .action_id = t->action_id,
	             .event_id = 900,
	             .kind = INVOKED}
	    }
	);
}

static void give_space(const struct sophia_sf_native_allocation_request* v) {
	struct sophia_sf_record r = {0};
	struct sophia_sf_allocation_result* a = &r.value.allocation_result;
	static uint64_t allocations = 20;
	fake.request = *v;
	fake.requests++;
	CHECK(v->opening == fake.opening && v->operation == 1 && v->edge == 1 && !fake.allocation);
	/* One loan at a time, and none while the space changes. */
	CHECK(!fake.frame);
	*a = (struct sophia_sf_allocation_result) {
	    GRANT,
	    .allocation_request_id = v->request_id,
	    .status = 2,
	    .reason = 4,
	    .output_id = OUTPUT,
	    .output_generation = OUTPUT_GENERATION
	};
	if (!fake.refuse_space) {
		fake.allocation = ++allocations;
		a->status = 1;
		a->reason = 0;
		a->allocation_id = fake.allocation;
		a->allocation_generation = 1;
		a->scale_generation = a->scale_numerator = a->scale_denominator = 1;
		a->logical_width = a->pixel_width = v->desired_width;
		a->logical_height = a->pixel_height = v->desired_height;
		a->margin_top = v->margin_top;
		a->logical_y = a->pixel_y = v->margin_top;
		memcpy(fake.discovery, "SP1D", 4);
		peer_put(fake.discovery + 4, 88, 4);
		words(
		    fake.discovery + 8,
		    (uint64_t[]) {PEER_EPOCH,
		                  grant(),
		                  grant(),
		                  FACTS,
		                  fake.allocation,
		                  1,
		                  OUTPUT,
		                  OUTPUT_GENERATION,
		                  v->desired_width,
		                  v->desired_height},
		    10
		);
		fake.peer.discovery = fake.discovery;
		fake.peer.discovery_bytes = sizeof fake.discovery;
	}
	push(SOPHIA_SF_ALLOCATION_RESULT, &r);
}

static void control(const char* magic, const uint64_t* tail, size_t count) {
	uint8_t b[96] = {0};
	memcpy(b, magic, 4);
	peer_put(b + 4, 96, 4);
	words(
	    b + 8,
	    (uint64_t[]) {PEER_EPOCH,
	                  grant(),
	                  grant(),
	                  ++fake.peer.sequence,
	                  fake.frame,
	                  fake.id,
	                  fake.generation},
	    7
	);
	words(b + 64, tail, count);
	peer_raw(&fake.peer, b, sizeof b);
}
/* Give the loan back, with the picture taken or not. */
static void end_loan(int taken) {
	const uint64_t bytes = (uint64_t) fake.request.desired_width * fake.request.desired_height * 4;
	if (taken) {
		/* What was lent is what the host painted last. */
		CHECK(!memcmp(qs_login.source, ui.pixels, bytes));
		control(
		    "SP1Q",
		    (uint64_t[]
		    ) {0, fake.request.desired_width + ((uint64_t) fake.request.desired_height << 32), bytes, 0},
		    4
		);
	}
	push(
	    SOPHIA_SF_RESOURCE_STATUS,
	    &(struct sophia_sf_record) {
	        .value.resource_status =
	            {.transaction = fake.frame,
	             .grant_connection_epoch = PEER_EPOCH,
	             .grant_content_epoch = grant(),
	             .resource_id = fake.id,
	             .resource_generation = fake.generation,
	             .status = taken ? 2 : 4,
	             .reason = taken ? 0 : 11,
	             .admitted_bytes = taken ? bytes : 0}
	    }
	);
	control("SP1R", (uint64_t[]) {0, 0, 0, taken ? 0 : 11}, 4);
	fake.frame = 0;
}
static void loan_began(const uint8_t* b) {
	CHECK(!memcmp(b, "SP1O", 4) && !fake.frame);
	fake.frame = peer_get(b + 32, 8);
	fake.id = peer_get(b + 40, 8);
	fake.generation = peer_get(b + 48, 8);
	fake.offers++;
	CHECK(peer_get(b + 56, 8) == fake.allocation);
	/* The picture on screen is never drawn over. */
	CHECK(fake.id != fake.shown_id);
	if (!fake.keep_loan) end_loan(!fake.cancel_loans);
}

static void decide(int show) {
	const struct sophia_sf_candidate* c = &fake.candidate.content;
	struct sophia_sf_candidate_outcome o = {
	    GRANT,
	    .candidate_generation = c->candidate_generation,
	    .output_id = OUTPUT,
	    .output_generation = OUTPUT_GENERATION
	};
	o.kind = show ? PRESENTED : REJECTED;
	o.reason = show ? 0 : 3;
	o.presentation_epoch = show ? ++fake.epoch : 0;
	o.transaction = c->transaction;
	push(SOPHIA_SF_CANDIDATE_OUTCOME, &(struct sophia_sf_record) {.value.candidate_outcome = o});
	if (!show) return;
	fake.presented++;
	fake.shown_id = c->placements[0].resource_id;
	fake.shown_generation = c->placements[0].resource_generation;
	fake.focus = (struct sophia_sf_native_binding) {
	    GRANT,
	    .opening = fake.opening,
	    .output_id = OUTPUT,
	    .output_generation = OUTPUT_GENERATION,
	    .allocation_id = fake.allocation,
	    .allocation_generation = 1,
	    .catalog_generation = fake.candidate.catalog_generation,
	    .candidate_generation = c->candidate_generation,
	    .presentation_epoch = fake.epoch,
	    .interaction_generation = 1,
	    .state_revision = fake.candidate.state_revision,
	    .focus_lease = ++fake.lease
	};
	push(SOPHIA_SF_NATIVE_FOCUS, &(struct sophia_sf_record) {.value.native_focus = fake.focus});
}

static void received(const struct sophia_sf_record* r) {
	switch (r->header.kind) {
	case SOPHIA_SF_NATIVE_ALLOCATION_REQUEST: give_space(&r->value.native_allocation_request); break;
	case SOPHIA_SF_FRAME_DEMAND:
		fake.demands++;
		push(
		    SOPHIA_SF_FRAME_PERMIT,
		    &(struct sophia_sf_record) {
		        .value.frame_permit =
		            {GRANT,
		             .output_id = OUTPUT,
		             .output_generation = OUTPUT_GENERATION,
		             .demand_id = r->value.frame_demand.demand_id,
		             .permit_id = fake.demands,
		             .state = 1,
		             .ttl_ms = 250,
		             .max_candidate_bytes = 8192}
		    }
		);
		break;
	case SOPHIA_SF_NATIVE_CANDIDATE: {
		const struct sophia_sf_role_candidate* v = &r->value.role_candidate;
		fake.candidate = *v;
		CHECK(v->opening == fake.opening && v->catalog_generation == fake.catalog);
		CHECK(v->state_revision == fake.revision && v->content.placement_count == 1);
		CHECK(v->content.pacing_permit == fake.demands && v->content.facts_generation == FACTS);
		decide(!fake.reject_frames);
		break;
	}
	case SOPHIA_SF_NATIVE_INPUT_ACK:
		fake.acks++;
		fake.stale += r->value.native_input_ack.disposition == 2;
		break;
	case SOPHIA_SF_ACTION_ACK:
		fake.acks++;
		fake.stale += r->value.action_ack.disposition == 2;
		break;
	case SOPHIA_SF_NATIVE_ACTIVATE:
		fake.activations++;
		fake.activate = r->value.native_activate;
		push(
		    SOPHIA_SF_NATIVE_ACTIVATION_OUTCOME,
		    &(struct sophia_sf_record) {
		        .value.native_activation_outcome = {.activation = fake.activate, .status = 1}
		    }
		);
		close_launcher(2);
		break;
	case SOPHIA_SF_RESOURCE_RETIRE: {
		const struct sophia_sf_resource_retire* v = &r->value.resource_retire;
		if (v->resource_id == fake.shown_id) fake.shown_id = 0;
		push(
		    SOPHIA_SF_RESOURCE_RELEASED,
		    &(struct sophia_sf_record) {
		        .value.resource_released =
		            {GRANT, .resource_id = v->resource_id, .resource_generation = v->resource_generation}
		    }
		);
		break;
	}
	default: CHECK(r->header.kind == SOPHIA_SF_NEGOTIATE);
	}
}

static void turns(unsigned n) {
	while (n--) {
		struct sophia_sf_record r;
		CHECK(!qs_launcher_turn());
		peer_pump(&fake.peer);
		CHECK(fake.peer.submits <= fake.submits + 1);
		if (fake.peer.submits != fake.submits) {
			fake.submits = fake.peer.submits;
			CHECK(!sophia_sf_decode(fake.peer.staged, peer_get(fake.peer.last_submit + 16, 4), &r));
			received(&r);
		}
		if (fake.peer.ring_writes) {
			fake.peer.ring_writes = 0;
			loan_began(fake.peer.ring_bytes[0]);
		}
	}
}
/* Enough for anything that needs no waiting. */
static void settle_down(void) { turns(120); }

static void on_catalog(void* self, const struct qs_launcher_app* list, uint32_t count) {
	(void) self;
	ui.catalogs++;
	ui.applications = count;
	snprintf(ui.first, sizeof ui.first, "%.*s", (int) list[0].label_bytes, list[0].label);
	CHECK(list[0].slot == 1 && list[0].available);
}
static void on_opened(void* self) {
	(void) self;
	ui.opened++;
	ui.query[0] = 0;
}
static void on_closed(void* self) {
	(void) self;
	ui.closed++;
}
static int on_input(void* self, uint16_t kind, const char* text, uint32_t bytes) {
	(void) self;
	ui.inputs++;
	if (kind == QS_LAUNCHER_TEXT) strncat(ui.query, text, bytes);
	return kind == QS_LAUNCHER_TEXT;
}
static void on_size(void* self, uint32_t* width, uint32_t* height) {
	(void) self;
	*width = ui.width;
	*height = ui.height;
}
static const void*
on_paint(void* self, uint32_t width, uint32_t height, struct qs_launcher_rows* rows) {
	uint32_t i;
	(void) self;
	if (ui.empty) return NULL;
	ui.paints++;
	for (i = 0; i < width * height; i++) ui.pixels[i] = 0xff000000u | ui.paints;
	*rows = ui.rows;
	return ui.pixels;
}

/* Signed in, with the applications read and the launcher closed. */
static void begin(void) {
	static const struct sophia_sf_negotiated welcome =
	    {19, PEER_EPOCH, SOPHIA_LAUNCHER_CAPABILITIES, 16, 128, 16, 1};
	const struct qs_launcher_host h =
	    {NULL, on_catalog, on_opened, on_closed, on_input, on_size, on_paint};
	struct sophia_sf_record r;
	struct sophia_sf_limits* l;
	size_t n;
	unsigned i;

	fake.peer.attached_only = 1;
	fake.peer.require_custody_ack = 1;
	fake.peer.api_override = "sophia-shell-files version=1 role=launcher epoch=17 fd_transfer=none\n";
	fake.peer.welcome_override = &welcome;

	CHECK(!sophia_sf_decode(vector_Limits, sizeof vector_Limits, &r));
	r.header.epoch = r.value.limits.grant_connection_epoch = PEER_EPOCH;
	l = &r.value.limits;
	/* The most that Sophia gives, where the smallest is not enough. */
	l->max_width_px = l->max_height_px = l->max_popout_extent_px = 1024;
	l->max_resource_bytes = l->max_staging_bytes = 4194304;
	l->max_resident_bytes = l->max_retiring_bytes = 8388608;
	l->max_session_retiring_bytes = 67108864;
	l->max_content_coverage_percent = 50;
	l->max_margin_logical = 512;
	l->max_frame_payload = 8192;
	l->max_chunk_bytes = 8144;
	l->max_input_queue_bytes = l->max_output_queue_bytes = 131072;
	l->max_live_resources = l->max_resource_ids = 4;
	l->max_candidate_targets = 64;
	l->max_candidate_bytes = 8192;
	l->allocation_timeout_ms = l->candidate_timeout_ms = l->action_ack_timeout_ms = 1000;
	l->permit_timeout_ms = 250;
	CHECK(!sophia_sf_encode(fake.limits, sizeof fake.limits, &r, &n));
	object(SOPHIA_SF_LIMITS, r.value.limits.limits_generation, fake.limits, n);
	fake.peer.object_qids[SOPHIA_SF_LIMITS] = 0;

	CHECK(!sophia_sf_decode(vector_Outputs, sizeof vector_Outputs, &r));
	r.header.epoch = r.value.outputs.grant_connection_epoch = PEER_EPOCH;
	r.value.outputs.facts_generation = FACTS;
	r.value.outputs.output_count = 1;
	r.value.outputs.outputs[0].output_id = OUTPUT;
	r.value.outputs.outputs[0].output_generation = OUTPUT_GENERATION;
	r.value.outputs.outputs[0].local_width = 1280;
	r.value.outputs.outputs[0].local_height = 800;
	r.value.outputs.outputs[0].scale_numerator = r.value.outputs.outputs[0].scale_denominator = 1;
	CHECK(!sophia_sf_encode(fake.outputs, sizeof fake.outputs, &r, &n));
	object(SOPHIA_SF_OUTPUTS, FACTS, fake.outputs, n);

	ui.width = 400;
	ui.height = 300;
	ui.rows.count = 3;
	ui.rows.selected = 2;
	for (i = 0; i < 3; i++) {
		ui.rows.row[i].slot = (uint16_t) (i + 1);
		ui.rows.row[i].x = 10;
		ui.rows.row[i].y = (int32_t) (50 + 40 * i);
		ui.rows.row[i].width = 380;
		ui.rows.row[i].height = 40;
	}

	CHECK(qs_launcher_start(&h) >= 0);
	for (i = 0; i < 100 && !ready; i++) turns(1);
	CHECK(ready);
	peer_published(&fake.peer, SOPHIA_SF_OUTPUTS, FACTS, FACTS * 100 + SOPHIA_SF_OUTPUTS);
	publish_catalog(1);
	settle_down();
	CHECK(ui.catalogs == 1 && ui.applications == 3 && !strcmp(ui.first, "Files"));
	CHECK(!ui.opened && !fake.requests && qs_launcher_timeout() == -1);
}
static void begin_open(void) {
	begin();
	open_launcher();
	settle_down();
	CHECK(ui.opened == 1 && fake.presented == 1);
}
/* Closed, it holds nothing and sleeps. */
static void check_idle(void) {
	settle_down();
	CHECK(ui.closed == ui.opened && !fake.shown_id && !fake.frame && qs_launcher_timeout() == -1);
}

static void opens_types_and_accepts(void) {
	begin_open();
	/* In the middle: (1280 - 400) / 2 is Session's part, (800 - 300) / 2 ours. */
	CHECK(fake.request.desired_width == 400 && fake.request.desired_height == 300);
	CHECK(fake.request.margin_top == 250 && fake.requests == 1 && ui.paints == 1);
	CHECK(fake.candidate.row_count == 3 && fake.candidate.selected == 2);
	CHECK(fake.candidate.rows[2] == 3 && fake.candidate.content.targets[2].bounds_y == 130);
	type(QS_LAUNCHER_TEXT, "t");
	settle_down();
	CHECK(!strcmp(ui.query, "t") && ui.paints == 2 && fake.presented == 2 && fake.acks == 1);
	CHECK(!fake.stale);
	/* Moving is an edit too, one that this host makes no use of. */
	type(QS_LAUNCHER_NEXT, "");
	settle_down();
	CHECK(ui.inputs == 2 && fake.presented == 3 && fake.acks == 2 && fake.stale == 1);
	type(ACCEPT, "");
	settle_down();
	CHECK(fake.activations == 1 && fake.activate.slot == 2 && fake.activate.cause == 1);
	CHECK(ui.inputs == 2 && fake.acks == 3);
	check_idle();
}

static void click_starts_a_row(void) {
	begin_open();
	click(2);
	settle_down();
	CHECK(fake.activations == 1 && fake.activate.slot == 3 && fake.activate.cause == 2);
	CHECK(fake.acks == 1 && !fake.stale);
	check_idle();
}

static void no_rows_start_nothing(void) {
	memset(&ui.rows, 0, sizeof ui.rows);
	begin();
	memset(&ui.rows, 0, sizeof ui.rows);
	open_launcher();
	settle_down();
	CHECK(fake.presented == 1 && !fake.candidate.row_count && !fake.candidate.selected);
	type(ACCEPT, "");
	settle_down();
	CHECK(!fake.activations && fake.acks == 1 && fake.stale == 1);
}

static void dismissed_and_opened_again(void) {
	begin_open();
	type(QS_LAUNCHER_TEXT, "x");
	settle_down();
	close_launcher(1);
	check_idle();
	open_launcher();
	settle_down();
	CHECK(ui.opened == 2 && !ui.query[0] && fake.requests == 2 && fake.presented == 3);
	close_launcher(1);
	check_idle();
}

static void new_catalog_waits_for_the_next_opening(void) {
	unsigned offers;
	begin_open();
	offers = fake.offers;
	publish_catalog(2);
	settle_down();
	CHECK(ui.catalogs == 2 && !strcmp(ui.first, "Terminal"));
	/* The picture on screen is still for the old one, and stays. Its rows start
	 * nothing any more. */
	type(ACCEPT, "");
	settle_down();
	CHECK(!fake.activations && fake.acks == 1 && fake.stale == 1);
	qs_launcher_dirty();
	type(QS_LAUNCHER_TEXT, "x");
	settle_down();
	CHECK(fake.offers == offers && fake.presented == 1 && fake.acks == 2);
	close_launcher(1);
	check_idle();
	open_launcher();
	settle_down();
	CHECK(fake.presented == 2 && fake.candidate.catalog_generation == 2);
}

static void refused_space_is_not_asked_for_again(void) {
	begin();
	fake.refuse_space = 1;
	open_launcher();
	settle_down();
	CHECK(fake.requests == 1 && !ui.paints);
	close_launcher(1);
	check_idle();
	fake.refuse_space = 0;
	open_launcher();
	settle_down();
	CHECK(fake.requests == 2 && fake.presented == 1);
}

static void cancelled_loan_is_tried_later(void) {
	const uint64_t start = now_ms();
	begin();
	fake.cancel_loans = 1;
	open_launcher();
	settle_down();
	CHECK(fake.offers == 1 && !fake.presented);
	fake.cancel_loans = 0;
	while (!fake.presented && now_ms() < start + 5000) turns(1);
	CHECK(fake.presented == 1 && fake.offers == 2 && now_ms() >= start + RETRY_MS);
}

static void busy_offer_is_drawn_again(void) {
	begin();
	busy_offers = 3;
	open_launcher();
	settle_down();
	CHECK(!busy_offers && ui.paints == 4 && fake.offers == 1 && fake.generation == 1);
	CHECK(fake.presented == 1);
}
static void refused_picture_does_not_spin(void) {
	begin();
	fake.reject_frames = 1;
	open_launcher();
	settle_down();
	CHECK(fake.demands == 1 && !fake.presented);
	close_launcher(6);
	check_idle();
	fake.reject_frames = 0;
	open_launcher();
	settle_down();
	CHECK(fake.presented == 1);
}

static void lock_during_a_loan(void) {
	begin();
	fake.keep_loan = 1;
	open_launcher();
	settle_down();
	CHECK(fake.offers == 1 && fake.frame);
	close_launcher(3);
	settle_down();
	CHECK(ui.closed == 1);
	/* The next opening waits until Session has let go of the pixels. */
	open_launcher();
	settle_down();
	CHECK(ui.opened == 2 && fake.requests == 1);
	fake.keep_loan = 0;
	end_loan(0);
	settle_down();
	CHECK(fake.requests == 2 && fake.presented == 1);
	close_launcher(1);
	check_idle();
}

static void fast_typing_draws_once(void) {
	const char* c;
	begin_open();
	for (c = "terminal"; *c; c++) type(QS_LAUNCHER_TEXT, (char[]) {*c, 0});
	settle_down();
	settle_down();
	CHECK(!strcmp(ui.query, "terminal") && fake.acks == 8 && !fake.stale);
	/* The letters come in two reads, so one picture may be overtaken. */
	CHECK(fake.candidate.state_revision == 9 && ui.paints <= 3);
}

static void change_without_an_edit_is_drawn(void) {
	begin_open();
	qs_launcher_dirty();
	settle_down();
	CHECK(fake.presented == 2 && fake.candidate.state_revision == 1);
	/* And the keys still work. */
	type(ACCEPT, "");
	settle_down();
	CHECK(fake.activations == 1);
}

static void waits_for_the_window(void) {
	begin();
	ui.width = 0;
	open_launcher();
	settle_down();
	CHECK(!fake.requests && qs_launcher_timeout() > 0);
	/* Too large for half the output of 1280 by 800, and for 1024 a side. */
	ui.width = 1200;
	ui.height = 900;
	ui.empty = 1;
	settle_down();
	CHECK(fake.requests == 1 && fake.request.desired_width == 1024);
	CHECK(fake.request.desired_height == 500 && !fake.offers);
	ui.empty = 0;
	settle_down();
	CHECK(fake.presented == 1);
}

int main(void) {
	static void (*const cases[])(void) = {
	    opens_types_and_accepts,
	    click_starts_a_row,
	    no_rows_start_nothing,
	    dismissed_and_opened_again,
	    new_catalog_waits_for_the_next_opening,
	    refused_space_is_not_asked_for_again,
	    cancelled_loan_is_tried_later,
	    busy_offer_is_drawn_again,
	    refused_picture_does_not_spin,
	    lock_during_a_loan,
	    fast_typing_draws_once,
	    change_without_an_edit_is_drawn,
	    waits_for_the_window,
	};
	unsigned i, failed = 0;
	for (i = 0; i < sizeof cases / sizeof *cases; i++) {
		int status = 0;
		const pid_t child = fork();
		if (!child) {
			alarm(20);
			cases[i]();
			_exit(0);
		}
		if (child < 0 || waitpid(child, &status, 0) != child || status) {
			fprintf(stderr, "case %u failed\n", i + 1);
			failed++;
		}
	}
	return failed != 0;
}
