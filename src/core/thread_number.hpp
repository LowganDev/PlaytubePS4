#pragma once

#include <chrono>

namespace playtube::core {

// A number of the calling thread: its own, the same all its life, never 0 nor 0xFFFFFFFF. On the PS4 it is what
// libc++abi gets as the thread's id (platform/ps4/syscall_ps4.cpp): the C library's syscall() there is a stub that
// fails, which gave every thread the same id, so a thread waiting for another thread's first initialization of a
// function-local static was taken for a recursive initialization and the app aborted (issues #14 and #19).
unsigned threadNumber();

// A check of that case: a thread starts the first initialization of a function-local static that takes `slow`, a
// second thread asks for the same static `gap` later and waits for it. Returns how many threads got its value (2).
// Only the first call races (a static is initialized once).
int raceOnSlowStatic(std::chrono::milliseconds slow, std::chrono::milliseconds gap);

}  // namespace playtube::core
