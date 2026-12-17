#include <doctest/doctest.h>

#include <string>

#include "app/changelog.hpp"
#include "core/file_io.hpp"

using namespace playtube;

TEST_CASE("the changelog: each version with its date and its entries, a wrapped entry in one piece") {
    const auto versions = app::parseChangelog(
        "# Changelog\n"
        "\n"
        "## 1.5.1 (2026-12-16)\n"
        "\n"
        "- Fixed: Playtube could close at start. The PS4's C library gave all of Playtube's\n"
        "  threads the same number. (reported by @yukera)\n"
        "\n"
        "## 1.5.0 (2026-12-15)\n"
        "\n"
        "- Downloads: one.\n"
        "- The interface runs at 60 frames a second instead of 30.\r\n"
        "## 1.0.0\n"
        "Plain text without a dash.\n");
    REQUIRE(versions.size() == 3);
    CHECK(versions[0].version == "1.5.1");
    CHECK(versions[0].date == "2026-12-16");
    REQUIRE(versions[0].entries.size() == 1);
    CHECK(versions[0].entries[0] ==
          "Fixed: Playtube could close at start. The PS4's C library gave all of Playtube's threads the same number. "
          "(reported by @yukera)");
    CHECK(versions[1].entries == std::vector<std::string>{"Downloads: one.",
                                                          "The interface runs at 60 frames a second instead of 30."});
    CHECK(versions[2].version == "1.0.0");
    CHECK(versions[2].date.empty());
    CHECK(versions[2].entries == std::vector<std::string>{"Plain text without a dash."});
    CHECK(app::parseChangelog("").empty());
    CHECK(app::parseChangelog("- an entry before any version\n").empty());
}

TEST_CASE("release notes: the entries of a release's text, bounded") {
    CHECK(app::parseNotes("- A fix.\n") == std::vector<std::string>{"A fix."});
    CHECK(app::parseNotes("* One\r\n* Two,\r\n  wrapped\r\n") == std::vector<std::string>{"One", "Two, wrapped"});
    CHECK(app::parseNotes("Only a sentence.") == std::vector<std::string>{"Only a sentence."});
    CHECK(app::parseNotes("  \n\n").empty());
    std::string many;
    for (int i = 0; i < 500; ++i) {
        many += "- entry\n";
    }
    CHECK(app::parseNotes(many).size() == app::kMaxNoteEntries);
    CHECK(app::parseNotes("- " + std::string(10000, 'x')).front().size() == app::kMaxNoteLength);
}

TEST_CASE("the changelog shipped with Playtube reads, its newest version first") {
    std::string text;
    REQUIRE(core::readSmallFile(std::string(PLAYTUBE_SOURCE_DIR) + "/CHANGELOG.md", 1 << 20, text) ==
            core::ReadStatus::Ok);
    const auto versions = app::parseChangelog(text);
    REQUIRE(versions.size() > 10);
    CHECK(versions.front().version == PLAYTUBE_PROJECT_VERSION);
    for (const auto& version : versions) {
        CHECK_FALSE(version.entries.empty());
    }
}
