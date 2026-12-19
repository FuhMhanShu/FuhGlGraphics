#pragma once

// WG2a: one place that says whether worker threads exist. A browser build without pthreads
// (Emscripten, no -pthread) cannot start a std::thread: creating one throws, and with
// exceptions off that aborts the page. Code that fans work out to threads asks here and runs
// the work on the calling thread instead (cooperative single-thread path).

#include <algorithm>
#include <thread>

namespace fuhglgraphics {

#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
inline constexpr bool kThreadsAvailable = false;
#else
inline constexpr bool kThreadsAvailable = true;
#endif

/// @brief True when std::thread can be used (false in a browser build without pthreads).
inline constexpr bool threadsAvailable() { return kThreadsAvailable; }

/// @brief Hardware threads to use for a parallel loop: at least 1, exactly 1 without threads.
inline unsigned hardwareThreads() {
    if (!kThreadsAvailable) return 1u;
    return std::max(1u, std::thread::hardware_concurrency());
}

/// @brief Clamps a requested thread count (0 = automatic) to what the platform can start.
inline unsigned usableThreads(unsigned requested) {
    if (!kThreadsAvailable) return 1u;
    return requested > 0 ? requested : hardwareThreads();
}

} // namespace fuhglgraphics
