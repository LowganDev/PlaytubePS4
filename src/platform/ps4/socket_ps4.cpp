// socket() and socketpair() for the whole program on the PS4 (curl's connections in particular).
//
// musl's headers give SOCK_CLOEXEC and SOCK_NONBLOCK their Linux values (0x80000 and 0x800), which the PS4 kernel
// (FreeBSD) does not know: curl's TCP sockets were refused with "Protocol not supported". The executable is linked
// with --wrap=socket --wrap=socketpair: every call lands here, the flags are removed (there is no exec on the PS4)
// and non-blocking mode is set with fcntl, whose O_NONBLOCK is already the FreeBSD value.
//
// A TCP socket of the console starts with a 64 KB receive buffer: one connection then carries at most 64 KB per
// round trip, about 0.7 MB/s from the far servers YouTube sends this console to (95 ms away). Each IPv4 stream
// socket asks for the most the kernel gives (512 KiB) here, before it connects: the window scale is agreed then.
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>

#include "core/log.hpp"

extern "C" int __real_socket(int domain, int type, int protocol);
extern "C" int __real_socketpair(int domain, int type, int protocol, int fds[2]);

namespace {

constexpr int kLinuxCloexec = 02000000;
constexpr int kLinuxNonblock = 04000;
constexpr int kReceiveBuffer = 512 * 1024;  // the kernel's most: 2 MiB asked gave 524288

std::atomic<bool> gReceiveBufferLogged{false};

bool makeNonblocking(int fd) {
    const int flags = fcntl(fd, F_GETFL);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

int receiveBuffer(int fd) {  // -1: not known
    int bytes = -1;
    socklen_t length = sizeof bytes;
    return getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bytes, &length) == 0 ? bytes : -1;
}

// SO_RCVBUF is a socket-level option (FreeBSD's values in these headers); a refusal leaves the socket as it is.
void widenReceiveBuffer(int fd) {
    const bool log = !gReceiveBufferLogged.exchange(true);  // the first socket of the run tells what it got
    const int before = log ? receiveBuffer(fd) : 0;
    const int wanted = kReceiveBuffer;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &wanted, sizeof wanted);
    if (log) {
        PF_LOG_INFO("network: TCP receive buffer %d -> %d", before, receiveBuffer(fd));
    }
}

}  // namespace

extern "C" int __wrap_socket(int domain, int type, int protocol) {
    const bool nonblocking = (type & kLinuxNonblock) != 0;
    const int plainType = type & ~(kLinuxCloexec | kLinuxNonblock);
    const int fd = __real_socket(domain, plainType, protocol);
    if (fd >= 0 && nonblocking && !makeNonblocking(fd)) {
        close(fd);
        return -1;
    }
    if (fd >= 0 && domain == AF_INET && plainType == SOCK_STREAM) {
        widenReceiveBuffer(fd);
    }
    return fd;
}

extern "C" int __wrap_socketpair(int domain, int type, int protocol, int fds[2]) {
    const bool nonblocking = (type & kLinuxNonblock) != 0;
    if (__real_socketpair(domain, type & ~(kLinuxCloexec | kLinuxNonblock), protocol, fds) != 0) {
        return -1;
    }
    if (nonblocking && (!makeNonblocking(fds[0]) || !makeNonblocking(fds[1]))) {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    return 0;
}
