#pragma once

// The C SDK's headers. Most do not declare C linkage themselves, and one has a
// field called slots, which Qt defines as a keyword.

#include <cstddef>
#include <cstdint>

#include <poll.h>

#pragma push_macro("slots")
#undef slots
extern "C" {
#include "sophia_9p_client.h"
#include "sophia_desktop_connection.h"
#include "sophia_launch_auth.h"
#include "sophia_service_session.h"
}
#pragma pop_macro("slots")
