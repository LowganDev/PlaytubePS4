#pragma once

#include <cstdint>

struct NVGcontext;

namespace playtube::render {

struct Surface;

// NanoVG drawing on the CPU into `surface` (kept by reference), with the look of the GLES2 backend
// (NVG_ANTIALIAS | NVG_STENCIL_STROKES). Calls are recorded and rasterized at nvgEndFrame, in horizontal bands
// shared by `threads` threads (0: 4 on the PS4, up to 4 elsewhere); the result does not depend on the count.
// nullptr on failure.
NVGcontext* createSoftwareCanvas(Surface& surface, int threads = 0);
void destroySoftwareCanvas(NVGcontext* canvas);

// Optional per-frame clear color: when set before nvgBeginFrame, dirty bands are cleared in parallel by the
// worker threads and unchanged bands are skipped completely (no clear, no rasterization).
void setSoftwareClearColor(NVGcontext* canvas, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a);

// The vertical span [y0, y1) of rows modified during the last nvgEndFrame (empty when nothing changed).
struct DirtyRows {
    int y0 = 0;
    int y1 = 0;
    bool empty() const { return y0 >= y1; }
};
DirtyRows lastDirtyRows(NVGcontext* canvas);

// Diagnostics: the last flush's wall time and each thread's busy time (thread 0 is the caller's).
constexpr int kCallKinds = 5;  // convex image fills, convex solid fills, other fills, strokes, triangles (text)
struct FlushTimes {
    double wallMs = 0;
    int threads = 0;
    double busyMs[8] = {};
    int share[kCallKinds] = {};  // percent of the threads' drawing time per kind
};
FlushTimes lastFlushTimes();

}  // namespace playtube::render
