#include "core/signals.hpp"

#include <signal.h>

#include <cstdio>
#include <cstring>

#ifdef PLAYTUBE_PS4
#include <fcntl.h>
#include <orbis/libkernel.h>

#include <csignal>
#include <cstdint>
#include <ctime>

#include "core/version.hpp"
#endif

namespace playtube::core {

void ignoreBrokenPipes() {
    // zeroed: the PS4 kernel's struct sigaction is laid out differently from musl's (musl passes it as it is), but
    // both start with the handler, so SIG_IGN with no flags and an empty mask reads the same; SIGPIPE is 13 on both
    struct sigaction action;
    std::memset(&action, 0, sizeof action);
    action.sa_handler = SIG_IGN;
    sigaction(SIGPIPE, &action, nullptr);
}

#ifdef PLAYTUBE_PS4

extern "C" {
extern const char __text_start;      // the linker script's: where the app is loaded
extern const char __eh_frame_start;  // and the end of its code and constants
}

namespace {

// The PS4 kernel's (FreeBSD's) own layouts and numbers: musl's headers describe Linux's.
struct KernelSigaction {
    void (*handler)(int, void*, void*);
    int flags;
    std::uint32_t mask[4];
};
constexpr int kSigInfo = 0x40;    // SA_SIGINFO: the handler gets the fault's details
constexpr int kResetHand = 0x04;  // SA_RESETHAND: the default again once caught, so the fault ends the app as before
constexpr int kSignals[] = {4 /* ILL */, 6 /* ABRT */, 8 /* FPE */, 10 /* BUS */, 11 /* SEGV */, 12 /* SYS */};
constexpr std::size_t kInfoAddress = 24;     // siginfo: si_addr
// ucontext: the registers start 64 bytes in on the PS4 (FreeBSD's own layout has them at 16), read on the console
// from the raw words of a deliberate fault; then FreeBSD's amd64 order
constexpr std::size_t kContextRegisters = 64;
constexpr std::size_t kContextRbp = kContextRegisters + 72;
constexpr std::size_t kContextRip = kContextRegisters + 160;
constexpr std::size_t kContextRsp = kContextRegisters + 184;
constexpr std::size_t kContextWords = 40;  // the context's start, raw, should a layout above be wrong
constexpr std::size_t kStackWords = 2048;
constexpr int kStackKept = 64;

struct Line {
    char text[160];
    std::size_t length = 0;
    void add(const char* s) {
        while (*s != 0 && length < sizeof text) {
            text[length++] = *s++;
        }
    }
    void hex(std::uint64_t value) {
        add("0x");
        bool started = false;
        for (int shift = 60; shift >= 0; shift -= 4) {
            const unsigned digit = static_cast<unsigned>(value >> shift) & 0xF;
            if (digit != 0 || started || shift == 0) {
                started = true;
                const char c[2] = {static_cast<char>(digit < 10 ? '0' + digit : 'a' + digit - 10), 0};
                add(c);
            }
        }
    }
    void number(std::uint64_t value) {
        char digits[24];
        int count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0);
        while (count > 0 && length < sizeof text) {
            text[length++] = digits[--count];
        }
    }
    void flush(int fd) {
        sceKernelWrite(fd, text, length);
        length = 0;
    }
};

std::uint64_t word(const void* base, std::size_t offset) {
    std::uint64_t value = 0;
    std::memcpy(&value, static_cast<const char*>(base) + offset, sizeof value);
    return value;
}

bool inCode(std::uint64_t address) {
    return address >= reinterpret_cast<std::uint64_t>(&__text_start) &&
           address < reinterpret_cast<std::uint64_t>(&__eh_frame_start);
}

// where the record goes, made ready before any fault (nothing is formatted in the handler)
char gCrashPath[96] = "";

// set by the first fault: reading the stack below can fault in its turn (another signal than the first comes
// back here), and that second record would hide the first, the only one that tells what happened
volatile std::sig_atomic_t gRecording = 0;

void onFault(int signal, void* info, void* context) {
    if (gRecording != 0) {
        return;  // back to the read that faulted: its signal is the default one again, which ends the app
    }
    gRecording = 1;
    const int fd = sceKernelOpen(gCrashPath, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd < 0) {
        return;
    }
    Line line;
    line.add("crash: Playtube ");
    line.add(version());
    line.add(" time ");
    line.number(static_cast<std::uint64_t>(std::time(nullptr)));
    line.add(" signal ");
    line.number(static_cast<std::uint64_t>(signal));
    line.add(" base ");
    line.hex(reinterpret_cast<std::uint64_t>(&__text_start));
    if (info != nullptr) {
        line.add(" address ");
        line.hex(word(info, kInfoAddress));
    }
    std::uint64_t rsp = 0;
    if (context != nullptr) {
        rsp = word(context, kContextRsp);
        line.add(" rip ");
        line.hex(word(context, kContextRip));
        line.add(" rsp ");
        line.hex(rsp);
        line.add(" rbp ");
        line.hex(word(context, kContextRbp));
    }
    line.add("\n");
    line.flush(fd);
    if (context != nullptr) {
        line.add("context:");
        for (std::size_t i = 0; i < kContextWords; ++i) {
            line.add(" ");
            line.hex(word(context, i * 8));
            if (i % 6 == 5) {
                line.flush(fd);
            }
        }
        line.add("\n");
        line.flush(fd);
    }
    // the return addresses left on the stack; reading past its end faults again, which now ends the app: each
    // address is written as it is found
    if (rsp != 0 && rsp % 8 == 0) {
        line.add("stack:");
        line.flush(fd);
        int kept = 0;
        for (std::size_t i = 0; i < kStackWords && kept < kStackKept; ++i) {
            const std::uint64_t value = word(reinterpret_cast<const void*>(rsp), i * 8);
            if (inCode(value)) {
                line.add(" ");
                line.hex(value);
                line.flush(fd);
                ++kept;
            }
        }
        line.add("\n");
        line.flush(fd);
    }
    sceKernelClose(fd);
}

}  // namespace

void recordCrashes() {
    std::snprintf(gCrashPath, sizeof(gCrashPath), "/data/%s/crash.txt", appFolder());
    KernelSigaction action;
    std::memset(&action, 0, sizeof action);
    action.handler = onFault;
    action.flags = kSigInfo | kResetHand;
    // through musl's declaration (its structure is larger): the kernel reads its own layout from the start
    struct sigaction carrier;
    std::memset(&carrier, 0, sizeof carrier);
    static_assert(sizeof action <= sizeof carrier, "the kernel's sigaction fits in musl's");
    std::memcpy(&carrier, &action, sizeof action);
    for (const int signal : kSignals) {
        sigaction(signal, &carrier, nullptr);
    }
}

#else

void recordCrashes() {}

#endif

}  // namespace playtube::core
