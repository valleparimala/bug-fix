#pragma once
// Graceful shutdown: SIGINT / SIGTERM (Ctrl-C, `docker stop`) set a flag that the service loops
// poll. The one place in the code base that uses <csignal> (a documented MISRA deviation: there is
// no other way to react to `docker stop`).

#include <atomic>

namespace sentinel::core {

// Installs the SIGINT and SIGTERM handlers (idempotent).
void install_shutdown_handlers();

// True once a termination signal has arrived; safe to read from any thread.
[[nodiscard]] const std::atomic<bool>& shutdown_requested();

}  // namespace sentinel::core
