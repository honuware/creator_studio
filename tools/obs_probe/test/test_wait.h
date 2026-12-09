#pragma once

#include <functional>

// Test-only, copied from video_library: spins the event loop until a condition
// holds.
//
// Sockets, timers and queued signals only make progress while the event loop
// runs, and a test's main function does not run one. This pumps events until
// the predicate is true or the budget runs out, so an async test fails with a
// readable assertion rather than hanging.
//
// Returns the predicate's final value, so callers can assert on it.
bool waitForCondition(const std::function<bool()>& predicate, int timeoutMs = 5000);

// Pumps the event loop for a fixed span, for the rare case of asserting that
// something did NOT happen.
void pumpEventLoop(int durationMs = 50);
