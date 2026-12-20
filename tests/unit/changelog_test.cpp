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
    CHECK(versions[0].entries[0].text ==
          "Fixed: Playtube could close at start. The PS4's C library gave all of Playtube's threads the same number. "
          "(reported by @yukera)");
    CHECK(versions[1].entries ==
          std::vector<app::Note>{{"Downloads: one.", false},
                                 {"The interface runs at 60 frames a second instead of 30.", false}});
    CHECK(versions[2].version == "1.0.0");
    CHECK(versions[2].date.empty());
    CHECK(versions[2].entries == std::vector<app::Note>{{"Plain text without a dash.", false}});
    CHECK(app::parseChangelog("").empty());
    CHECK(app::parseChangelog("- an entry before any version\n").empty());
}

TEST_CASE("release notes: the entries of a release's text, bounded") {
    CHECK(app::parseNotes("- A fix.\n") == std::vector<app::Note>{{"A fix.", false}});
    CHECK(app::parseNotes("* One\r\n* Two,\r\n  wrapped\r\n") ==
          std::vector<app::Note>{{"One", false}, {"Two, wrapped", false}});
    CHECK(app::parseNotes("Only a sentence.") == std::vector<app::Note>{{"Only a sentence.", false}});
    CHECK(app::parseNotes("  \n\n").empty());
    std::string many;
    for (int i = 0; i < 500; ++i) {
        many += "- entry\n";
    }
    CHECK(app::parseNotes(many).size() == app::kMaxNoteEntries);
    CHECK(app::parseNotes("- " + std::string(10000, 'x')).front().text.size() == app::kMaxNoteLength);
}

TEST_CASE("the changelog: a version's categories are headings, never versions") {
    const auto versions = app::parseChangelog(
        "## 1.8.0 (2026-12-20)\n"
        "\n"
        "### Features\n"
        "\n"
        "- A repeat button in the player,\n"
        "  wrapped. (requested by @someone)\n"
        "- A second feature.\n"
        "\n"
        "### Improvements\n"
        "\n"
        "- One improvement.\n"
        "\n"
        "### Fixes\n"
        "\n"
        "- A channel's dot stayed.\n"
        "\n"
        "## 1.7.0 (2026-12-18)\n"
        "\n"
        "- Flat one.\n"
        "- Flat two.\n");
    REQUIRE(versions.size() == 2);
    CHECK(versions[0].version == "1.8.0");
    const std::vector<app::Note> expected = {
        {"Features", true},
        {"A repeat button in the player, wrapped. (requested by @someone)", false},
        {"A second feature.", false},
        {"Improvements", true},
        {"One improvement.", false},
        {"Fixes", true},
        {"A channel's dot stayed.", false}};
    CHECK(versions[0].entries == expected);
    CHECK(versions[1].version == "1.7.0");
    CHECK(versions[1].entries == std::vector<app::Note>{{"Flat one.", false}, {"Flat two.", false}});
}

TEST_CASE("release notes: a \"### \" line is a heading") {
    using app::Note;
    CHECK(app::parseNotes("### Fixes\n- One\n") == std::vector<Note>{{"Fixes", true}, {"One", false}});
    CHECK(app::parseNotes("###   \n- One") == std::vector<Note>{{"One", false}});
    CHECK(app::parseNotes("### Fixes\nsome text\n") == std::vector<Note>{{"Fixes", true}, {"some text", false}});
    CHECK(app::parseNotes("- entry\n### Fixes\n") == std::vector<Note>{{"entry", false}, {"Fixes", true}});
    CHECK(app::parseNotes("- entry\n### Fixes\n  more") ==
          std::vector<Note>{{"entry", false}, {"Fixes", true}, {"more", false}});
    CHECK(app::parseNotes("#### Deep") == std::vector<Note>{{"#### Deep", false}});
    CHECK(app::parseNotes("##No space") == std::vector<Note>{{"##No space", false}});
    CHECK(app::parseNotes("### " + std::string(10000, 'x')).front().text.size() == app::kMaxNoteLength);
    std::string many;
    for (int i = 0; i < 100; ++i) {
        many += "### Head\n";
    }
    CHECK(app::parseNotes(many).size() == app::kMaxNoteEntries);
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
