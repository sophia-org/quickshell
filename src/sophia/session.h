#pragma once

/* One bar on the protected pull path of Sophia's shell role, through the
 * installed C SDK. Kept in C because the SDK's headers are C. It follows the
 * SDK's own panel example, without the popout. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct qs_sophia_target {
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
	/* The clickable items of the picture just painted, at most max. The
	 * host must remember them under this generation. */
	uint32_t (*targets)(void* self, uint64_t generation, struct qs_sophia_target* out, uint32_t max);
	/* Item index of that generation was clicked. */
	void (*click)(void* self, uint64_t generation, uint32_t index);
};

/* Sign in with the descriptors that Session's launcher supplied. Blocks for
 * at most a few seconds. Returns the descriptor to watch, or -1. */
int qs_sophia_start(const struct qs_sophia_host* host);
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
