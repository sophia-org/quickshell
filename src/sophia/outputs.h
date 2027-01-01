#pragma once

/* A bar on each output, all on one connection: draft shell revision 22. It is used
 * when the SDK has that revision and Session supplied a source for each bar.
 * session.c owns the connection and calls these in place of its own steps. */

#include <stdint.h>

#include "session.h"

struct sophia_ss;

/* The session is open and made the offer of revision 22. */
void qs_outputs_start(
    struct sophia_ss* session,
    const struct qs_sophia_host* host,
    uint32_t thickness,
    uint8_t* const* sources,
    uint32_t count
);
/* Do what is due on a ready session. */
int qs_outputs_step(void);
/* When a pause after a refused picture ends, or 0. */
uint64_t qs_outputs_retry(void);
/* As in session.h. */
uint32_t qs_outputs_pointer(void);
void qs_outputs_dirty(uint32_t surface);
void qs_outputs_popout(const struct qs_sophia_popout* popout);
