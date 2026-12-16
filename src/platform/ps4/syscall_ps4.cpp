// syscall() for the whole program on the PS4 (libc++abi's call in particular).
//
// libc++abi asks the calling thread's id with syscall(SYS_gettid) when a thread meets a function-local static
// another thread is initializing: the same id means a recursive initialization, and it aborts. The PS4's C library
// (PacBrew's musl port) has syscall() as a stub that fails (-1, ENOSYS) whatever the number, so every thread had the
// same id: two threads meeting the first initialization of a static ended the app with SIGABRT (issues #14 and #19:
// at start, the renderer's new threads all initialize libc++'s thread data). The executable is linked with
// --wrap=syscall: libc++abi's call (number 20, its SYS_gettid in this toolchain) gets the thread's own number;
// any other number keeps the stub's answer.
#include "core/thread_number.hpp"

extern "C" long __real_syscall(long number, ...);

namespace {

constexpr long kLibcxxabiGettid = 20;

}  // namespace

extern "C" long __wrap_syscall(long number, ...) {
    if (number == kLibcxxabiGettid) {
        return static_cast<long>(playtube::core::threadNumber());
    }
    return __real_syscall(number);
}
