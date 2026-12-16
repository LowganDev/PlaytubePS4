#include <doctest/doctest.h>

#include <set>
#include <thread>
#include <vector>

#include "core/thread_number.hpp"

using namespace playtube;

TEST_CASE("each thread has its own number, the same all its life (libc++abi's thread id on the PS4)") {
    const unsigned main = core::threadNumber();
    CHECK(main != 0);
    CHECK(main != 0xFFFFFFFFu);  // what the PS4's stub gave every thread
    CHECK(core::threadNumber() == main);
    std::vector<unsigned> numbers(8);
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < numbers.size(); ++i) {
        threads.emplace_back([&numbers, i] {
            numbers[i] = core::threadNumber();
            CHECK(core::threadNumber() == numbers[i]);
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    std::set<unsigned> distinct(numbers.begin(), numbers.end());
    distinct.insert(main);
    CHECK(distinct.size() == numbers.size() + 1);
}

TEST_CASE("two threads initializing the same static: the second waits for the first, nothing aborts") {
    // the case libc++abi took for a recursive initialization on the PS4 (issues #14 and #19)
    CHECK(core::raceOnSlowStatic(std::chrono::milliseconds(60), std::chrono::milliseconds(15)) == 2);
}
