#pragma once

#include <cstdint>
#include <string>

#include "platform/events.hpp"
#include "platform/video_layer.hpp"

namespace playtube::platform {

struct Config {
    int width = 1920;
    int height = 1080;
    bool hidden = false;
    std::string dataDirOverride;  // empty: the platform default
};

struct Size {
    int width = 0;
    int height = 0;
};

// Starts SDL, creates the data dir and opens playtube.log in it, then the window and an OpenGL ES 2 context. Logs the reason and returns false on
// failure.
bool init(const Config& config);
void shutdown();

// Next event (real input, then key repeat); false when there is none left for this frame.
bool pollEvent(Event& out, std::uint32_t nowMs);
void swap();
// Shows a frame drawn on the CPU (RGBA, top-down rows) over the whole window, then swaps. `changed` false shows
// the last frame again without uploading it. When `dirtyY1 >= 0`, only rows [dirtyY0, dirtyY1) are uploaded.
// With a video layer: the video letterboxed first, then the UI frame over it (premultiplied alpha).
void presentFrame(const std::uint8_t* rgba, int width, int height, bool changed, const VideoLayer* video = nullptr,
                  int dirtyY0 = 0, int dirtyY1 = -1);
Size drawableSize();
std::uint32_t ticksMs();
std::string systemLanguage();
// Minutes between the console's local time and UTC at `utcSeconds` (Paris in summer: 120).
int utcOffsetMinutes(std::int64_t utcSeconds);
std::string resourceDir();
// For a crash report: the console's firmware ("13.52", "" when unknown) and whether it runs as a PS4 Pro.
std::string consoleFirmware();
bool consoleProMode();

}  // namespace playtube::platform
