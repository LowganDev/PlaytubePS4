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
    const auto frameAt = [](player::EngineOptions options, bool withSubtitle) {
        options.audioOutput = "null";
        auto engine = player::Engine::create(options, [] {});
        REQUIRE(engine != nullptr);
        engine->load(kClip, 1.0);
        player::VideoFrame frame;
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        bool added = false;
        while (std::chrono::steady_clock::now() < end) {
            for (player::EngineEvent e : engine->drainEvents()) {
                if (e == player::EngineEvent::FileLoaded && withSubtitle && !added) {
                    engine->addSubtitle(kSubtitle, true);
                    added = true;
                }
            }
            engine->setPaused(true);
            engine->renderIfDue(frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return frame;
    };
    const player::VideoFrame plain = frameAt(base, false);
    const player::VideoFrame shown = frameAt(base, true);
    REQUIRE(plain.pixels.size() == shown.pixels.size());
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
            return false;
        }
        out = bytes.substr(static_cast<std::size_t>(first), static_cast<std::size_t>(last - first + 1));
        return true;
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
    Pump refused(false, options);
    refused.engine->load(address, 0);
    CHECK(refused.until(5000, [&] { return refused.saw(player::EngineEvent::Error); }));
}

TEST_CASE("a range that fails once is asked again, half as long, and the file plays") {
    const std::string bytes = fileBytes(kClip);
    const std::string address = "https://files.invalid/clip?itag=18&clen=" + std::to_string(bytes.size()) + "&dur=4";
    std::mutex mutex;
    std::vector<std::pair<std::int64_t, std::int64_t>> asked;
    player::EngineOptions options;
    options.readRange = [&](const std::string&, std::int64_t first, std::int64_t last, std::string& out,
                            const core::CancelToken&) {
        const std::lock_guard<std::mutex> lock(mutex);
        asked.emplace_back(first, last);
        if (asked.size() == 1) {
            return false;  // the first request of all is lost
        }
        out = bytes.substr(static_cast<std::size_t>(first), static_cast<std::size_t>(last - first + 1));
        return true;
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
