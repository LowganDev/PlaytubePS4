#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "player/engine.hpp"
#include "support/fake_server.hpp"
#include "support/files.hpp"

using namespace playtube;

namespace {

const std::string kClip = std::string(PLAYTUBE_TEST_FIXTURES) + "/media/clip.mp4";
const std::string kSquare = std::string(PLAYTUBE_TEST_FIXTURES) + "/media/square.mp4";
const std::string kSubtitle = std::string(PLAYTUBE_TEST_FIXTURES) + "/media/one.vtt";

// The main loop of a test: waits for the engine's wake-ups, renders, collects events.
class Pump {
public:
    explicit Pump(bool loop = false, player::EngineOptions options = {}) {
        options.audioOutput = "null";
        options.loop = loop;
        engine = player::Engine::create(options, [this] {
            std::lock_guard<std::mutex> lock(mutex_);
            woken_ = true;
            wake_.notify_one();
        });
    }

    // Runs until `done` returns true or `ms` elapse; false on timeout.
    template <typename Done>
    bool until(int ms, Done done) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end) {
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait_for(lock, std::chrono::milliseconds(20), [this] { return woken_; });
                woken_ = false;
            }
            for (player::EngineEvent event : engine->drainEvents()) {
                events.push_back(event);
            }
            engine->renderIfDue(frame);
            engine->holdEnd(hold);
            if (done()) {
                return true;
            }
        }
        return false;
    }

    bool saw(player::EngineEvent event) const {
        for (player::EngineEvent e : events) {
            if (e == event) {
                return true;
            }
        }
        return false;
    }

    std::unique_ptr<player::Engine> engine;
    player::VideoFrame frame;
    std::vector<player::EngineEvent> events;
    bool hold = false;  // holdEnd, asked at every turn as the player does

private:
    std::mutex mutex_;
    std::condition_variable wake_;
    bool woken_ = false;
};

}  // namespace

TEST_CASE("the engine renders frames of a local clip") {
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(kClip, 0);
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FirstFrame) && pump.frame.serial > 0; }));
    CHECK(pump.frame.width == 320);
    CHECK(pump.frame.height == 180);
    REQUIRE(pump.frame.pixels.size() >= 320u * 180u * 4u);
    bool lit = false;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16 * 4; ++x) {
            lit = lit || pump.frame.pixels[static_cast<std::size_t>(y * 320 * 4 + x)] != 0;
        }
    }
    CHECK(lit);
}

TEST_CASE("the engine seeks and pauses") {
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(kClip, 0);
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FirstFrame); }));
    pump.events.clear();
    pump.engine->seekTo(2.0);
    REQUIRE(pump.until(5000, [&] { return pump.saw(player::EngineEvent::Seeked); }));
    CHECK(pump.engine->state().position >= 1.9);
    pump.engine->setPaused(true);
    pump.until(300, [] { return false; });
    CHECK(pump.engine->state().paused);
}

TEST_CASE("the engine reports the end of the file") {
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(kClip, 3.5);
    CHECK(pump.until(8000, [&] { return pump.saw(player::EngineEvent::EndOfFile); }));
}

TEST_CASE("a looping engine (a Short) starts the file again at its end instead of ending") {
    Pump pump(true);
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(kClip, 3.5);
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FirstFrame); }));
    bool lateSeen = false;
    const bool wrapped = pump.until(8000, [&] {
        const double position = pump.engine->state().position;
        lateSeen = lateSeen || position >= 3.4;
        return lateSeen && position > 0.2 && position < 2.0;
    });
    CHECK(wrapped);
    CHECK_FALSE(pump.saw(player::EngineEvent::EndOfFile));
}

TEST_CASE("a missing file is an engine error, not a crash") {
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.engine->load("/nonexistent/playtube.mp4", 0);
    CHECK(pump.until(5000, [&] { return pump.saw(player::EngineEvent::Error); }));
}

TEST_CASE("an external subtitle file is added to the engine") {
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(kClip, 0);
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FileLoaded); }));
    pump.engine->addSubtitle(kSubtitle, true);
    pump.until(500, [] { return false; });
    CHECK(pump.engine->state().subtitleTrack > 0);
    CHECK_FALSE(pump.saw(player::EngineEvent::Error));
}

TEST_CASE("rendering never waits for the picture's display time") {
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(kClip, 0);
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FirstFrame); }));
    double slowest = 0;
    const std::uint64_t first = pump.frame.serial;
    pump.until(1500, [&] {
        slowest = std::max(slowest, pump.engine->stats().renderMs);
        return false;
    });
    CHECK(pump.frame.serial > first + 10);  // it keeps playing
    CHECK(slowest < 30.0);  // a 25 fps picture would block up to 40 ms (a busy machine under ASan: about 15-18 ms)
}

TEST_CASE("the player never runs scripts or configuration, nor follows a file to other files or fonts") {
    const auto options = playtube::player::hardeningOptions();
    const auto has = [&](const char* name, const char* value) {
        for (const auto& option : options) {
            if (std::string(option.first) == name) {
                return std::string(option.second) == value;
            }
        }
        return false;
    };
    CHECK(has("config", "no"));
    CHECK(has("load-scripts", "no"));
    CHECK(has("ytdl", "no"));
    CHECK(has("input-default-bindings", "no"));
    CHECK(has("embeddedfonts", "no"));  // fonts attached to a file never reach FreeType
    CHECK(has("access-references", "no"));
    CHECK(has("load-unsafe-playlists", "no"));
}

TEST_CASE("a hardening option this mpv does not know is a warning, except ytdl (built without Lua)") {
    CHECK(playtube::player::optionMayBeMissing("ytdl"));
    for (const auto& option : playtube::player::hardeningOptions()) {
        if (std::string(option.first) != "ytdl") {
            CHECK_FALSE(playtube::player::optionMayBeMissing(option.first));
        }
    }
}

TEST_CASE("a separate audio stream is played with the video, and the speed changes") {
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(kClip, 0, kClip);  // the clip's own file as the external audio
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FirstFrame); }));
    CHECK(pump.engine->state().tracks >= 3);  // its video and audio, and the external audio
    CHECK_FALSE(pump.saw(player::EngineEvent::Error));
    pump.engine->setSpeed(1.5);
    pump.until(200, [] { return false; });
    CHECK(pump.engine->state().speed == doctest::Approx(1.5));
    pump.engine->load(kClip, 0);  // the next file has no external audio any more
    pump.events.clear();
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FileLoaded); }));
    CHECK(pump.engine->state().tracks == 2);
}

TEST_CASE("an HLS playlist (a live stream) opens its segments; other files still cannot open other files") {
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.engine->loadPlaylist(std::string(PLAYTUBE_TEST_FIXTURES) + "/media/hls/live.m3u8");
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FirstFrame); }));
    CHECK_FALSE(pump.saw(player::EngineEvent::Error));
    pump.events.clear();
    pump.engine->load(std::string(PLAYTUBE_TEST_FIXTURES) + "/media/hls/live.m3u8", 0);  // not as a playlist
    CHECK(pump.until(8000, [&] { return pump.saw(player::EngineEvent::Error); }));
}

TEST_CASE("the engine plays faster at a higher speed, within 0.5 to 2") {
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(kClip, 0);
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FirstFrame); }));
    pump.engine->setSpeed(2.0);
    CHECK(pump.engine->speed() == doctest::Approx(2.0));
    const double from = pump.engine->state().position;
    const auto start = std::chrono::steady_clock::now();
    pump.until(800, [] { return false; });
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const double advanced = pump.engine->state().position - from;
    CHECK(advanced / wall > 1.4);  // about 2 (sanitizer builds are slower to start)
    pump.engine->setSpeed(3.0);
    CHECK(pump.engine->speed() == doctest::Approx(2.0));
    pump.engine->setSpeed(0.1);
    CHECK(pump.engine->speed() == doctest::Approx(0.5));
}

namespace {
// the clip with "Bonjour" at 1 s: how many pixels of the bottom third differ from the same picture without it
int subtitlePixels(const player::EngineOptions& base) {
    Pump pump(false, base);
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(kClip, 1.0);
    pump.engine->setPaused(true);
    REQUIRE(pump.until(8000, [&] {
        return pump.saw(player::EngineEvent::FirstFrame) && pump.saw(player::EngineEvent::Seeked);
    }));
    const player::VideoFrame plain = pump.frame;
    pump.engine->addSubtitle(kSubtitle, true);
    REQUIRE(pump.until(8000, [&] {
        const auto tracks = pump.engine->tracks();
        return std::any_of(tracks.begin(), tracks.end(), [](const auto& t) { return !t.audio && t.selected; });
    }));
    // a paused picture is not always drawn again once the track is there: a jump to where it stands draws it
    pump.events.clear();
    pump.engine->seekTo(1.0);
    // without the subtitle in any picture, the count below is 0
    pump.until(8000, [&] { return pump.saw(player::EngineEvent::Seeked) && pump.frame.pixels != plain.pixels; });
    const player::VideoFrame shown = pump.frame;
    REQUIRE(plain.pixels.size() == shown.pixels.size());
    // the same video picture: above the subtitle nothing moved
    const auto above = static_cast<std::ptrdiff_t>(plain.width * (plain.height * 2 / 3) * 4);
    CHECK(std::equal(plain.pixels.begin(), plain.pixels.begin() + above, shown.pixels.begin()));
    int changed = 0;
    for (int y = plain.height * 2 / 3; y < plain.height; ++y) {
        for (int x = 0; x < plain.width; ++x) {
            const std::size_t at = (static_cast<std::size_t>(y) * static_cast<std::size_t>(plain.width) + static_cast<std::size_t>(x)) * 4;
            int d = 0;
            for (int c = 0; c < 3; ++c) {
                d += std::abs(int(plain.pixels[at + static_cast<std::size_t>(c)]) - int(shown.pixels[at + static_cast<std::size_t>(c)]));
            }
            changed += d > 30 ? 1 : 0;
        }
    }
    return changed;
}
}  // namespace

TEST_CASE("subtitles: larger with a bigger scale, and a box behind them when asked") {
    player::EngineOptions options;
    options.fontsDir = std::string(PLAYTUBE_SOURCE_DIR) + "/resources/fonts";
    const int normal = subtitlePixels(options);
    MESSAGE("normal " << normal);
    REQUIRE(normal > 50);
    options.subtitleScale = 1.5;
    const int large = subtitlePixels(options);
    MESSAGE("large " << large);
    CHECK(large > normal * 3 / 2);
    options.subtitleScale = 1.0;
    options.subtitleBackground = true;
    const int boxed = subtitlePixels(options);
    MESSAGE("boxed " << boxed);
    CHECK(boxed > normal * 2);
}

TEST_CASE("a picture whose rows are not on 64 bytes (270 px wide) is drawn and packed into the frame") {
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(kSquare, 0);
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FirstFrame) && pump.frame.serial > 2; }));
    REQUIRE(pump.frame.width == 270);
    REQUIRE(pump.frame.height == 270);
    CHECK(pump.frame.pixels.size() == 270u * 270u * 4u);
    // testsrc2 is not one flat colour: rows packed at the wrong offset would make the left column shift
    std::size_t differing = 0;
    for (std::size_t i = 4; i < pump.frame.pixels.size(); i += 4) {
        differing += pump.frame.pixels[i] != pump.frame.pixels[0] ? 1 : 0;
    }
    CHECK(differing > 1000);
    // the first pixel of each row matches the left edge of the picture above it (no diagonal drift)
    int drift = 0;
    for (int y = 1; y < 270; ++y) {
        const auto* row = &pump.frame.pixels[static_cast<std::size_t>(y) * 270 * 4];
        const auto* above = &pump.frame.pixels[static_cast<std::size_t>(y - 1) * 270 * 4];
        drift += std::abs(int(row[0]) - int(above[0])) > 40 ? 1 : 0;
    }
    CHECK(drift < 20);
}

#include <atomic>
#include <cstdio>
#include <dirent.h>
#include <stdlib.h>
#include <unistd.h>
#include <fstream>
#include <sstream>

namespace {

std::string fileBytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream all;
    all << in.rdbuf();
    return all.str();
}

int entriesIn(const std::string& folder) {
    int count = 0;
    if (DIR* dir = opendir(folder.c_str())) {
        while (const dirent* entry = readdir(dir)) {
            count += entry->d_name[0] != '.' ? 1 : 0;
        }
        closedir(dir);
    }
    return count;
}

}  // namespace

// mpv's disk cache never frees the folder's name (demux/cache.c gives it no owner): about a hundred bytes for each
// file opened that way, which LeakSanitizer reports inside libmpv. Not run under the sanitizers for that reason.
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define PLAYTUBE_SKIP_DISK_CACHE_TEST 1
#endif
#endif
#ifndef PLAYTUBE_SKIP_DISK_CACHE_TEST
#define PLAYTUBE_SKIP_DISK_CACHE_TEST 0
#endif

TEST_CASE("the whole file is read ahead to the disk: loaded to its end while paused, nothing left in the folder" *
          doctest::skip(PLAYTUBE_SKIP_DISK_CACHE_TEST != 0)) {
    char name[] = "/tmp/playtube-engine-cache-XXXXXX";
    REQUIRE(mkdtemp(name) != nullptr);
    const std::string folder = name;
    player::EngineOptions options;
    options.cacheDir = folder;
    options.cacheSeconds = 3600;
    {
        Pump pump(false, options);
        REQUIRE(pump.engine != nullptr);
        pump.engine->setPaused(true);
        pump.engine->load(kClip, 0);
        CHECK(pump.until(5000, [&] { return pump.engine->state().loadedToEnd; }));
        const player::Engine::State state = pump.engine->state();
        CHECK(state.duration > 0);
        CHECK(state.position < 1);  // paused at the start, and the end is already there
        CHECK(entriesIn(folder) == 0);  // mpv's files are removed as soon as they are made
    }
    CHECK(rmdir(folder.c_str()) == 0);  // empty
    // without the folder the engine does not say "loaded" (it would have to ask mpv at every frame)
    Pump plain;
    plain.engine->setPaused(true);
    plain.engine->load(kClip, 0);
    CHECK(plain.until(5000, [&] { return plain.saw(player::EngineEvent::FileLoaded); }));
    CHECK_FALSE(plain.engine->state().loadedToEnd);
}

TEST_CASE("a file whose address tells its size is read by bounded ranges; a refused range is an error") {
    const std::string bytes = fileBytes(kClip);
    REQUIRE(bytes.size() > 1000);
    const std::string address = "https://files.invalid/clip?itag=18&clen=" + std::to_string(bytes.size()) + "&dur=4";
    std::mutex mutex;
    std::vector<std::pair<std::int64_t, std::int64_t>> asked;
    std::atomic<bool> refuse{false};
    player::EngineOptions options;
    options.readRange = [&](const std::string& url, std::int64_t first, std::int64_t last, std::string& out,
                            const core::CancelToken&) {
        const std::lock_guard<std::mutex> lock(mutex);
        asked.emplace_back(first, last);
        if (refuse || url != address || first < 0 || last >= static_cast<std::int64_t>(bytes.size()) || last < first) {
            return player::RangeRead::Refused;
        }
        out = bytes.substr(static_cast<std::size_t>(first), static_cast<std::size_t>(last - first + 1));
        return player::RangeRead::Done;
    };
    {
        Pump pump(false, options);
        REQUIRE(pump.engine != nullptr);
        pump.engine->load(address, 0);
        CHECK(pump.until(5000, [&] { return pump.frame.serial > 0; }));
        CHECK(pump.frame.width > 0);
        pump.engine->seekTo(2.0);
        CHECK(pump.until(5000, [&] { return pump.saw(player::EngineEvent::Seeked); }));
        CHECK(pump.until(8000, [&] { return pump.saw(player::EngineEvent::EndOfFile); }));
        const std::lock_guard<std::mutex> lock(mutex);
        REQUIRE_FALSE(asked.empty());
        for (const auto& range : asked) {  // every request bounded, inside the file
            CHECK(range.first >= 0);
            CHECK(range.second >= range.first);
            CHECK(range.second < static_cast<std::int64_t>(bytes.size()));
            CHECK(range.second - range.first < 8 * 1024 * 1024);
        }
    }
    // an address without a size is opened as before (here: no such host, so an error, and the reader is not asked)
    {
        std::size_t before = 0;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            before = asked.size();
        }
        Pump pump(false, options);
        pump.engine->load("/no/such/file.mp4", 0);
        CHECK(pump.until(5000, [&] { return pump.saw(player::EngineEvent::Error); }));
        const std::lock_guard<std::mutex> lock(mutex);
        CHECK(asked.size() == before);
    }
    refuse = true;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        asked.clear();
    }
    Pump refused(false, options);
    refused.engine->load(address, 0);
    CHECK(refused.until(5000, [&] { return refused.saw(player::EngineEvent::Error); }));
    const std::lock_guard<std::mutex> lock(mutex);
    CHECK(asked.size() == 1);  // a refusal is not asked again
}

TEST_CASE("a range the network loses is asked again, half as long, and the file plays") {
    const std::string bytes = fileBytes(kClip);
    const std::string address = "https://files.invalid/clip?itag=18&clen=" + std::to_string(bytes.size()) + "&dur=4";
    std::mutex mutex;
    std::vector<std::pair<std::int64_t, std::int64_t>> asked;
    player::EngineOptions options;
    options.readRange = [&](const std::string&, std::int64_t first, std::int64_t last, std::string& out,
                            const core::CancelToken&) {
        const std::lock_guard<std::mutex> lock(mutex);
        asked.emplace_back(first, last);
        if (asked.size() <= 3) {
            return player::RangeRead::Failed;  // a cut of the connection: some 1.5 s
        }
        out = bytes.substr(static_cast<std::size_t>(first), static_cast<std::size_t>(last - first + 1));
        return player::RangeRead::Done;
    };
    Pump pump(false, options);
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(address, 0);
    CHECK(pump.until(5000, [&] { return pump.frame.serial > 0; }));
    CHECK_FALSE(pump.saw(player::EngineEvent::Error));
    const std::lock_guard<std::mutex> lock(mutex);
    REQUIRE(asked.size() >= 2);
    CHECK(asked[1].first == asked[0].first);
    CHECK(asked[1].second - asked[1].first < asked[0].second - asked[0].first);  // shorter the second time
}

TEST_CASE("a file the network stops giving: the end that follows is told as a cut, and it is not asked again at once") {
    const std::string bytes = fileBytes(kClip);
    const std::string address = "https://files.invalid/clip?itag=18&clen=" + std::to_string(bytes.size()) + "&dur=4";
    std::atomic<int> failures{0};
    const std::int64_t half = static_cast<std::int64_t>(bytes.size() / 2);
    player::EngineOptions options;
    options.rangeRetrySeconds = 0.2;
    options.readRange = [&](const std::string&, std::int64_t first, std::int64_t last, std::string& out,
                            const core::CancelToken&) {
        if (last >= half && first > 0) {
            ++failures;
            return player::RangeRead::Failed;
        }
        out = bytes.substr(static_cast<std::size_t>(first), static_cast<std::size_t>(last - first + 1));
        return player::RangeRead::Done;
    };
    Pump pump(false, options);
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(address, 0);
    CHECK_FALSE(pump.engine->state().readFailed);
    CHECK(pump.until(8000, [&] {
        return pump.saw(player::EngineEvent::EndOfFile) || pump.saw(player::EngineEvent::Error);
    }));
    CHECK(pump.engine->state().readFailed);
    CHECK(failures >= 2);  // asked again...
    CHECK(failures <= 6);  // ...but not at each of mpv's reads
}

namespace {

// The 16 s clip as the picture's file and as the separate sound's, whose bytes past `soundCut` answer as `sound` says.
struct SeparateSound {
    explicit SeparateSound(const std::string& clip = std::string(PLAYTUBE_TEST_FIXTURES) + "/media/long.mp4")
        : bytes(fileBytes(clip)) {}
    std::int64_t soundCut = 150000;
    const std::string bytes;
    const std::string size = "&clen=" + std::to_string(bytes.size());
    const std::string picture = "https://files.invalid/picture?itag=137" + size;
    const std::string audio = "https://files.invalid/sound?itag=140" + size;
    std::atomic<int> cut{0};             // the sound's requests past the cut
    std::atomic<std::int64_t> given{0};  // the sound came up to here

    player::EngineOptions options(std::function<player::RangeRead(int)> sound) {
        player::EngineOptions options;
        options.rangeRetrySeconds = 0.2;
        options.readRange = [this, sound](const std::string& url, std::int64_t first, std::int64_t last,
                                          std::string& out, const core::CancelToken&) {
            if (url == audio && last >= soundCut) {
                const player::RangeRead answer = sound(++cut);
                if (answer != player::RangeRead::Done) {
                    return answer;
                }
            }
            out = bytes.substr(static_cast<std::size_t>(first), static_cast<std::size_t>(last - first + 1));
            if (url == audio) {
                given = std::max<std::int64_t>(given, last + 1);
            }
            return player::RangeRead::Done;
        };
        return options;
    }
};

}  // namespace

TEST_CASE("the separate sound's file fails for longer than a read is tried: asked until it comes") {
    SeparateSound files;
    Pump pump(false, files.options([](int request) {
        return request <= 4 ? player::RangeRead::Failed : player::RangeRead::Done;  // some 3.5 s
    }));
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(files.picture, 0, files.audio);
    CHECK(pump.until(9000, [&] { return files.given == static_cast<std::int64_t>(files.bytes.size()); }));
    CHECK_FALSE(pump.engine->state().soundEnded);
    CHECK_FALSE(pump.engine->state().readFailed);
    CHECK_FALSE(pump.saw(player::EngineEvent::Error));
}

TEST_CASE("the separate sound's file refused on the way: told once what was read of it has been played") {
    SeparateSound files;
    Pump pump(false, files.options([](int) { return player::RangeRead::Refused; }));
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(files.picture, 0, files.audio);
    REQUIRE(pump.until(8000, [&] { return pump.engine->state().position > 1; }));
    CHECK(files.cut == 1);  // refused already, and never asked again
    CHECK_FALSE(pump.engine->state().soundEnded);
    pump.engine->seekTo(0.5);  // still in what was read
    pump.until(500, [&] { return pump.engine->state().soundEnded; });
    CHECK_FALSE(pump.engine->state().soundEnded);
    CHECK(pump.until(9000, [&] { return pump.engine->state().soundEnded; }));
    CHECK(pump.engine->state().position > 2);
    CHECK(pump.engine->state().position < 8);
    CHECK_FALSE(pump.engine->state().readFailed);
    CHECK(files.cut == 1);
}

TEST_CASE("the player closes at once while the separate sound is asked again") {
    SeparateSound files;
    Pump pump(false, files.options([](int) { return player::RangeRead::Failed; }));
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(files.picture, 0, files.audio);
    CHECK(pump.until(9000, [&] { return files.cut >= 5; }));  // a 4 s wait begins
    const auto started = std::chrono::steady_clock::now();
    pump.engine.reset();
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(1));
}

TEST_CASE("the separate sound never comes: the picture starts without it, and the sound is told as missing") {
    SeparateSound files(kSquare);  // a picture without a sound of its own, as YouTube's
    files.soundCut = 0;
    Pump pump(false, files.options([](int) { return player::RangeRead::Failed; }));
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(files.picture, 0, files.audio);
    CHECK(pump.until(8000, [&] { return pump.frame.serial > 0; }));
    CHECK(pump.until(3000, [&] { return pump.engine->state().soundEnded; }));
    CHECK(files.cut <= 6);  // tried a few times, no more
}

TEST_CASE("the separate sound stops coming at a jump: the picture goes on from there, not frozen for good") {
    std::atomic<bool> jumped{false};
    SeparateSound files;
    bool waiting = false;
    SUBCASE("the sound was still coming") {}
    SUBCASE("the sound was already being asked again") { waiting = true; }
    CAPTURE(waiting);
    Pump pump(false, files.options([&jumped, waiting](int request) {
        if (waiting || request > 1) {
            return player::RangeRead::Failed;
        }
        for (int i = 0; i < 500 && !jumped; ++i) {  // on its way when the jump is made
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return player::RangeRead::Done;
    }));
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(files.picture, 0, files.audio);
    REQUIRE(pump.until(8000, [&] { return pump.engine->state().position > 0.5 && files.cut >= (waiting ? 3 : 1); }));
    pump.engine->seekTo(12);
    jumped = true;
    CHECK(pump.until(8000, [&] { return pump.engine->state().position > 13; }));
    CHECK(pump.engine->state().soundEnded);
}

TEST_CASE("a subtitle asked for at a jump whose sound is late: shown once the sound came, though paused") {
    std::atomic<bool> held{false};
    SeparateSound files;
    files.soundCut = 0;  // every request of the sound
    player::EngineOptions options = files.options([&held](int) {
        for (int i = 0; i < 1000 && held; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return player::RangeRead::Done;
    });
    options.fontsDir = std::string(PLAYTUBE_SOURCE_DIR) + "/resources/fonts";
    std::atomic<bool> sent{false};
    test::FakeServer server{test::TlsMode::CaSigned};
    server.http().Get("/slow", [&sent](const httplib::Request&, httplib::Response& response) {
        for (int i = 0; i < 500 && !sent; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        response.set_content(fileBytes(kSubtitle), "text/vtt");
    });
    server.start();
    options.caFile = test::fixturePath("tls/ca.crt");
    std::string first = kSubtitle;
    const std::string other = "WEBVTT\n\n00:00.000 --> 00:03.000\nBonsoir\n";
    bool pausedAfter = false;
    bool off = false;
    bool another = false;
    int listed = 1;
    SUBCASE("paused first") {}
    SUBCASE("paused first, turned off meanwhile") {
        off = true;
        listed = 0;
    }
    SUBCASE("asked for first, then paused") { pausedAfter = true; }
    SUBCASE("asked for first, then paused, turned off meanwhile") { pausedAfter = off = true; }
    SUBCASE("asked for first, then paused, turned off while it was on its way") {
        pausedAfter = off = true;
        first = server.baseUrl() + "/slow";
        listed = 0;
    }
    SUBCASE("asked for first, then paused, another chosen meanwhile") {
        pausedAfter = another = true;
        listed = 2;
    }
    SUBCASE("asked for first, then paused, another chosen while it was on its way") {
        pausedAfter = another = true;
        first = server.baseUrl() + "/slow";
    }
    CAPTURE(pausedAfter);
    CAPTURE(off);
    CAPTURE(another);
    CAPTURE(first);
    Pump pump(false, options);
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(files.picture, 10, files.audio);
    pump.engine->setPaused(true);
    REQUIRE(pump.until(8000, [&] {
        return pump.saw(player::EngineEvent::FirstFrame) && pump.saw(player::EngineEvent::Seeked);
    }));
    held = true;
    pump.events.clear();
    const player::VideoFrame before = pump.frame;
    pump.engine->seekTo(1);  // (before play goes on: no picture of the old place comes in between)
    pump.engine->setPaused(!pausedAfter);
    const bool arrived = pump.until(8000, [&] { return pump.frame.pixels != before.pixels; });
    const player::VideoFrame plain = pump.frame;
    const bool waits = !pump.saw(player::EngineEvent::Seeked);
    pump.engine->addSubtitle(first, true);
    pump.until(500, [] { return false; });
    pump.engine->setPaused(true);
    if (another) {
        pump.engine->addSubtitle("memory://" + other, true);
    } else if (off) {
        pump.engine->setSubtitleTrack(0);
    }
    sent = true;
    held = false;
    REQUIRE(arrived);
    REQUIRE(waits);
    bool drawn = false;
    bool gone = false;
    pump.until(1500, [&] {
        gone = gone || (drawn && pump.frame.pixels == plain.pixels);
        drawn = drawn || pump.frame.pixels != plain.pixels;
        return false;
    });
    CHECK(pump.saw(player::EngineEvent::Seeked));
    CHECK(drawn == !off);
    CHECK_FALSE(gone);  // once there, it does not go and come back
    CHECK(pump.engine->state().paused);
    int subtitles = 0;
    std::string selected;
    for (const player::Engine::Track& track : pump.engine->tracks()) {
        subtitles += track.audio ? 0 : 1;
        selected = !track.audio && track.selected ? track.title : selected;
    }
    CHECK(subtitles == listed);
    CHECK(selected == (off ? "" : another ? other : "one.vtt"));
}

TEST_CASE("a subtitle turned off or replaced while it is on its way does not come back; one only listed is not lost") {
    std::atomic<bool> asked{false};
    std::atomic<bool> sent{false};
    test::FakeServer server{test::TlsMode::CaSigned};
    server.http().Get("/slow", [&](const httplib::Request&, httplib::Response& response) {
        asked = true;
        for (int i = 0; i < 1000 && !sent; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        response.set_content(fileBytes(kSubtitle), "text/vtt");
    });
    server.start();
    player::EngineOptions options;
    options.caFile = test::fixturePath("tls/ca.crt");
    const std::string other = "WEBVTT\n\n00:00.000 --> 00:03.000\nBonsoir\n";
    bool paused = false;
    bool another = false;
    bool onlyListed = false;
    SUBCASE("playing, turned off") {}
    SUBCASE("playing, another chosen") { another = true; }
    SUBCASE("paused, turned off") { paused = true; }
    SUBCASE("only listed, another chosen") { another = onlyListed = true; }
    CAPTURE(paused);
    CAPTURE(another);
    CAPTURE(onlyListed);
    Pump pump(false, options);
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(std::string(PLAYTUBE_TEST_FIXTURES) + "/media/long.mp4", 0);
    pump.engine->setPaused(paused);
    REQUIRE(pump.until(8000, [&] {
        return pump.saw(player::EngineEvent::FirstFrame) && pump.saw(player::EngineEvent::Seeked);
    }));
    pump.engine->addSubtitle(server.baseUrl() + "/slow", !onlyListed);
    const bool begun = pump.until(8000, [&] { return asked.load(); });
    if (another) {
        pump.engine->addSubtitle("memory://" + other, true);
    } else {
        pump.engine->setSubtitleTrack(0);
    }
    sent = true;
    REQUIRE(begun);
    std::string selected;
    const bool came = pump.until(1500, [&] {
        bool listed = false;
        selected.clear();
        for (const player::Engine::Track& track : pump.engine->tracks()) {
            listed = listed || track.title == "slow";
            selected = !track.audio && track.selected ? track.title : selected;
        }
        return listed && (!onlyListed || selected == other);
    });
    CHECK(came == onlyListed);
    CHECK(selected == (another ? other : ""));
    CHECK(pump.engine->state().paused == paused);
}

TEST_CASE("a file played to its end without its sound: the sound is still told over, until the next file") {
    SeparateSound files;
    Pump pump(false, files.options([](int) { return player::RangeRead::Refused; }));
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(files.picture, 14, files.audio);
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::EndOfFile); }));
    CHECK(pump.engine->state().soundEnded);
    const int before = files.cut;
    pump.engine->load(files.picture, 0, files.audio);  // its start has its sound, some 3 s of it
    bool told = false;
    for (int i = 0; i < 70; ++i) {  // refused before the new file's events are read
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        told = told || pump.engine->state().soundEnded;
    }
    REQUIRE(files.cut > before);
    REQUIRE(pump.until(8000, [&] {
        const player::Engine::State state = pump.engine->state();
        told = told || state.soundEnded;
        return files.cut > before && state.position > 1;
    }));
    CHECK_FALSE(told);
}

TEST_CASE("jumps inside what was read, once both files have failed: none is taken for the end of what was read") {
    SeparateSound files;
    std::atomic<bool> cut{false};
    std::atomic<int> refused{0};
    player::EngineOptions options;
    options.readRange = [&](const std::string&, std::int64_t first, std::int64_t last, std::string& out,
                            const core::CancelToken&) {
        if (cut && first >= files.soundCut) {
            ++refused;
            return player::RangeRead::Refused;
        }
        const std::int64_t end = cut ? std::min(last + 1, files.soundCut) : last + 1;
        out = files.bytes.substr(static_cast<std::size_t>(first), static_cast<std::size_t>(end - first));
        return player::RangeRead::Done;
    };
    Pump pump(false, options);
    REQUIRE(pump.engine != nullptr);
    pump.engine->load(files.picture, 10, files.audio);
    REQUIRE(pump.until(8000, [&] { return pump.engine->state().position > 10.5; }));  // the end, whole
    cut = true;
    pump.engine->seekTo(0.5);  // the start, some 3 s of it
    REQUIRE(pump.until(8000, [&] { return refused >= 2 && pump.engine->state().position > 0.8; }));
    int sound = 0;
    int picture = 0;
    bool over = false;
    const auto look = [&] {
        const player::Engine::State state = pump.engine->state();
        sound += state.soundEnded ? 1 : 0;
        const bool now = state.readFailed && state.loadedUntil <= state.position + 1;
        picture += now && over ? 1 : 0;  // (once says nothing: the two may be read on each side of a jump)
        over = now;
        return false;
    };
    for (int jump = 0; jump < 40; ++jump) {
        pump.engine->seekTo(jump % 2 == 0 ? 11 : 0.5);
        const auto next = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
        while (std::chrono::steady_clock::now() < next) {
            pump.engine->drainEvents();
            pump.engine->renderIfDue(pump.frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(jump % 3 * 5));  // (a slow frame)
            look();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    pump.until(1500, look);  // and the last one played on
    CHECK(pump.engine->state().readFailed);
    CHECK(sound == 0);
    CHECK(picture == 0);
}

// ---- a file held at its end

namespace {

// `clip` as the picture's file and as the sound's, read by ranges that are counted, and held back while `closed`.
struct CountedFiles {
    explicit CountedFiles(const std::string& clip) : bytes(fileBytes(clip)) {}
    const std::string bytes;
    const std::string size = "&clen=" + std::to_string(bytes.size());
    const std::string picture = "https://files.invalid/picture?itag=137" + size;
    const std::string audio = "https://files.invalid/sound?itag=140" + size;
    std::atomic<int> requests{0};
    std::atomic<bool> closed{false};

    player::EngineOptions options() {
        player::EngineOptions options;
        options.readRange = [this](const std::string&, std::int64_t first, std::int64_t last, std::string& out,
                                   const core::CancelToken& cancel) {
            ++requests;
            while (closed && !cancel.cancelled()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            out = bytes.substr(static_cast<std::size_t>(first), static_cast<std::size_t>(last - first + 1));
            return player::RangeRead::Done;
        };
        return options;
    }
};

const std::string kLong = std::string(PLAYTUBE_TEST_FIXTURES) + "/media/long.mp4";

// how many ends were told
int ends(const Pump& pump) {
    return static_cast<int>(std::count(pump.events.begin(), pump.events.end(), player::EngineEvent::EndOfFile));
}

}  // namespace

TEST_CASE("a file held at its end plays again from what was read: speed and subtitle kept, nothing read again") {
    CountedFiles files(kClip);
    Pump pump(false, files.options());
    REQUIRE(pump.engine != nullptr);
    pump.hold = true;
    pump.engine->setSpeed(2);
    pump.engine->load(files.picture, 0, files.audio);
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::FirstFrame); }));
    pump.engine->addSubtitle(kSubtitle, true);
    int read = 0;
    for (int round = 1; round <= 3; ++round) {
        CAPTURE(round);
        REQUIRE(pump.until(8000, [&] { return ends(pump) == round; }));
        const player::Engine::State end = pump.engine->state();
        CHECK(end.position == 0);  // as a file closed at its end
        CHECK(end.duration > 3.9);
        read = round == 1 ? files.requests.load() : read;
        if (round == 3) {
            break;
        }
        CHECK(pump.engine->startAgain());
        double least = 4;
        CHECK(pump.until(4000, [&] {
            least = std::min(least, pump.engine->state().position);
            return pump.engine->state().position > 0.5;
        }));
        CHECK(least < 0.5);
        CHECK(pump.engine->state().position < 3);
        CHECK(pump.engine->state().speed == doctest::Approx(2));
        CHECK(pump.engine->state().subtitleTrack == 1);
    }
    CHECK(files.requests == read);
    // the hold let go there: the file closes, its end told already
    pump.hold = false;
    pump.until(500, [] { return false; });
    CHECK_FALSE(pump.engine->startAgain());
    CHECK(ends(pump) == 3);
    CHECK(pump.engine->state().duration == 0);
}

TEST_CASE("the hold let go or taken on the way: the end told once, the file closed, or held with all its sound heard") {
    CountedFiles files(kClip);
    bool held = false;
    SUBCASE("let go") {}
    SUBCASE("taken") { held = true; }
    CAPTURE(held);
    Pump pump(false, files.options());
    REQUIRE(pump.engine != nullptr);
    pump.hold = !held;
    pump.engine->load(files.picture, 0, files.audio);
    REQUIRE(pump.until(8000, [&] { return pump.engine->state().position > 0.3; }));
    pump.hold = held;
    pump.engine->seekTo(2);
    double heard = 0;
    REQUIRE(pump.until(8000, [&] {
        heard = std::max(heard, pump.engine->state().soundPosition);
        return ends(pump) > 0;
    }));
    if (held) {
        CHECK(heard > 3.8);  // (else a jump back drops the last 0.4 s, still in mpv's hands)
    }
    pump.until(300, [] { return false; });
    CHECK(ends(pump) == 1);
    CHECK((pump.engine->state().duration > 0) == held);
    CHECK(pump.engine->startAgain() == held);
}

TEST_CASE("held at its end, a pause or a jump back that comes with it: the end waits, or is not told") {
    bool jump = false;
    SUBCASE("a pause") {}
    SUBCASE("a jump back") { jump = true; }
    CAPTURE(jump);
    Pump pump;
    REQUIRE(pump.engine != nullptr);
    pump.hold = true;
    pump.engine->load(kSquare, 0);  // 2 s, without a sound
    REQUIRE(pump.until(8000, [&] {
        return pump.saw(player::EngineEvent::FirstFrame) && pump.saw(player::EngineEvent::Seeked) &&
               pump.engine->state().loadedUntil > 1.5;
    }));
    pump.until(100, [] { return false; });  // (held once loaded)
    for (int i = 0; i < 250; ++i) {  // to its end, nothing asked meanwhile
        pump.engine->renderIfDue(pump.frame);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE(pump.engine->state().position > 1.8);
    if (jump) {
        CHECK(pump.engine->drainEvents().empty());  // seen there once: a jump may be on its way
        pump.engine->seekTo(0.4);
        CHECK(pump.engine->drainEvents().empty());
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        REQUIRE(pump.until(4000, [&] { return pump.engine->state().position > 0.6; }));
        CHECK(pump.engine->state().position < 1.5);
        CHECK(ends(pump) == 0);
    } else {
        pump.engine->setPaused(true);
        pump.until(300, [] { return false; });
        CHECK(ends(pump) == 0);
        CHECK(pump.engine->state().position > 1.8);
        pump.engine->setPaused(false);
        CHECK(pump.until(2000, [&] { return ends(pump) == 1; }));
    }
}

TEST_CASE("held at its end, a file whose picture or sound was refused on the way is not played again as it is") {
    std::string refused = "picture";
    SUBCASE("the picture") {}
    SUBCASE("the sound") { refused = "sound"; }
    CAPTURE(refused);
    CountedFiles files(kLong);
    player::EngineOptions options = files.options();
    options.readRange = [&files, refused](const std::string& url, std::int64_t first, std::int64_t last,
                                          std::string& out, const core::CancelToken&) {
        const std::int64_t cut = static_cast<std::int64_t>(files.bytes.size()) * 9 / 10;  // some 14 s
        if (url.find(refused) != std::string::npos && last >= cut) {
            if (first >= cut) {
                return player::RangeRead::Refused;
            }
            last = cut - 1;
        }
        out = files.bytes.substr(static_cast<std::size_t>(first), static_cast<std::size_t>(last - first + 1));
        return player::RangeRead::Done;
    };
    Pump pump(false, options);
    REQUIRE(pump.engine != nullptr);
    pump.hold = true;
    pump.engine->load(files.picture, 0, files.audio);
    REQUIRE(pump.until(8000, [&] { return pump.engine->state().position > 0.3; }));
    pump.engine->seekTo(12);
    REQUIRE(pump.until(8000, [&] { return ends(pump) == 1; }));
    const player::Engine::State state = pump.engine->state();
    CHECK(state.readFailed == (refused == "picture"));
    CHECK(state.soundEnded == (refused == "sound"));
    CHECK_FALSE(pump.engine->startAgain());
}

TEST_CASE("not loaded whole, a file is not held: it closes at its end, or where a jump finds nothing") {
    CountedFiles files(kLong);  // 16 s
    std::atomic<bool> refused{false};
    player::EngineOptions options = files.options();
    const player::RangeReader read = options.readRange;
    options.readRange = [read, &refused](const std::string& url, std::int64_t first, std::int64_t last,
                                         std::string& out, const core::CancelToken& cancel) {
        return refused ? player::RangeRead::Refused : read(url, first, last, out, cancel);
    };
    Pump pump(false, options);
    REQUIRE(pump.engine != nullptr);
    pump.hold = true;
    char name[] = "/tmp/playtube-engine-short-XXXXXX";
    REQUIRE(mkdtemp(name) != nullptr);
    const std::string shortFile = std::string(name) + "/short.mp4";
    double target = 0;
    SUBCASE("opened on its way, played to its end") { pump.engine->load(files.picture, 13, files.audio); }
    SUBCASE("opened on its way, a jump before that place, refused") {
        target = 2;
        pump.engine->load(files.picture, 13, files.audio);
    }
    SUBCASE("a file read without ranges that stops coming, a jump past that place") {
        target = 14;
        std::ofstream(shortFile, std::ios::binary) << files.bytes.substr(0, files.bytes.size() / 3);
        pump.engine->load(shortFile, 0);
    }
    double furthest = 0;
    CAPTURE(target);
    REQUIRE(pump.until(8000, [&] { return pump.engine->state().position > 0.3 && !pump.engine->state().seeking; }));
    pump.until(200, [] { return false; });
    const double from = pump.engine->state().position;
    if (target > 0) {
        refused = true;
        pump.engine->seekTo(target);
        std::this_thread::sleep_for(std::chrono::milliseconds(400));  // a slow frame: mpv alone meanwhile
        furthest = pump.engine->state().position;
    }
    CHECK(pump.until(6000, [&] {
        furthest = std::max(furthest, pump.engine->state().position);
        return ends(pump) == 1;
    }));
    if (target > 0) {
        CHECK(furthest <= std::max(from, target) + 0.5);  // (held, mpv would send it to its end)
    }
    CHECK(pump.engine->state().duration == 0);  // closed
    CHECK_FALSE(pump.engine->startAgain());
    unlink(shortFile.c_str());
    CHECK(rmdir(name) == 0);
}

TEST_CASE("held at its end, the hold let go right after the jump back: played again, then closed at its end") {
    CountedFiles files(kClip);
    Pump pump(false, files.options());
    REQUIRE(pump.engine != nullptr);
    pump.engine->setSpeed(2);
    pump.hold = true;
    pump.engine->load(files.picture, 0, files.audio);
    REQUIRE(pump.until(8000, [&] { return ends(pump) == 1; }));
    REQUIRE(pump.engine->startAgain());
    pump.hold = false;
    pump.engine->holdEnd(false);
    CHECK(pump.until(4000, [&] { return pump.engine->state().position > 0.5; }));
    CHECK(ends(pump) == 1);
    CHECK(pump.until(4000, [&] { return ends(pump) == 2; }));
    pump.until(300, [] { return false; });
    CHECK(pump.engine->state().duration == 0);  // closed
}

// ---- what is told of the loaded part

TEST_CASE("a jump to a place not loaded yet: what is loaded is told from there, never as nothing") {
    CountedFiles files(kLong);
    Pump pump(false, files.options());
    REQUIRE(pump.engine != nullptr);
    pump.engine->setPaused(true);
    pump.engine->load(files.picture, 11, files.audio);
    REQUIRE(pump.until(8000, [&] { return pump.saw(player::EngineEvent::Seeked) && pump.frame.serial > 0; }));
    pump.until(200, [] { return false; });
    CHECK(pump.engine->state().loadedUntil > 15);
    files.closed = true;
    pump.events.clear();
    pump.engine->seekTo(4);
    REQUIRE(pump.until(2000, [&] { return pump.engine->state().seeking; }));
    int looks = 0;
    int wrong = 0;
    const auto look = [&] {
        const player::Engine::State state = pump.engine->state();
        ++looks;
        wrong += state.loadedUntil < 3 || state.loadedUntil < state.position - 1.1 ? 1 : 0;  // (a second a key picture)
        return false;
    };
    pump.until(500, look);
    CHECK_FALSE(pump.saw(player::EngineEvent::Seeked));  // nothing came
    files.closed = false;
    CHECK(pump.until(4000, [&] { return look() || pump.saw(player::EngineEvent::Seeked); }));
    CHECK(looks > 10);
    CHECK(wrong == 0);
}

TEST_CASE("a jump back before the place the file was opened at: not loaded to its end until what lies between is" *
          doctest::skip(PLAYTUBE_SKIP_DISK_CACHE_TEST != 0)) {
    char name[] = "/tmp/playtube-engine-cache-XXXXXX";
    REQUIRE(mkdtemp(name) != nullptr);
    CountedFiles files(kLong);
    player::EngineOptions options = files.options();
    options.cacheDir = name;
    options.cacheSeconds = 3600;
    {
        Pump pump(false, options);
        REQUIRE(pump.engine != nullptr);
        pump.engine->setPaused(true);
        pump.engine->load(files.picture, 11, files.audio);
        REQUIRE(pump.until(8000, [&] { return pump.engine->state().loadedToEnd && !pump.engine->state().seeking; }));
        files.closed = true;
        pump.engine->seekTo(2);
        REQUIRE(pump.until(2000, [&] { return pump.engine->state().seeking; }));
        int told = 0;
        pump.until(500, [&] {
            told += pump.engine->state().loadedToEnd ? 1 : 0;
            return false;
        });
        CHECK(told == 0);
        files.closed = false;
        CHECK(pump.until(4000, [&] { return pump.engine->state().loadedToEnd; }));
        CHECK(pump.engine->state().loadedUntil > 15);
        pump.engine->seekTo(14);  // and it stays so for any jump inside
        bool stays = true;
        pump.until(700, [&] {
            stays = stays && pump.engine->state().loadedToEnd;
            return false;
        });
        CHECK(stays);
    }
    CHECK(rmdir(name) == 0);
}
