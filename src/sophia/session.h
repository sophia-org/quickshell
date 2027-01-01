#pragma once

/* One bar and at most one popout on the protected pull path of Sophia's shell
 * role, through the installed C SDK. Kept in C because the SDK's headers are C.
 * It follows the SDK's own panel example.
 *
 * With an SDK that has the trial of a bar on each output, and a Session that asks
 * for one, there are up to three bars. They share the connection and the popout. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sophia_la_client;

enum { QS_SOPHIA_BAR, QS_SOPHIA_POPOUT, QS_SOPHIA_SURFACES };
/* The further bars, where each output has one. */
enum { QS_SOPHIA_BAR_2 = QS_SOPHIA_SURFACES, QS_SOPHIA_BAR_3, QS_SOPHIA_MOST_SURFACES };

struct qs_sophia_target {
	uint32_t surface;
	/* Not zero. The same item keeps its id, and an id is never used again. */
	uint64_t id;
	int32_t x, y;
	uint32_t width, height;
	/* 0 for an item of our own. For a workspace, its action, and the id above is
	 * the workspace's. Sophia acts on a click there, and the host hears nothing. */
	uint64_t action;
	/* What an item of our own follows, of those below. It then gets no click. */
	uint32_t pointer;
};

enum {
	QS_SOPHIA_DRAG_X = 1,
	QS_SOPHIA_DRAG_Y = 2,
	QS_SOPHIA_STEPS_VERTICAL = 4,
	QS_SOPHIA_STEPS_HORIZONTAL = 8
};

enum { QS_SOPHIA_ACTIVE = 1, QS_SOPHIA_URGENT = 2, QS_SOPHIA_OCCUPIED = 4 };

struct qs_sophia_workspace {
	/* No action means that it cannot be chosen. */
	uint64_t id, action;
	uint32_t state;
	/* UTF-8, without a zero at the end. */
	const char* name;
	uint32_t name_bytes;
	/* The output it is on. */
	uint64_t output;
};

/* An output that has a bar. */
struct qs_sophia_output {
	/* The bar's. */
	uint32_t surface;
	/* Sophia's name for it. There is no other, and no position. */
	uint64_t id;
	/* Another one when the output comes back or changes. Its bar is then a new one. */
	uint64_t binding;
	/* In pixels, and how many of them one unit of the desktop has. */
	uint32_t width, height;
	double scale;
};

struct qs_sophia_popout {
	/* Not zero, and never used again. */
	uint64_t id;
	/* Its left edge along the bar, and the gap below the bar. Sophia moves it
	 * along the bar where it would leave the output. */
	uint32_t x, gap;
	uint32_t width, height;
	/* The surface of the bar it hangs from. */
	uint32_t bar;
};

/* Called from qs_sophia_turn only. */
struct qs_sophia_host {
	void* self;
	/* Only where each output has a bar: all outputs that have one now. What a bar
	 * that is no longer listed showed is gone, with its grant. */
	void (*outputs)(void* self, const struct qs_sophia_output* list, uint32_t count);
	/* Sophia gave the surface this many pixels. */
	void (*granted)(void* self, uint32_t surface, uint32_t width, uint32_t height);
	/* The popout with this id is refused, dismissed or taken away. */
	void (*closed)(void* self, uint64_t id);
	/* All workspaces of the outputs with a bar. The names last for this call only. */
	void (*workspaces)(void* self, const struct qs_sophia_workspace* list, uint32_t count);
	/* Fill width * height premultiplied BGRA pixels. */
	void (*paint)(void* self, uint32_t surface, uint8_t* pixels, uint32_t width, uint32_t height);
	/* The clickable items of the pictures last painted of this bar, at most max,
	 * with those of the popout if it is in this frame. The host must remember them
	 * under this generation, and those of the shown one. It can forget every other
	 * of this bar. No two bars have the same generation. */
	uint32_t (*targets)(
	    void* self,
	    uint32_t bar,
	    uint64_t generation,
	    uint64_t shown,
	    int popout,
	    struct qs_sophia_target* out,
	    uint32_t max
	);
	/* The item of our own with this id was clicked in the picture of that generation. */
	void (*click)(void* self, uint64_t generation, uint64_t id);
	/* The user holds that item, moves to this part of its rectangle, from 0 to 1,
	 * and lets go. Cancelled when Session ended it instead. */
	void (*press)(void* self, uint64_t generation, uint64_t id);
	void (*drag)(void* self, double x, double y);
	void (*release)(void* self, int cancelled);
	/* The wheel turned over that item. Down and right are positive. */
	void (*steps)(void* self, uint64_t generation, uint64_t id, int vertical, int horizontal);
};

/* Keep the launcher's descriptors out of child processes. Call it before any
 * child can start. */
void qs_sophia_private(void);
/* Give up a sign-in that is still going on. Safe in a signal handler. */
void qs_sophia_interrupt(void);
int qs_sophia_interrupted(void);
/* Each output has a bar, so Session wants the connection before there is a panel. */
int qs_sophia_each(void);
/* Sign in with the descriptors that Session's launcher supplied. Blocks for
 * at most a few seconds. Returns the descriptor to watch, or -1. */
int qs_sophia_start(const struct qs_sophia_host* host);
/* The completed login, for a second one on the same launch channel. */
const struct sophia_la_client* qs_sophia_login(void);
/* poll(2) events wanted on that descriptor, and milliseconds until a turn is
 * due without any. */
short qs_sophia_events(void);
int qs_sophia_timeout(void);
/* What a target may follow in this session, as in its `pointer`. */
uint32_t qs_sophia_pointer(void);
/* Do what is due. -1 when the session is over. */
int qs_sophia_turn(void);
/* The surface's picture changed. */
void qs_sophia_dirty(uint32_t surface);
/* Show this popout in place of any other, or none. All sizes in pixels. Paint
 * it once it is granted. Not from a host callback. */
void qs_sophia_popout(const struct qs_sophia_popout* popout);
void qs_sophia_stop(void);

#ifdef __cplusplus
}
#endif
