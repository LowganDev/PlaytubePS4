#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace playtube::app {

// What a version brought: "1.5.1", its date as the changelog writes it ("2026-12-16", may be empty), its entries.
struct VersionNotes {
    std::string version;
    std::string date;
    std::vector<std::string> entries;
};

// Bounds on a text that comes from elsewhere (a release's notes from GitHub).
constexpr std::size_t kMaxNoteEntries = 60;
constexpr std::size_t kMaxNoteLength = 2000;

// The entries of a notes text: one per "- " or "* " line, its wrapped lines joined to it with a space; a text
// without such lines is one entry per paragraph. Bounded by kMaxNoteEntries and kMaxNoteLength.
std::vector<std::string> parseNotes(std::string_view text);

// CHANGELOG.md: a version per "## <version> (<date>)" heading, newest first as written, with its entries
// (parseNotes of what follows the heading). Lines before the first version are left out.
std::vector<VersionNotes> parseChangelog(std::string_view text);

}  // namespace playtube::app
