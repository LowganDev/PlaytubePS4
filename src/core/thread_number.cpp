#include "core/thread_number.hpp"

#include <atomic>
#include <thread>

namespace playtube::core {

namespace {

std::atomic<unsigned> gLastNumber{0};
thread_local unsigned tNumber = 0;  // nothing to destroy: no exit handler for the thread is needed

std::chrono::milliseconds gSlow{0};

int slowStatic() {
    static const int value = [] {
        std::this_thread::sleep_for(gSlow);
        return 1;
    }();
    return value;
}

}  // namespace

unsigned threadNumber() {
    if (tNumber == 0) {
        tNumber = ++gLastNumber;  // from 1; 0xFFFFFFFF only after four billion threads
    }
    return tNumber;
}

int raceOnSlowStatic(std::chrono::milliseconds slow, std::chrono::milliseconds gap) {
    gSlow = slow;
    std::atomic<int> got{0};
    std::thread first([&got] { got += slowStatic(); });
    std::this_thread::sleep_for(gap);
    std::thread second([&got] { got += slowStatic(); });  // the static is being made: this one waits
    first.join();
    second.join();
    return got;
}

}  // namespace playtube::core
