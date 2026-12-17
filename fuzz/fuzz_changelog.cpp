#include <cstddef>
#include <cstdint>
#include <string_view>

#include "app/changelog.hpp"

// The changelog shipped in the package and a release's notes from GitHub (its "body").
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    (void)playtube::app::parseChangelog(text);
    (void)playtube::app::parseNotes(text);
    return 0;
}
