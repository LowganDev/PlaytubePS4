#include <doctest/doctest.h>

#include <string>

#include "core/crash_log.hpp"

using playtube::core::scanCrashes;
using playtube::core::versionAtLeast;

namespace {
const std::string kFirst =
    "crash: Playtube 2.4.0 time 1795980287 signal 11 base 0x400000 address 0x0 rip 0x40008f rsp 0x7eeffac60 rbp "
    "0x7eeffad80\ncontext: 0x0 0x0 0x3\nstack: 0x1474925 0x1474890 0x400050\n";
const std::string kSecond =
    "crash: Playtube 2.4.1 time 1795990000 signal 6 base 0x800000 address 0x10 rip 0x800123 rsp 0x1 rbp 0x2\n"
    "context: 0x0\nstack: 0x800400\n";
}  // namespace

TEST_CASE("crash log: of two records the newest is returned, and the next scan starts at the end") {
    const std::string text = kFirst + kSecond;
    const auto scan = scanCrashes(text, 0);
    REQUIRE(scan.newest.has_value());
    CHECK(scan.newest->version == "2.4.1");
    CHECK(scan.newest->time == 1795990000);
    CHECK(scan.newest->signal == 6);
    CHECK(scan.newest->base == 0x800000);
    CHECK(scan.newest->address == 0x10);
    CHECK(scan.newest->instruction == 0x800123);
    CHECK(scan.newest->stack == std::vector<std::uint64_t>{0x800400});
    CHECK(scan.end == text.size());
    CHECK_FALSE(scanCrashes(text, scan.end).newest.has_value());
}

TEST_CASE("crash log: the first record alone, with its stack") {
    const auto scan = scanCrashes(kFirst, 0);
    REQUIRE(scan.newest.has_value());
    CHECK(scan.newest->version == "2.4.0");
    CHECK(scan.newest->stack == std::vector<std::uint64_t>{0x1474925, 0x1474890, 0x400050});
}

TEST_CASE("crash log: a record whose stack line was cut (the handler faulted again while reading the stack) counts") {
    const std::string cut = kFirst + "crash: Playtube 2.4.0 time 5 signal 11 base 0x400000 address 0x0 rip 0x400001 "
                                     "rsp 0x1 rbp 0x2\ncontext: 0x0\nstack: 0x400111 0x400222 0x4003";
    const auto scan = scanCrashes(cut, kFirst.size());
    REQUIRE(scan.newest.has_value());
    CHECK(scan.newest->instruction == 0x400001);
    CHECK(scan.newest->stack == std::vector<std::uint64_t>{0x400111, 0x400222});  // the cut address is left out
    CHECK(scan.end == cut.size());
}

TEST_CASE("crash log: a record with no stack line at all counts, one whose first line is cut does not") {
    const std::string noStack = "crash: Playtube 2.4.0 time 5 signal 11 base 0x400000 address 0x0 rip 0x400001 rsp 0x0 rbp 0x0\n";
    const auto scan = scanCrashes(noStack, 0);
    REQUIRE(scan.newest.has_value());
    CHECK(scan.newest->stack.empty());
    const std::string cutHead = kFirst + "crash: Playtube 2.4.0 time 5 signal 11 base 0x400000 addr";
    const auto other = scanCrashes(cutHead, kFirst.size());
    CHECK_FALSE(other.newest.has_value());
    CHECK(other.end == cutHead.size());
}

TEST_CASE("crash log: a record written right after a cut one, on the same line, is found") {
    const std::string glued = "crash: Playtube 2.4.0 time 5 signal 11 base 0x400000 address 0x0 rip 0x400001 rsp 0x1 "
                              "rbp 0x2\ncontext: 0x0\nstack: 0x400111 0x4002" + kSecond;
    const auto scan = scanCrashes(glued, 0);
    REQUIRE(scan.newest.has_value());
    CHECK(scan.newest->version == "2.4.1");
    CHECK(scan.newest->instruction == 0x800123);
}

TEST_CASE("crash log: the handler's own fault, recorded right after the cut record of the same moment, is not the crash") {
    // as 1.4.2 wrote it on the console: an illegal instruction, then the fault of the handler reading the stack
    const std::string crash = "crash: Playtube 1.4.2 time 1797183852 signal 4 base 0x400000 address 0x4dd672 rip 0x4dd672 "
                              "rsp 0x7ee3e3ad0 rbp 0x7ee3e3c60\ncontext: 0x0\nstack: 0x4dbd36 0x4e4fb9 0x12e225c";
    const std::string echo = "crash: Playtube 1.4.2 time 1797183852 signal 11 base 0x400000 address 0x7ee3e4000 rip "
                             "0x12dff80 rsp 0x7ee3e3000 rbp 0x7ee3e3100\ncontext: 0x0\nstack: 0x12df150 0x4dbd36\n";
    const auto scan = scanCrashes(crash + echo, 0);
    REQUIRE(scan.newest.has_value());
    CHECK(scan.newest->signal == 4);
    CHECK(scan.newest->instruction == 0x4dd672);
    CHECK(scan.end == crash.size() + echo.size());
    // a later crash glued to a cut record is one of its own
    const std::string later = "crash: Playtube 1.4.2 time 1797184046 signal 6 base 0x400000 address 0x0 rip 0x400123 rsp "
                              "0x1 rbp 0x2\ncontext: 0x0\nstack: 0x400400\n";
    const auto next = scanCrashes(crash + later, 0);
    REQUIRE(next.newest.has_value());
    CHECK(next.newest->signal == 6);
}

TEST_CASE("crash log: a start in the middle of a line, beyond the end, garbage, nothing") {
    const std::string text = kFirst + kSecond;
    const auto middle = scanCrashes(text, 10);  // inside the first record's first line
    REQUIRE(middle.newest.has_value());
    CHECK(middle.newest->version == "2.4.1");
    CHECK_FALSE(scanCrashes(text, text.size() + 500).newest.has_value());
    CHECK(scanCrashes(text, text.size() + 500).end == text.size());
    CHECK_FALSE(scanCrashes("", 0).newest.has_value());
    CHECK_FALSE(scanCrashes("crash: \nstack:\n\x01\x02 rip zz\n", 0).newest.has_value());
    CHECK_FALSE(scanCrashes("crash: Playtube 2.4.0 time x signal y base q address r rip s\nstack: 0x1\n", 0).newest.has_value());
}

TEST_CASE("versions are compared by their numbers") {
    CHECK_FALSE(versionAtLeast("2.3.3", 2, 4));
    CHECK(versionAtLeast("2.4.0", 2, 4));
    CHECK(versionAtLeast("2.10.0", 2, 4));
    CHECK(versionAtLeast("10.0.1", 2, 4));
    CHECK_FALSE(versionAtLeast("1.9.9", 2, 4));
    CHECK_FALSE(versionAtLeast("x", 2, 4));
    CHECK_FALSE(versionAtLeast("", 2, 4));
    CHECK_FALSE(versionAtLeast("2", 2, 4));
}
