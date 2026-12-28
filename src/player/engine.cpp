#include "player/engine.hpp"

#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/stream_cb.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <thread>
#include <strings.h>

#include "core/log.hpp"
#include "player/repeats.hpp"

namespace playtube::player {

struct Engine::Impl {
    mpv_handle* mpv = nullptr;
    mpv_render_context* render = nullptr;
    std::function<void()> wake;
    std::vector<EngineEvent> pending;
    bool loaded = false;      // a file is loaded and no picture was shown yet
    bool diskCache = false;   // what is read ahead is kept on the disk (EngineOptions::cacheDir)
    bool shownFirst = false;  // FirstFrame sent for the current file
    bool seeking = false;     // State::seeking, from mpv's events: a property read waits for its core, every frame
    bool fileOver = false;    // played to its end: no position any more
    bool holdsEnd = false;    // mpv keeps the file open at its end (holdEnd)
    bool atEnd = false;       // it was held there at the last look (drainEvents)
    static constexpr double kSilence = 0.5;
    // a subtitle asked for while paused at a place mpv does not play from yet: read then, it would show only once
    // play goes on (its address, "" none)
    std::string subtitleDue;
    // one came at such a place all the same (asked for before the pause or the jump): read again there if paused
    static constexpr std::uint64_t kSubtitleAdded = 1;  // the reply to its command
    bool subtitleUnread = false;
    // one still on its way would be selected when it comes, over what was chosen since
    void dropSubtitles() {
        subtitleDue.clear();
        mpv_abort_async_command(mpv, kSubtitleAdded);
    }
    double silentFrom = -1;  // the position the failed sound is missing from (-1: it is heard, or a jump was made)
    std::string error;
    double renderMs = 0;
    std::vector<std::uint8_t> aligned;  // the picture drawn on 64-byte rows, when the frame's are not
    Repeats repeats;                    // mpv's messages already in the log
    // the files read by ranges: "ptrange://0" is ranged[0]… (set at each load, read when mpv opens them)
    struct Ranged {
        std::string url;
        std::int64_t size = 0;
        bool audio = false;  // the separate sound
    };
    std::shared_ptr<const RangeReader> readRange;
    double rangeRetrySeconds = 20;
    std::shared_ptr<std::atomic<bool>> readFailed = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> soundFailed = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<unsigned>> jumps = std::make_shared<std::atomic<unsigned>>(0);  // seeks asked for
    std::mutex rangedMutex;
    std::vector<Ranged> ranged;
    // every RangeStream opened, kept until mpv is gone: mpv may still call cancel_fn after close_fn
    std::vector<std::shared_ptr<void>> streams;

    ~Impl() {
        if (render != nullptr) {
            mpv_render_context_free(render);  // before the core goes away
        }
        if (mpv != nullptr) {
            mpv_terminate_destroy(mpv);
        }
    }

    double number(const char* name, double missing = 0) const {
        double value = 0;
        return mpv_get_property(mpv, name, MPV_FORMAT_DOUBLE, &value) >= 0 ? value : missing;
    }
    std::int64_t integer(const char* name) const {
        std::int64_t value = 0;
        return mpv_get_property(mpv, name, MPV_FORMAT_INT64, &value) >= 0 ? value : 0;
    }
    // what the demuxer holds of the file ("demuxer-cache-state"): parts, apart where a jump left something unread
    struct Loaded {
        int parts = 0;
        bool start = false;  // the first one begins the file
        bool end = false;    // the last one ends it
        double until = -1;   // where the one being played ends (-1: nothing of it yet)
        double last = 0;     // where the last one ends
        bool whole() const { return parts == 1 && start && end; }
        // the one being played ends the file (its end is given by decoding times, some pictures early)
        bool toEnd() const { return end && until > last - 1; }
    };
    static double partEnd(const mpv_node& part) {
        for (int i = 0; part.format == MPV_FORMAT_NODE_MAP && i < part.u.list->num; ++i) {
            if (std::strcmp(part.u.list->keys[i], "end") == 0 && part.u.list->values[i].format == MPV_FORMAT_DOUBLE) {
                return part.u.list->values[i].u.double_;
            }
        }
        return 0;
    }
    Loaded loadedParts() const {
        Loaded out;
        mpv_node state;
        if (mpv_get_property(mpv, "demuxer-cache-state", MPV_FORMAT_NODE, &state) < 0) {
            return out;
        }
        if (state.format == MPV_FORMAT_NODE_MAP) {
            for (int i = 0; i < state.u.list->num; ++i) {
                const char* key = state.u.list->keys[i];
                const mpv_node& value = state.u.list->values[i];
                if (value.format == MPV_FORMAT_FLAG && std::strcmp(key, "bof-cached") == 0) {
                    out.start = value.u.flag != 0;
                } else if (value.format == MPV_FORMAT_FLAG && std::strcmp(key, "eof-cached") == 0) {
                    out.end = value.u.flag != 0;
                } else if (value.format == MPV_FORMAT_DOUBLE && std::strcmp(key, "cache-end") == 0) {
                    out.until = value.u.double_;
                } else if (value.format == MPV_FORMAT_NODE_ARRAY && std::strcmp(key, "seekable-ranges") == 0) {
                    out.parts = value.u.list->num;
                    for (int part = 0; part < out.parts; ++part) {
                        out.last = std::max(out.last, partEnd(value.u.list->values[part]));
                    }
                }
            }
        }
        mpv_free_node_contents(&state);
        return out;
    }
    bool flag(const char* name) const {
        int value = 0;
        return mpv_get_property(mpv, name, MPV_FORMAT_FLAG, &value) >= 0 && value != 0;
    }
    // the sound that failed is played out: mpv's sound (`sound`, -1: none) stands still, or is gone, while the picture
    // goes on for kSilence. Missing once says nothing: a jump may begin or end between two reads, and after it the
    // sound starts with a later picture than the first
    bool soundEnded(double position, double sound) {
        if (fileOver) {
            return *soundFailed;  // (its picture may have ended long before)
        }
        if (!*soundFailed || seeking || (sound > -1 && sound >= position - 1)) {
            silentFrom = -1;
            return false;
        }
        if (silentFrom < 0 || position < silentFrom) {
            silentFrom = position;
        }
        return position > silentFrom + kSilence;
    }
    std::string text(const char* name) const {
        char* value = mpv_get_property_string(mpv, name);
        std::string out = value != nullptr ? value : "";
        mpv_free(value);
        return out;
    }
    void command(std::initializer_list<const char*> words, std::uint64_t reply = 0) {
        std::vector<const char*> args(words);
        args.push_back(nullptr);
        const int rc = mpv_command_async(mpv, reply, args.data());
        if (rc < 0) {
            PF_LOG_WARN("mpv: %s failed: %s", args[0], mpv_error_string(rc));
        }
    }
};

namespace {

void setOption(mpv_handle* mpv, const char* name, const std::string& value) {
    const int rc = mpv_set_option_string(mpv, name, value.c_str());
    if (rc == MPV_ERROR_OPTION_NOT_FOUND && optionMayBeMissing(name)) {
        PF_LOG_DEBUG("mpv: option %s not in this build", name);
    } else if (rc < 0) {
        PF_LOG_WARN("mpv: option %s refused: %s", name, mpv_error_string(rc));
    }
}

}  // namespace

namespace {

constexpr char kRangeScheme[] = "ptrange";
constexpr std::int64_t kFirstRange = 128 * 1024;  // the file's index and its first pictures: soon there
constexpr std::int64_t kMinRange = 64 * 1024;
constexpr std::int64_t kMaxRange = 8 * 1024 * 1024;
// a range the network loses is asked again after these waits (ms), as FFmpeg's own reconnection: a short cut of the
// connection must not end the video
constexpr int kRangeRetryMs[] = {0, 500, 1000, 2000, 4000};
constexpr std::int64_t kSeekRange = 512 * 1024;       // after a jump: the pictures there soon
constexpr std::int64_t kMaxAudioRange = 1024 * 1024;  // a minute of sound: the rest of the line is the picture's
constexpr int kFailedRestMs = 5000;  // a file that could not be read is left alone (mpv reads on after an error)
// a range is what the connection brings in about that long (each request costs some 0.4 s to a far server: shorter
// ranges waste the line)
constexpr double kRangeSeconds = 2;

// One file read a range at a time (a read waits for its whole range). The range's size follows the connection:
// what the last one's speed brings in two seconds, so that a weak connection starts soon and a fast one is not
// slowed down by small requests. A range that fails is asked again, half as long.
struct RangeStream {
    std::shared_ptr<const RangeReader> read;
    std::string url;
    std::int64_t size = 0;
    std::int64_t position = 0;
    std::int64_t bufferStart = 0;
    std::string buffer;
    std::int64_t range = kFirstRange;
    std::int64_t maxRange = kMaxRange;
    double retrySeconds = 20;
    // the separate sound: asked until it comes or is refused, while mpv has sound in hand (`came`). mpv reads no
    // further after an error, and the video would go on without its sound; with none in hand, mpv holds the picture
    // until the read ends, so the usual limits apply
    bool persistent = false;
    bool came = false;  // a range came since the file was opened, or since the last jump
    std::shared_ptr<std::atomic<bool>> failed;  // Impl::readFailed, or soundFailed for the separate sound
    std::shared_ptr<const std::atomic<unsigned>> jumps;  // Impl::jumps
    unsigned jumpsAtAsk = 0;
    std::chrono::steady_clock::time_point restUntil{};
    bool refused = false;  // the address answers no more: mpv's further reads ask nothing
    core::CancelToken cancel;

    bool fill() {
        if (refused || std::chrono::steady_clock::now() < restUntil) {
            return false;
        }
        const bool done = ask();
        if (!done) {
            restUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(kFailedRestMs);
        }
        if (!cancel.cancelled()) {
            *failed = !done;
        }
        return done;
    }

    // a jump was made while the sound was asked without limit: mpv makes it only once this read has ended
    bool jumpedOver() const { return persistent && came && *jumps != jumpsAtAsk; }

    bool ask() {
        jumpsAtAsk = *jumps;
        const auto giveUp = std::chrono::steady_clock::now() +
                            std::chrono::milliseconds(static_cast<std::int64_t>(retrySeconds * 1000));
        for (std::size_t attempt = 0;; ++attempt) {
            const std::int64_t last = std::min(size, position + range) - 1;
            const auto started = std::chrono::steady_clock::now();
            buffer = std::string();  // its memory given back before the next one comes
            const RangeRead result = (*read)(url, position, last, buffer, cancel);
            if (result == RangeRead::Done && !buffer.empty()) {
                bufferStart = position;
                came = true;
                const double took =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
                const double speed = static_cast<double>(buffer.size()) / std::max(took, 0.05);
                // at most twice the last one: a first range that came at once says little of the speed
                range = std::max(kMinRange, std::min({maxRange, range * 2,
                                                      static_cast<std::int64_t>(speed * kRangeSeconds)}));
                return true;
            }
            buffer.clear();
            refused = result == RangeRead::Refused;
            const bool enough = !(persistent && came) && (attempt >= std::size(kRangeRetryMs) ||
                                                          std::chrono::steady_clock::now() >= giveUp);
            if (refused || enough || !pause(kRangeRetryMs[std::min(attempt, std::size(kRangeRetryMs) - 1)])) {
                return false;
            }
            range = std::max(kMinRange, range / 2);
        }
    }

    // false when cancelled or jumped over meanwhile
    bool pause(int ms) const {
        for (; ms > 0 && !cancel.cancelled() && !jumpedOver(); ms -= 50) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        return !cancel.cancelled() && !jumpedOver();
    }

    static std::int64_t readFn(void* cookie, char* out, std::uint64_t wanted) {
        auto* self = static_cast<RangeStream*>(cookie);
        const std::int64_t inBuffer = self->position - self->bufferStart;
        if (inBuffer < 0 || inBuffer >= static_cast<std::int64_t>(self->buffer.size())) {
            if (self->position >= self->size) {
                return 0;
            }
            if (!self->fill()) {
                return -1;
            }
        }
        const std::size_t offset = static_cast<std::size_t>(self->position - self->bufferStart);
        const std::size_t count = std::min<std::size_t>(wanted, self->buffer.size() - offset);
        std::memcpy(out, self->buffer.data() + offset, count);
        self->position += static_cast<std::int64_t>(count);
        return static_cast<std::int64_t>(count);
    }
    static std::int64_t seekFn(void* cookie, std::int64_t offset) {
        auto* self = static_cast<RangeStream*>(cookie);
        if (offset < 0 || offset > self->size) {
            return MPV_ERROR_GENERIC;
        }
        self->position = offset;  // what is in the buffer is kept: a short seek stays inside it
        if (offset < self->bufferStart ||
            offset > self->bufferStart + static_cast<std::int64_t>(self->buffer.size())) {
            self->range = std::min(self->range, kSeekRange);
            if (self->persistent && self->came) {
                self->restUntil = {};  // the jump ended the read: its new place is asked at once
            }
            self->came = false;
        }
        return offset;
    }
    static std::int64_t sizeFn(void* cookie) { return static_cast<RangeStream*>(cookie)->size; }
    // its memory given back; the stream itself stays (Impl::streams)
    static void closeFn(void* cookie) { static_cast<RangeStream*>(cookie)->buffer = std::string(); }
    static void cancelFn(void* cookie) { static_cast<RangeStream*>(cookie)->cancel.cancel(); }
};

// the size in a YouTube file's address ("&clen="), 0 when it does not tell
std::int64_t sizeInAddress(const std::string& url) {
    for (const char* key : {"&clen=", "?clen="}) {
        const std::size_t at = url.find(key);
        if (at != std::string::npos) {
            return std::atoll(url.c_str() + at + 6);
        }
    }
    return 0;
}

}  // namespace

bool optionMayBeMissing(const char* name) { return std::strcmp(name, "ytdl") == 0; }

std::vector<std::pair<const char*, const char*>> hardeningOptions() {
    return {{"config", "no"},
            {"load-scripts", "no"},
            {"ytdl", "no"},
            {"input-default-bindings", "no"},
            {"embeddedfonts", "no"},
            {"access-references", "no"},
            {"load-unsafe-playlists", "no"}};
}

std::unique_ptr<Engine> Engine::create(const EngineOptions& options, std::function<void()> wake) {
    auto impl = std::make_unique<Impl>();
    impl->wake = std::move(wake);
    impl->mpv = mpv_create();
    if (impl->mpv == nullptr) {
        PF_LOG_ERROR("mpv: cannot create the player");
        return nullptr;
    }
    mpv_handle* mpv = impl->mpv;
    for (const auto& option : hardeningOptions()) {
        setOption(mpv, option.first, option.second);
    }
    setOption(mpv, "terminal", "no");
    setOption(mpv, "idle", "yes");
    setOption(mpv, "vo", "libmpv");
    if (options.audioOnly) {
        setOption(mpv, "vid", "no");
        setOption(mpv, "audio-display", "no");
    }
    if (options.loop) {
        // mpv starts the file again itself: a seek sent after the end would fail (the file is closed by then)
        setOption(mpv, "loop-file", "inf");
    }
    setOption(mpv, "keep-open-pause", "no");  // (holdEnd)
    setOption(mpv, "hwdec", "no");
    setOption(mpv, "osd-level", "0");
    setOption(mpv, "cache", "yes");
    setOption(mpv, "demuxer-max-bytes", "64MiB");
    setOption(mpv, "demuxer-readahead-secs", "20");
    if (!options.cacheDir.empty()) {
        // what is read goes to a file and only its index stays in memory (some 300 bytes a packet: the 64 MiB
        // above index hours of video)
        impl->diskCache = true;
        setOption(mpv, "cache-on-disk", "yes");
        if (mpv_set_option_string(mpv, "cache-dir", options.cacheDir.c_str()) < 0) {
            setOption(mpv, "demuxer-cache-dir", options.cacheDir);  // its name since mpv 0.38
        }
        if (options.cacheSeconds > 0) {
            setOption(mpv, "cache-secs", std::to_string(static_cast<long long>(options.cacheSeconds)));
        }
    }
    if (options.readRange && options.cacheDir.empty()) {
        // ranges come at full speed: without a bound the sound alone would fill its 64 MiB, an hour ahead, on the
        // picture's share of the line
        setOption(mpv, "cache-secs", "300");
    }
    // the picture is converted at its own size: swscale's fast paths (SIMD) instead of its accurate C path,
    // which cost 110 ms per 1080p picture on the PS4 (3 ms with these)
    setOption(mpv, "sws-fast", "yes");
    setOption(mpv, "sws-scaler", "fast-bilinear");
    if (options.decoderThreads > 0) {
        setOption(mpv, "vd-lavc-threads", std::to_string(options.decoderThreads));
    }
    if (!options.audioOutput.empty()) {
        setOption(mpv, "ao", options.audioOutput);
    }
    if (!options.fontsDir.empty()) {
        setOption(mpv, "sub-fonts-dir", options.fontsDir);
        setOption(mpv, "sub-font", "Noto Sans");
        setOption(mpv, "sub-font-provider", "none");
    }
    if (!options.userAgent.empty()) {
        setOption(mpv, "user-agent", options.userAgent);
    }
    if (options.subtitleScale > 0 && options.subtitleScale != 1.0) {
        char scale[16];
        std::snprintf(scale, sizeof(scale), "%.2f", options.subtitleScale);
        setOption(mpv, "sub-scale", scale);
    }
    if (options.subtitleBackground) {
        // libass' opaque box (BorderStyle 3) in a translucent black, for text subtitles and the ASS ones alike
        // (mpv 0.36 has no sub-border-style)
        setOption(mpv, "sub-ass-force-style", "BorderStyle=3,BackColour=&H60000000,OutlineColour=&H60000000,Outline=6,Shadow=0");
        setOption(mpv, "sub-back-color", "0.0/0.0/0.0/0.62");
        setOption(mpv, "sub-border-color", "0.0/0.0/0.0/0.62");
    }
    if (options.reconnect) {
        setOption(mpv, "stream-lavf-o", "reconnect=1,reconnect_streamed=1,reconnect_delay_max=5");
    }
    setOption(mpv, "tls-verify", options.verifyTls ? "yes" : "no");
    if (!options.caFile.empty()) {
        setOption(mpv, "tls-ca-file", options.caFile);
    }
    if (!options.authorization.empty()) {
        // a node list: the header value contains commas, which the string form would split
        std::string header = "Authorization: " + options.authorization;
        mpv_node item;
        item.format = MPV_FORMAT_STRING;
        item.u.string = header.data();
        mpv_node_list list;
        list.num = 1;
        list.values = &item;
        list.keys = nullptr;
        mpv_node node;
        node.format = MPV_FORMAT_NODE_ARRAY;
        node.u.list = &list;
        if (mpv_set_option(mpv, "http-header-fields", MPV_FORMAT_NODE, &node) < 0) {
            PF_LOG_WARN("mpv: the authorization header was refused");
        }
    }
    mpv_request_log_messages(mpv, "warn");
    const int rc = mpv_initialize(mpv);
    if (rc < 0) {
        PF_LOG_ERROR("mpv: initialisation failed: %s", mpv_error_string(rc));
        return nullptr;
    }
    if (options.readRange) {
        impl->readRange = std::make_shared<const RangeReader>(options.readRange);
        impl->rangeRetrySeconds = options.rangeRetrySeconds;
        const auto open = [](void* data, char* uri, mpv_stream_cb_info* info) -> int {
            auto* self = static_cast<Impl*>(data);
            const char* number = std::strstr(uri, "://");
            const std::size_t index = number != nullptr ? static_cast<std::size_t>(std::atoi(number + 3)) : 0;
            auto stream = std::make_shared<RangeStream>();
            bool audio = false;
            {
                const std::lock_guard<std::mutex> lock(self->rangedMutex);
                if (number == nullptr || index >= self->ranged.size()) {
                    return MPV_ERROR_LOADING_FAILED;
                }
                stream->url = self->ranged[index].url;
                stream->size = self->ranged[index].size;
                audio = self->ranged[index].audio;
            }
            stream->read = self->readRange;
            stream->retrySeconds = self->rangeRetrySeconds;
            stream->jumps = self->jumps;
            stream->failed = audio ? self->soundFailed : self->readFailed;
            if (audio) {
                stream->maxRange = kMaxAudioRange;
                stream->persistent = true;
            }
            info->cookie = stream.get();
            {
                const std::lock_guard<std::mutex> lock(self->rangedMutex);
                self->streams.push_back(std::move(stream));
            }
            info->read_fn = RangeStream::readFn;
            info->seek_fn = RangeStream::seekFn;
            info->size_fn = RangeStream::sizeFn;
            info->close_fn = RangeStream::closeFn;
            info->cancel_fn = RangeStream::cancelFn;
            return 0;
        };
        if (mpv_stream_cb_add_ro(mpv, kRangeScheme, impl.get(), open) < 0) {
            PF_LOG_WARN("mpv: the range reader was refused");
            impl->readRange.reset();
        }
    }
    mpv_render_param params[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)},
                                 {MPV_RENDER_PARAM_INVALID, nullptr}};
    if (mpv_render_context_create(&impl->render, mpv, params) < 0) {
        PF_LOG_ERROR("mpv: cannot create the software renderer");
        return nullptr;
    }
    Impl* raw = impl.get();
    mpv_set_wakeup_callback(
        mpv, [](void* data) { static_cast<Impl*>(data)->wake(); }, raw);
    mpv_render_context_set_update_callback(
        impl->render, [](void* data) { static_cast<Impl*>(data)->wake(); }, raw);
    return std::unique_ptr<Engine>(new Engine(std::move(impl)));
}

Engine::Engine(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Engine::~Engine() = default;

void Engine::loadPlaylist(const std::string& url, double startSeconds) { open(url, startSeconds, {}, true); }

void Engine::load(const std::string& url, double startSeconds, const std::string& audioUrl) {
    open(url, startSeconds, audioUrl, false);
}

void Engine::open(const std::string& givenUrl, double startSeconds, const std::string& givenAudio, bool playlist) {
    // by ranges when the reader is there and the address tells the file's size; else the address as it is
    std::string url = givenUrl;
    std::string audioUrl = givenAudio;
    *impl_->readFailed = false;
    *impl_->soundFailed = false;
    impl_->fileOver = false;
    impl_->atEnd = false;
    if (impl_->readRange && !playlist) {
        const std::lock_guard<std::mutex> lock(impl_->rangedMutex);
        impl_->ranged.clear();
        for (std::string* address : {&url, &audioUrl}) {
            const std::int64_t size = sizeInAddress(*address);
            if (!address->empty() && size > 0) {
                impl_->ranged.push_back({*address, size, address == &audioUrl});
                *address = std::string(kRangeScheme) + "://" + std::to_string(impl_->ranged.size() - 1);
            }
        }
    }
    // a file opens no other file, except a playlist its segments (hardening, see hardeningOptions)
    mpv_set_property_string(impl_->mpv, "access-references", playlist ? "yes" : "no");
    // "start" and the audio before loadfile: the loadfile argument list changed between mpv versions
    mpv_set_property_string(impl_->mpv, "start", startSeconds > 0 ? std::to_string(startSeconds).c_str() : "none");
    // a list option: the node form, so that commas or colons in the address are not taken as separators
    mpv_node item;
    item.format = MPV_FORMAT_STRING;
    item.u.string = const_cast<char*>(audioUrl.c_str());
    mpv_node_list list;
    list.num = audioUrl.empty() ? 0 : 1;
    list.values = &item;
    list.keys = nullptr;
    mpv_node node;
    node.format = MPV_FORMAT_NODE_ARRAY;
    node.u.list = &list;
    if (mpv_set_property(impl_->mpv, "audio-files", MPV_FORMAT_NODE, &node) < 0) {
        PF_LOG_WARN("mpv: the separate audio was refused");
    }
    impl_->loaded = false;
    impl_->shownFirst = false;
    impl_->error.clear();
    impl_->command({"loadfile", url.c_str(), "replace"});
}

void Engine::holdEnd(bool hold) {
    if (hold) {
        // mpv sends a file it holds to its end when a jump finds no picture: a cut would pass for the end. With the
        // whole video there, every jump finds one. (mpv takes the place where a file stops coming for its end: that one
        // is far from the length told, or the file has failed. It does not tell what it holds of the separate sound.)
        const Impl::Loaded loaded = impl_->loadedParts();
        hold = loaded.whole() && loaded.last > impl_->number("duration") - 10 && !*impl_->readFailed &&
               !*impl_->soundFailed;
    }
    if (hold == impl_->holdsEnd) {
        return;
    }
    impl_->holdsEnd = hold;
    mpv_set_property_string(impl_->mpv, "keep-open", hold ? "yes" : "no");
    // the end waits for the last sounds to be heard: the jump back would drop them (a file that closes plays them out).
    // "weak" is mpv's default
    mpv_set_property_string(impl_->mpv, "gapless-audio", hold ? "no" : "weak");
}

bool Engine::startAgain() {
    if (!impl_->holdsEnd) {
        return false;
    }
    // waited for: were the hold let go before mpv has the jump, the file would close ("repeat once" does it at once)
    const char* back[] = {"seek", "0", "absolute", nullptr};
    return mpv_command(impl_->mpv, back) >= 0;
}

void Engine::addSubtitle(const std::string& url, bool select) {
    if (!select) {  // only listed: it takes the place of none, and none takes its own
        impl_->command({"sub-add", url.c_str(), "auto"});
        return;
    }
    impl_->dropSubtitles();
    if (impl_->seeking && impl_->flag("pause")) {
        impl_->subtitleDue = url;
        return;
    }
    impl_->command({"sub-add", url.c_str(), "select"}, Impl::kSubtitleAdded);
}

void Engine::setPaused(bool paused) {
    int value = paused ? 1 : 0;
    mpv_set_property(impl_->mpv, "pause", MPV_FORMAT_FLAG, &value);
}

void Engine::seekTo(double seconds) {
    ++*impl_->jumps;
    impl_->silentFrom = -1;
    impl_->atEnd = false;
    const std::string target = std::to_string(seconds);
    impl_->command({"seek", target.c_str(), "absolute"});
}

void Engine::setAudioTrack(int mpvId) {
    mpv_set_property_string(impl_->mpv, "aid", mpvId > 0 ? std::to_string(mpvId).c_str() : "no");
}

void Engine::setVolume(int percent) {
    double value = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    mpv_set_property(impl_->mpv, "volume", MPV_FORMAT_DOUBLE, &value);
}

void Engine::setSpeed(double speed) {
    double value = speed < 0.5 ? 0.5 : speed > 2.0 ? 2.0 : speed;
    mpv_set_property(impl_->mpv, "speed", MPV_FORMAT_DOUBLE, &value);
}

double Engine::speed() const {
    double value = 1.0;
    mpv_get_property(impl_->mpv, "speed", MPV_FORMAT_DOUBLE, &value);
    return value;
}

void Engine::setSubtitleTrack(int mpvId) {
    impl_->dropSubtitles();
    impl_->subtitleUnread = false;
    mpv_set_property_string(impl_->mpv, "sid", mpvId > 0 ? std::to_string(mpvId).c_str() : "no");
}

Engine::State Engine::state() const {
    State s;
    s.position = impl_->fileOver ? 0 : impl_->number("time-pos");
    s.duration = impl_->number("duration");
    s.paused = impl_->flag("pause");
    s.buffering = impl_->flag("paused-for-cache");
    s.seeking = impl_->seeking;
    s.soundPosition = impl_->number("audio-pts", -1);
    s.loadedUntil = std::max(s.position, impl_->number("demuxer-cache-time"));  // (a jump may have nothing there yet)
    s.loadedToEnd = impl_->diskCache && impl_->loadedParts().toEnd();
    s.subtitleTrack = static_cast<int>(impl_->integer("sid"));
    s.tracks = static_cast<int>(impl_->integer("track-list/count"));
    s.speed = impl_->number("speed");
    s.error = impl_->error;
    s.readFailed = *impl_->readFailed;
    s.soundEnded = impl_->soundEnded(s.position, s.soundPosition);
    return s;
}

std::vector<EngineEvent> Engine::drainEvents() {
    for (;;) {
        mpv_event* event = mpv_wait_event(impl_->mpv, 0);
        if (event == nullptr || event->event_id == MPV_EVENT_NONE) {
            break;
        }
        switch (event->event_id) {
        case MPV_EVENT_COMMAND_REPLY:
            if (event->error < 0) {
                PF_LOG_WARN("mpv: a command failed: %s", mpv_error_string(event->error));
            } else if (event->reply_userdata == Impl::kSubtitleAdded) {
                impl_->subtitleUnread = impl_->seeking;  // (as it was then: mpv's events come in order)
            }
            break;
        case MPV_EVENT_LOG_MESSAGE: {
            const auto* message = static_cast<mpv_event_log_message*>(event->data);
            std::string line = message->text != nullptr ? message->text : "";
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
                line.pop_back();
            }
            // a message some videos repeat every few seconds is written once, then with its count
            const std::string text = std::string("mpv [") + (message->prefix != nullptr ? message->prefix : "") +
                                     "]: " + line;
            if (const auto written = impl_->repeats.line(text)) {
                PF_LOG_WARN("%s", written->c_str());
            }
            break;
        }
        case MPV_EVENT_START_FILE:
        case MPV_EVENT_SEEK:
            impl_->seeking = true;
            impl_->fileOver = false;
            impl_->silentFrom = -1;  // (the end of the jump may be in the queue too)
            break;
        case MPV_EVENT_FILE_LOADED:
            impl_->loaded = true;
            impl_->pending.push_back(EngineEvent::FileLoaded);
            break;
        case MPV_EVENT_PLAYBACK_RESTART:
            impl_->seeking = false;
            impl_->pending.push_back(EngineEvent::Seeked);
            break;
        case MPV_EVENT_END_FILE: {
            impl_->seeking = false;
            impl_->subtitleDue.clear();
            impl_->subtitleUnread = false;
            const auto* end = static_cast<mpv_event_end_file*>(event->data);
            if (end->reason == MPV_END_FILE_REASON_EOF) {
                if (!impl_->fileOver) {  // (else told already, held there)
                    impl_->pending.push_back(EngineEvent::EndOfFile);
                }
                impl_->fileOver = true;
            } else if (end->reason == MPV_END_FILE_REASON_ERROR) {
                impl_->error = mpv_error_string(end->error);
                PF_LOG_WARN("player: the file cannot be played: %s", impl_->error.c_str());
                impl_->pending.push_back(EngineEvent::Error);
            }
            break;
        }
        default:
            break;
        }
    }
    if (!impl_->seeking) {
        if (!impl_->subtitleDue.empty()) {
            const std::string due = impl_->subtitleDue;
            addSubtitle(due, true);
        } else if (impl_->subtitleUnread && impl_->flag("pause")) {
            // another track and back reads it again, in one go: no picture is drawn in between
            mpv_command_string(impl_->mpv, "no-osd cycle sid up; no-osd cycle sid down");
        }
        impl_->subtitleUnread = false;
    }
    // Held at its end, mpv sends no event. Paused, the last picture stays and the end waits. Seen there twice in a row:
    // a jump asked for just before may still be on its way
    const bool atEnd =
        impl_->holdsEnd && !impl_->fileOver && impl_->flag("eof-reached") && !impl_->flag("pause");
    if (atEnd && impl_->atEnd) {
        impl_->fileOver = true;
        impl_->pending.push_back(EngineEvent::EndOfFile);
    }
    impl_->atEnd = atEnd;
    std::vector<EngineEvent> out;
    out.swap(impl_->pending);
    return out;
}

bool Engine::renderIfDue(VideoFrame& frame) {
    if ((mpv_render_context_update(impl_->render) & MPV_RENDER_UPDATE_FRAME) == 0) {
        return false;
    }
    const auto width = static_cast<int>(impl_->integer("dwidth"));
    const auto height = static_cast<int>(impl_->integer("dheight"));
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192) {
        return false;
    }
    // mpv wants a stride and a pointer on 64 bytes: a width whose rows are not (1080 px: 4320 bytes) goes through
    // its unaligned path, which ended Playtube on the console. Such a picture is drawn in an aligned buffer, then
    // its rows are packed into the frame.
    const std::size_t tight = static_cast<std::size_t>(width) * 4;
    const std::size_t stride = (tight + 63) / 64 * 64;
    frame.pixels.resize(tight * static_cast<std::size_t>(height));
    std::uint8_t* target = frame.pixels.data();
    if (stride != tight || reinterpret_cast<std::uintptr_t>(target) % 64 != 0) {
        impl_->aligned.resize(stride * static_cast<std::size_t>(height) + 64);
        const auto base = reinterpret_cast<std::uintptr_t>(impl_->aligned.data());
        target = impl_->aligned.data() + (64 - base % 64) % 64;
    }
    int size[2] = {width, height};
    char format[] = "rgb0";
    std::size_t strideParam = stride;
    int block = 0;  // never wait for the picture's display time: the frame loop must keep drawing the UI
    mpv_render_param params[] = {{MPV_RENDER_PARAM_SW_SIZE, size},
                                 {MPV_RENDER_PARAM_SW_FORMAT, format},
                                 {MPV_RENDER_PARAM_SW_STRIDE, &strideParam},
                                 {MPV_RENDER_PARAM_SW_POINTER, target},
                                 {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
                                 {MPV_RENDER_PARAM_INVALID, nullptr}};
    const auto start = std::chrono::steady_clock::now();
    const int rc = mpv_render_context_render(impl_->render, params);
    impl_->renderMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (rc < 0) {
        PF_LOG_WARN("mpv: render failed: %s", mpv_error_string(rc));
        return false;
    }
    if (target != frame.pixels.data()) {
        for (int y = 0; y < height; ++y) {
            std::memcpy(frame.pixels.data() + static_cast<std::size_t>(y) * tight,
                        target + static_cast<std::size_t>(y) * stride, tight);
        }
    }
    frame.width = width;
    frame.height = height;
    ++frame.serial;
    if (impl_->loaded && !impl_->shownFirst) {
        impl_->shownFirst = true;
        impl_->pending.push_back(EngineEvent::FirstFrame);
    }
    return true;
}

Engine::Stats Engine::stats() const {
    Stats s;
    s.decoderDrops = static_cast<long>(impl_->integer("decoder-frame-drop-count"));
    s.outputDrops = static_cast<long>(impl_->integer("frame-drop-count"));
    s.renderMs = impl_->renderMs;
    return s;
}

std::string Engine::tag(const char* name) const {
    // the file's tags, the key compared without case ("title", "Title", "TITLE")
    std::string out;
    mpv_node node;
    if (mpv_get_property(impl_->mpv, "metadata", MPV_FORMAT_NODE, &node) < 0) {
        return out;
    }
    if (node.format == MPV_FORMAT_NODE_MAP && node.u.list != nullptr) {
        for (int i = 0; i < node.u.list->num && out.empty(); ++i) {
            const char* key = node.u.list->keys[i];
            const mpv_node& value = node.u.list->values[i];
            if (key != nullptr && value.format == MPV_FORMAT_STRING && value.u.string != nullptr &&
                strcasecmp(key, name) == 0) {
                out = value.u.string;
            }
        }
    }
    mpv_free_node_contents(&node);
    return out.size() > 512 ? out.substr(0, 512) : out;
}

std::vector<Engine::Track> Engine::tracks() const {
    std::vector<Track> out;
    mpv_node node;
    if (mpv_get_property(impl_->mpv, "track-list", MPV_FORMAT_NODE, &node) < 0) {
        return out;
    }
    if (node.format == MPV_FORMAT_NODE_ARRAY && node.u.list != nullptr) {
        for (int i = 0; i < node.u.list->num && out.size() < 256; ++i) {
            const mpv_node& entry = node.u.list->values[i];
            if (entry.format != MPV_FORMAT_NODE_MAP || entry.u.list == nullptr) {
                continue;
            }
            Track track;
            std::string type;
            std::string file;
            for (int k = 0; k < entry.u.list->num; ++k) {
                const char* key = entry.u.list->keys[k];
                const mpv_node& value = entry.u.list->values[k];
                if (std::strcmp(key, "type") == 0 && value.format == MPV_FORMAT_STRING) {
                    type = value.u.string;
                } else if (std::strcmp(key, "id") == 0 && value.format == MPV_FORMAT_INT64) {
                    track.id = static_cast<int>(value.u.int64);
                } else if (std::strcmp(key, "title") == 0 && value.format == MPV_FORMAT_STRING) {
                    track.title = value.u.string;
                } else if (std::strcmp(key, "lang") == 0 && value.format == MPV_FORMAT_STRING) {
                    track.language = value.u.string;
                } else if (std::strcmp(key, "selected") == 0 && value.format == MPV_FORMAT_FLAG) {
                    track.selected = value.u.flag != 0;
                } else if (std::strcmp(key, "external-filename") == 0 && value.format == MPV_FORMAT_STRING) {
                    file = value.u.string;
                }
            }
            if (type != "audio" && type != "sub") {
                continue;
            }
            track.audio = type == "audio";
            if (track.title.empty() && !file.empty()) {
                const std::size_t slash = file.rfind('/');
                track.title = slash == std::string::npos ? file : file.substr(slash + 1);
            }
            out.push_back(std::move(track));
        }
    }
    mpv_free_node_contents(&node);
    return out;
}

std::string Engine::describe() const {
    return impl_->text("video-codec") + " " + impl_->text("width") + "x" + impl_->text("height") + " " +
           impl_->text("file-format");
}

}  // namespace playtube::player
