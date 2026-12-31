/* The decisions of session.c, fed with records and no Session. */
#include "../session.c"

static int failures;
#define CHECK(what)                                                                                \
	do {                                                                                             \
		if (!(what)) {                                                                                 \
			fprintf(stderr, "line %d: %s\n", __LINE__, #what);                                           \
			failures++;                                                                                  \
		}                                                                                              \
	} while (0)

static void on_granted(void* self, uint32_t width, uint32_t height) {
	(void) self;
	(void) width;
	(void) height;
}

static struct sophia_sf_record
result(uint64_t request, uint64_t id, uint16_t status) {
	struct sophia_sf_record r = {0};
	r.header.kind = SOPHIA_SF_ALLOCATION_RESULT;
	r.value.allocation_result.allocation_request_id = request;
	r.value.allocation_result.allocation_id = id;
	r.value.allocation_result.allocation_generation = 1;
	r.value.allocation_result.status = status;
	return r;
}

/* A result that nobody asked for ends the bar only when it takes the bar. */
static void unasked_results(void) {
	struct sophia_sf_record grant = result(7, 1, GRANTED), refusal = result(7, 0, 2);
	struct sophia_sf_record other = result(0, 2, INVALIDATED), late = result(3, 2, GRANTED);
	struct sophia_sf_record lost = result(0, 1, INVALIDATED);

	/* Before the bar has its space, another allocation is not its answer. */
	asked.operation = CREATE;
	asked.allocation_request_id = 7;
	CHECK(!event(&other) && !event(&late) && asked.operation && !site.allocation_id);
	CHECK(event(&refusal) == -1);
	CHECK(!event(&grant) && !asked.operation && site.allocation_id == 1);

	/* With it, neither a loss of something else nor a late answer matters. */
	CHECK(!event(&other) && !event(&late) && site.allocation_id == 1);
	CHECK(event(&lost) == -1);
}

int main(void) {
	host.granted = on_granted;
	unasked_results();
	return failures != 0;
}
