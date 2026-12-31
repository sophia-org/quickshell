#pragma once

/* The application launcher on the protected pull path of Sophia's shell role.
 * Sophia owns the keyboard: it opens and closes the launcher and sends edits,
 * never keys. It needs the C SDK's private launcher profile. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { QS_LAUNCHER_ROWS = 32 };

struct qs_launcher_app {
	uint16_t slot;
	uint16_t available;
	/* UTF-8, without a zero at the end. */
	const char *label, *keywords;
	uint32_t label_bytes, keywords_bytes;
};

/* Sophia's numbers. It handles 17, accept, together with this file. */
enum qs_launcher_input {
	QS_LAUNCHER_TEXT = 1,
	QS_LAUNCHER_LEFT,
	QS_LAUNCHER_RIGHT,
	QS_LAUNCHER_HOME,
	QS_LAUNCHER_END,
	QS_LAUNCHER_BACKSPACE,
	QS_LAUNCHER_DELETE,
	QS_LAUNCHER_PREVIOUS,
	QS_LAUNCHER_NEXT,
	QS_LAUNCHER_PREVIOUS_PAGE,
	QS_LAUNCHER_NEXT_PAGE,
	QS_LAUNCHER_FIRST,
	QS_LAUNCHER_LAST,
	QS_LAUNCHER_DELETE_TO_START,
	QS_LAUNCHER_DELETE_TO_END,
	QS_LAUNCHER_DELETE_WORD
};

/* The applications in a picture. Sophia starts one of them, or the selected one
 * on Enter. Every one must be available, no two may overlap, and one must be
 * selected unless there are none. */
struct qs_launcher_rows {
	uint32_t count;
	uint16_t selected;
	struct {
		uint16_t slot;
		int32_t x, y;
		uint32_t width, height;
	} row[QS_LAUNCHER_ROWS];
};

/* Called from qs_launcher_turn only. */
struct qs_launcher_host {
	void* self;
	/* All applications. The texts last for this call only. */
	void (*catalog)(void* self, const struct qs_launcher_app* list, uint32_t count);
	void (*opened)(void* self);
	void (*closed)(void* self);
	/* One edit or step. The text is for QS_LAUNCHER_TEXT. Not 0 if it was used. */
	int (*input)(void* self, uint16_t kind, const char* text, uint32_t bytes);
	/* The size wanted for this opening, in pixels. 0 if it is not known yet. */
	void (*size)(void* self, uint32_t* width, uint32_t* height);
	/* width * height premultiplied BGRA pixels that show every edit so far, and
	 * the rows in them. They must last until the next call. NULL if there is
	 * nothing to show yet. */
	const void* (*paint)(void* self, uint32_t width, uint32_t height, struct qs_launcher_rows* rows);
};

/* These are as in session.h, which has the calls that both roles share. */
int qs_launcher_start(const struct qs_launcher_host* host);
short qs_launcher_events(void);
/* -1 when only the descriptor can bring work. */
int qs_launcher_timeout(void);
int qs_launcher_turn(void);
/* The picture changed without an edit. */
void qs_launcher_dirty(void);
void qs_launcher_stop(void);

#ifdef __cplusplus
}
#endif
