#pragma once

/* One bar on the protected pull path of Sophia's shell role, through the
 * installed C SDK. Kept in C because the SDK's headers are C. It follows the
 * SDK's own panel example, without the popout. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sophia_la_client;

struct qs_sophia_target {
	/* Not zero. The same item keeps its id, and an id is never used again. */
	uint64_t id;
	int32_t x, y;
	uint32_t width, height;
};

/* Called from qs_sophia_turn only. */
struct qs_sophia_host {
	void* self;
	/* Sophia gave the bar this many pixels. */
	void (*granted)(void* self, uint32_t width, uint32_t height);
	/* Fill width * height premultiplied BGRA pixels. */
	void (*paint)(void* self, uint8_t* pixels, uint32_t width, uint32_t height);
	/* The clickable items of the picture last painted, at most max. The host
	 * must remember them under this generation, and those of the shown one.
	 * It can forget every other. */
	uint32_t (*targets)(void* self, uint64_t generation, uint64_t shown, struct qs_sophia_target* out, uint32_t max);
	/* The target with this id was clicked in the picture of that generation. */
	void (*click)(void* self, uint64_t generation, uint64_t id);
};

/* Keep the launcher's descriptors out of child processes. Call it before any
 * child can start. */
void qs_sophia_private(void);
/* Give up a sign-in that is still going on. Safe in a signal handler. */
void qs_sophia_interrupt(void);
int qs_sophia_interrupted(void);
/* Sign in with the descriptors that Session's launcher supplied. Blocks for
 * at most a few seconds. Returns the descriptor to watch, or -1. */
int qs_sophia_start(const struct qs_sophia_host* host);
/* The completed login, for a second one on the same launch channel. */
const struct sophia_la_client* qs_sophia_login(void);
/* poll(2) events wanted on that descriptor, and milliseconds until a turn is
 * due without any. */
short qs_sophia_events(void);
int qs_sophia_timeout(void);
/* Do what is due. -1 when the session is over. */
int qs_sophia_turn(void);
/* The picture changed. */
void qs_sophia_dirty(void);
void qs_sophia_stop(void);

#ifdef __cplusplus
}
#endif
