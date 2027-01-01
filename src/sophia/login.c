/* See login.h. The steps are those of examples/panel/main.c in the C SDK. */
#define _POSIX_C_SOURCE 200809L
#include "login.h"
#include <errno.h>
#include <signal.h>
#include <stdlib.h>

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include "session.h"
#include "sophia_desktop_connection.h"
#include "sophia_shell_session.h"

struct qs_login qs_login = {.pins = {{-1, -1}}};
static volatile sig_atomic_t interrupted;

int qs_sophia_each(void) {
#ifdef QS_SOPHIA_OUTPUT_BAR
	return getenv("SOPHIA_PIXEL_SOURCE_FDS") != NULL;
#else
	return 0;
#endif
}

#ifdef QS_SOPHIA_OUTPUT_BAR
/* The descriptors can go once their memory is mapped. */
static int map_sources(long channel) {
	int fds[SOPHIA_OB_MAX_SOURCES], i;
	const int count = getenv("SOPHIA_PIXEL_SOURCE_FD")
	                    ? -1
	                    : sophia_ob_sources_parse(getenv("SOPHIA_PIXEL_SOURCE_FDS"), fds);
	for (i = 0; i < count; i++)
		if (fds[i] == channel) return fail("the launch descriptors are missing");
	if (count < 1) return fail("the launch descriptors are missing");
	if (sophia_ob_sources_map(fds, count, qs_login.sources))
		return fail("the pixel sources are not suitable");
	for (i = 0; i < count; i++) (void) close(fds[i]);
	qs_login.source_count = (uint32_t) count;
	return 0;
}
#endif

int qs_login_start(const char* component) {
	static unsigned char relay_storage[9 * 4096];
	struct sophia_desktop_endpoint endpoint;
	struct sophia_desktop_connection connection = {.fd = -1};
	const long channel = number("SOPHIA_LAUNCH_AUTH_FD", 3);
	const long pixels = number("SOPHIA_PIXEL_SOURCE_FD", 3);
	const size_t bytes = sophia_9p_storage_bytes(MSIZE, SOPHIA_SS_REQUESTS);
	void* storage = malloc(bytes);
	uint64_t until = now_ms() + REPLY_MS;
	int state;
	if (sophia_desktop_shell_environment(&endpoint)) return fail("no shell endpoint");
	if (channel < 0 || !storage) return fail("the launch descriptors are missing");
#ifdef QS_SOPHIA_OUTPUT_BAR
	if (qs_sophia_each()) {
		if (map_sources(channel)) return -1;
	} else
#endif
	{
		if (pixels < 0 || channel == pixels) return fail("the launch descriptors are missing");
		if (sophia_panel_source_map((int) pixels, &qs_login.source))
			return fail("the pixel source is not suitable");
		if (fcntl((int) pixels, F_SETFD, FD_CLOEXEC))
			return fail("the launch descriptors cannot be kept private");
	}
	if (fcntl((int) channel, F_SETFD, FD_CLOEXEC))
		return fail("the launch descriptors cannot be kept private");
	state = sophia_desktop_connection_begin(&connection, endpoint.path);
	while (state == SOPHIA_DESKTOP_CONNECTING || state == SOPHIA_DESKTOP_CONNECT_RETRY) {
		struct pollfd fd = {connection.fd, 0, 0};
		if (interrupted) return fail("stopped during sign-in");
		if (now_ms() >= until) return fail("Session did not accept the connection");
		fd.events = sophia_desktop_connection_events(&connection);
		(void) poll(&fd, 1, SOPHIA_DESKTOP_CONNECT_RETRY_MS);
		state = state == SOPHIA_DESKTOP_CONNECTING
		          ? sophia_desktop_connection_finish(&connection, fd.revents)
		          : sophia_desktop_connection_begin(&connection, endpoint.path);
	}
	if (state != SOPHIA_DESKTOP_CONNECTED) return fail("the shell endpoint refused the connection");
	state = sophia_desktop_connection_take(&connection);
	if (sophia_session_pins_open(&qs_login.pins, state, (int) channel))
		return fail("the endpoint and the launcher are not one Session");
	if (sophia_9p_init(&qs_login.role, state, MSIZE, SOPHIA_SS_REQUESTS, SOPHIA_SS_FIDS, storage, bytes)
	    || sophia_9p_init(&qs_login.relay, (int) channel, 4096, 4, 8, relay_storage, sizeof relay_storage)
	    || sophia_la_init(&qs_login.auth, &qs_login.role, &qs_login.relay, "shell", component, now_ms()))
		return fail("sign-in did not start");
	while (!sophia_la_ready(&qs_login.auth)) {
		struct pollfd fds[2] = {{qs_login.role.fd, POLLIN, 0}, {qs_login.relay.fd, POLLIN, 0}};
		if (interrupted) return fail("stopped during sign-in");
		if (now_ms() >= until + REPLY_MS) return fail("sign-in did not finish");
		if (sophia_9p_wants_write(&qs_login.role)) fds[0].events |= POLLOUT;
		if (sophia_9p_wants_write(&qs_login.relay)) fds[1].events |= POLLOUT;
		if ((poll(fds, 2, 20) < 0 && errno != EINTR) || sophia_la_service(&qs_login.auth, now_ms(), 65536))
			return fail("sign-in was refused");
	}
	qs_login.root = sophia_la_root(&qs_login.auth);
	return 0;
}

void qs_login_end(void) {
	if (qs_login.source) (void) sophia_panel_source_unmap(qs_login.source);
	qs_login.source = NULL;
#ifdef QS_SOPHIA_OUTPUT_BAR
	sophia_ob_sources_unmap(qs_login.sources);
#endif
	sophia_session_pins_close(&qs_login.pins);
}

const struct sophia_la_client* qs_sophia_login(void) { return &qs_login.auth; }

void qs_sophia_private(void) {
	const long channel = number("SOPHIA_LAUNCH_AUTH_FD", 3);
	const long pixels = number("SOPHIA_PIXEL_SOURCE_FD", 3);
	if (channel >= 0) (void) fcntl((int) channel, F_SETFD, FD_CLOEXEC);
	if (pixels >= 0) (void) fcntl((int) pixels, F_SETFD, FD_CLOEXEC);
#ifdef QS_SOPHIA_OUTPUT_BAR
	int fds[SOPHIA_OB_MAX_SOURCES], i;
	const char* list = getenv("SOPHIA_PIXEL_SOURCE_FDS");
	const int count = list ? sophia_ob_sources_parse(list, fds) : 0;
	for (i = 0; i < count; i++) (void) fcntl(fds[i], F_SETFD, FD_CLOEXEC);
#endif
}

void qs_sophia_interrupt(void) { interrupted = 1; }

int qs_sophia_interrupted(void) { return interrupted != 0; }
