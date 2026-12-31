#pragma once

/* What both roles of session.h and launcher.h need to join a Session. A process
 * has one role, so there is one login. For C only. */

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sophia_9p_client.h"
#include "sophia_launch_auth.h"
#include "sophia_shell_panel.h"

enum { MSIZE = 8192, REPLY_MS = 5000 };

struct qs_login {
	struct sophia_9p_client role, relay;
	struct sophia_la_client auth;
	struct sophia_session_pins pins;
	uint32_t root;
	/* The pixels that Session lent, SOPHIA_PANEL_BYTES of them. */
	void* source;
};
extern struct qs_login qs_login;

/* Sign in as this component with the descriptors that Session's launcher
 * supplied. Blocks for at most a few seconds. 0 or -1. */
int qs_login_start(const char* component);
void qs_login_end(void);

static inline int fail(const char* what) {
	fprintf(stderr, "quickshell-sophia: %s\n", what);
	return -1;
}
static inline uint64_t now_ms(void) {
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t)) exit(EXIT_FAILURE);
	return (uint64_t) t.tv_sec * 1000 + (uint64_t) t.tv_nsec / 1000000;
}
/* A decimal number from the environment, or -1. */
static inline long number(const char* name, long least) {
	const char* value = getenv(name);
	long n;
	if (!value || !*value || value[strspn(value, "0123456789")]) return -1;
	errno = 0;
	n = strtol(value, NULL, 10);
	return errno || n < least || n > INT_MAX ? -1 : n;
}
