#include "app/downloads.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>

#include "core/data_dir.hpp"
#include "core/file_io.hpp"
#include "core/json.hpp"
#include "core/log.hpp"
#include "core/strings.hpp"
#include "core/utf.hpp"

namespace playtube::app {

namespace {

constexpr char kIndex[] = "downloads.json";
constexpr std::size_t kMaxIndexBytes = 4 * 1024 * 1024;
constexpr std::size_t kMaxText = 400;
constexpr std::size_t kMaxDownloads = 500;
constexpr long long kFirstRange = 256 * 1024;
constexpr long long kMinRange = 256 * 1024;
constexpr long long kMaxRange = 10 * 1024 * 1024;
constexpr double kRangeSeconds = 2;
constexpr int kRangeAttempts = 3;  // a range that fails is asked again, half as long, before the file stops

std::string bounded(std::string text, std::size_t max) {
    if (text.size() > max) {
        text.resize(max);
    }
    return text;
}

// a query parameter of a stream's address ("itag", "clen"): its value, empty when it is not there
std::string queryValue(const std::string& url, const std::string& key) {
    for (const char* lead : {"?", "&"}) {
        const std::string needle = lead + key + "=";
        const std::size_t at = url.find(needle);
        if (at != std::string::npos) {
            const std::size_t start = at + needle.size();
            const std::size_t end = url.find('&', start);
            return url.substr(start, end == std::string::npos ? std::string::npos : end - start);
        }
    }
    return {};
}

long long sizeOf(const std::string& path) {
    struct stat info {};
    return ::stat(path.c_str(), &info) == 0 ? static_cast<long long>(info.st_size) : 0;
}

bool exists(const std::string& path) {
    struct stat info {};
    return ::stat(path.c_str(), &info) == 0;
}

const char* stateName(DownloadState state) {
    switch (state) {
    case DownloadState::Queued:
        return "queued";
    case DownloadState::Downloading:
        return "downloading";
    case DownloadState::Paused:
        return "paused";
    case DownloadState::Done:
        return "done";
    case DownloadState::Failed:
        return "failed";
    }
    return "queued";
}

DownloadState stateFrom(const std::string& name) {
    if (name == "paused") {
        return DownloadState::Paused;
    }
    if (name == "done") {
        return DownloadState::Done;
    }
    if (name == "failed") {
        return DownloadState::Failed;
    }
    return DownloadState::Queued;  // "downloading" when the app closed: it goes on
}

std::int64_t nowSeconds() { return static_cast<std::int64_t>(std::time(nullptr)); }

// the thumbnail's address: YouTube's 720p frame, else its 480x360 one (both JPEG, unsigned)
std::vector<std::string> thumbnailUrls(const std::string& videoId) {
    return {"https://i.ytimg.com/vi/" + videoId + "/hq720.jpg", "https://i.ytimg.com/vi/" + videoId + "/hqdefault.jpg"};
}

}  // namespace

namespace {

// A space of any kind (no-break, the CJK keyboards' ideographic one…): as the ASCII space.
bool unicodeSpace(char32_t c) {
    return c == 0xA0 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000;
}

}  // namespace

std::string groupName(const std::string& typed) {
    std::string out;
    std::size_t pos = 0;
    std::size_t count = 0;
    std::size_t lastInk = 0;  // the length up to the last character that is not a space
    while (pos < typed.size() && count < 120) {
        char32_t c = core::nextCodePoint(typed, pos);
        if (c < 0x20 || c == 0x7F || (c >= 0x80 && c < 0xA0) || c == 0xFFFD || c == 0x200B || c == 0xFEFF) {
            continue;  // control characters, bad bytes, zero-width spaces
        }
        if (unicodeSpace(c)) {
            c = U' ';
        }
        if (c == U' ' && out.empty()) {
            continue;
        }
        core::appendCodePoint(out, c);
        ++count;
        if (c != U' ') {
            lastInk = out.size();
        }
    }
    out.resize(lastInk);
    if (core::trimmed(core::withoutEmoji(out)).empty()) {
        return {};  // emoji alone: shown as nothing (the interface leaves emoji out)
    }
    return out;
}

namespace {

// A letter as the search compares it: small, Latin letters without their accent.
char32_t searchLetter(char32_t c) {
    if (c >= U'A' && c <= U'Z') {
        return c + 32;
    }
    if (c >= 0xC0 && c <= 0x17F) {  // Latin-1 and Latin Extended-A
        static const char* const kLatin1 =  // U+00C0 to U+00FF ('?': not a letter with an accent)
            "aaaaaa?ceeeeiiii?nooooo?ouuuuy??aaaaaa?ceeeeiiii?nooooo?ouuuuy?y";
        if (c <= 0xFF) {
            const char plain = kLatin1[c - 0xC0];
            return plain == '?' ? c : static_cast<char32_t>(plain);
        }
        static const char* const kExtendedA =  // U+0100 to U+017F
            "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii??jjkk?lllllllll"
            "lnnnnnn???oooooo??rrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzz?";
        const char plain = kExtendedA[c - 0x100];
        return plain == '?' ? c : static_cast<char32_t>(plain);
    }
    if (c == 0x1A0 || c == 0x1A1) {  // Ơ ơ (Vietnamese)
        return U'o';
    }
    if (c == 0x1AF || c == 0x1B0) {  // Ư ư
        return U'u';
    }
    if (c >= 0x1EA0 && c <= 0x1EF9) {  // Vietnamese letters with two marks (Ạ…ỹ)
        return c <= 0x1EB7 ? U'a' : c <= 0x1EC7 ? U'e' : c <= 0x1ECB ? U'i' : c <= 0x1EE3 ? U'o' : c <= 0x1EF1 ? U'u' : U'y';
    }
    if (c >= 0xFF01 && c <= 0xFF5E) {  // full-width ASCII (CJK keyboards)
        return searchLetter(c - 0xFEE0);
    }
    if ((c >= 0x391 && c <= 0x3A9 && c != 0x3A2) || (c >= 0x410 && c <= 0x42F)) {  // Greek, Cyrillic capitals
        return c + 0x20;
    }
    if (c >= 0x400 && c <= 0x40F) {  // Ѐ to Џ
        return c + 0x50;
    }
    return c;
}

std::string searchKey(const std::string& text) {
    std::string out;
    std::size_t pos = 0;
    bool space = true;  // spaces at the start go, runs of them count as one
    while (pos < text.size()) {
        const char32_t c = searchLetter(core::nextCodePoint(text, pos));
        if ((c >= 0x300 && c <= 0x36F) || c == 0x200B || c == 0xFEFF) {
            continue;  // an accent written apart from its letter, zero-width spaces
        }
        const bool blank = c == U' ' || c == U'\t' || c == U'\n' || unicodeSpace(c);
        if (blank) {
            if (!space) {
                out += ' ';
            }
            space = true;
            continue;
        }
        space = false;
        core::appendCodePoint(out, c);
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

}  // namespace

bool matchesSearch(const Download& download, const std::string& query) {
    const std::string key = searchKey(query);
    return key.empty() || searchKey(download.title).find(key) != std::string::npos ||
           searchKey(download.channelName).find(key) != std::string::npos;
}

bool isVideoId(const std::string& id) {
    if (id.size() != 11) {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

int Download::percent() const {
    if (state == DownloadState::Done) {
        return 100;
    }
    if (total <= 0) {
        return 0;
    }
    return static_cast<int>(std::min<long long>(99, bytes * 100 / total));
}

core::Result<long long> downloadByRanges(const net::HttpClient& http, const std::string& url,
                                         const std::string& userAgent, const std::string& path, long long size,
                                         const std::function<void(long long)>& progress,
                                         const core::CancelToken& cancel,
                                         const std::function<bool(long long)>& roomFor) {
    core::FileSink sink(path, true);
    if (!sink.ok()) {
        return core::makeError(core::ErrorKind::Storage, "the file cannot be written");
    }
    if (size > 0 && sink.written() > size) {  // a part longer than the file: not this file's
        sink.restart();
    }
    long long range = kFirstRange;
    int failures = 0;
    for (;;) {
        const long long have = sink.written();
        if (size > 0 && have >= size) {
            break;
        }
        const long long last = (size > 0 ? std::min(size, have + range) : have + range) - 1;
        if (roomFor && !roomFor(last - have + 1)) {
            sink.keep();
            return core::makeError(core::ErrorKind::Storage, "no space");
        }
        net::HttpRequest request;
        request.url = url;
        request.timeoutMs = 60000;
        request.headers = {{"User-Agent", userAgent},
                           {"Range", "bytes=" + std::to_string(have) + "-" + std::to_string(last)}};
        long status = 0;
        long long received = 0;
        bool whole = false;  // the server answered the whole file (no range): kept only from the start
        const auto started = std::chrono::steady_clock::now();
        const auto response = http.download(
            request,
            [&](const char* data, std::size_t bytes) {
                if (status != 206 && !(status == 200 && have == 0)) {
                    return true;  // an error page or a whole file from elsewhere: not written
                }
                whole = status == 200;
                received += static_cast<long long>(bytes);
                if (!sink.write(data, bytes)) {
                    return false;
                }
                if (progress) {
                    progress(sink.written());
                }
                return true;
            },
            {}, {}, cancel, [&status](long code) { status = code; });
        if (!response.ok()) {
            if (response.error().kind == core::ErrorKind::Cancelled ||
                response.error().kind == core::ErrorKind::Storage || ++failures >= kRangeAttempts) {
                sink.keep();
                return response.error();
            }
            range = std::max(kMinRange, range / 2);  // what came of the range stays; the rest is asked again
            continue;
        }
        status = response.value().status;
        if (status == 416 && size <= 0) {  // past the end: the file is whole
            break;
        }
        if (status != 206 && !(status == 200 && have == 0)) {
            sink.keep();
            const core::ErrorKind kind = status == 403 || status == 410 ? core::ErrorKind::Blocked
                                         : status == 404              ? core::ErrorKind::NotFound
                                                                      : core::ErrorKind::Server;
            return core::makeError(kind, "HTTP " + std::to_string(status), static_cast<int>(status));
        }
        failures = 0;
        if (whole) {
            break;  // the whole file came in this answer
        }
        const long long asked = last - have + 1;
        if (size <= 0 && received < asked) {
            break;  // a short range: the end of the file
        }
        if (received == 0) {
            sink.keep();
            return core::makeError(core::ErrorKind::BadResponse, "an empty range");
        }
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        const double speed = static_cast<double>(received) / std::max(took, 0.05);
        range = std::max(kMinRange, std::min({kMaxRange, range * 2, static_cast<long long>(speed * kRangeSeconds)}));
    }
    if (size > 0 && sink.written() != size) {
        sink.keep();
        return core::makeError(core::ErrorKind::BadResponse, "the file is not the size its address gives");
    }
    const long long written = sink.written();
    if (!sink.commit()) {
        return core::makeError(core::ErrorKind::Storage, "the file cannot be written");
    }
    return written;
}

Downloads::Downloads(std::string folder) : folder_(std::move(folder)) {
    if (folder_.empty()) {
        return;
    }
    std::string text;
    const auto path = core::resolveInside(folder_, kIndex);
    if (!path || core::readSmallFile(*path, kMaxIndexBytes, text) != core::ReadStatus::Ok) {
        return;
    }
    const auto doc = core::json::Document::parse(text);
    if (!doc) {
        return;
    }
    std::size_t index = 0;
    std::size_t max = 0;
    yyjson_val* item = nullptr;
    yyjson_arr_foreach(core::json::array(doc->root(), "downloads"), index, max, item) {
        Download d;
        d.videoId = core::json::string(item, "id");
        if (!isVideoId(d.videoId) || entry(d.videoId) != nullptr || entries_.size() >= kMaxDownloads) {
            continue;
        }
        d.title = bounded(core::json::string(item, "title"), kMaxText);
        d.channelName = bounded(core::json::string(item, "channel"), kMaxText);
        d.channelId = bounded(core::json::string(item, "channelId"), 64);
        d.durationText = bounded(core::json::string(item, "duration"), 16);
        d.durationSeconds = static_cast<int>(std::clamp<std::int64_t>(core::json::integer(item, "seconds"), 0, 1000000));
        d.state = stateFrom(core::json::string(item, "state"));
        d.height = static_cast<int>(std::clamp<std::int64_t>(core::json::integer(item, "height"), 0, 4320));
        d.videoFormat = bounded(core::json::string(item, "videoFormat"), 16);
        d.audioFormat = bounded(core::json::string(item, "audioFormat"), 16);
        d.separateAudio = core::json::boolean(item, "separateAudio");
        d.total = std::max<std::int64_t>(0, core::json::integer(item, "total"));
        d.addedAt = std::max<std::int64_t>(0, core::json::integer(item, "added"));
        d.hasThumbnail = exists(pathOf(d.videoId, "thumb.jpg"));
        d.group = groupName(bounded(core::json::string(item, "group"), 1024));
        if (d.state == DownloadState::Done && !exists(pathOf(d.videoId, "video.mp4"))) {
            d.state = DownloadState::Failed;  // its file went (removed by hand): it can be downloaded again
            d.error = core::ErrorKind::Storage;
        }
        // what the part files hold: the progress shown until it goes on
        d.bytes = d.state == DownloadState::Done
                      ? sizeOf(pathOf(d.videoId, "video.mp4")) + sizeOf(pathOf(d.videoId, "audio.m4a"))
                      : sizeOf(pathOf(d.videoId, "video.mp4.part")) + sizeOf(pathOf(d.videoId, "video.mp4")) +
                            sizeOf(pathOf(d.videoId, "audio.m4a.part")) + sizeOf(pathOf(d.videoId, "audio.m4a"));
        entries_.push_back({std::move(d), false});
    }
}

Downloads::~Downloads() { stop(); }

void Downloads::start(Resolve resolve, const net::HttpClient& http, bool runInline) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (folder_.empty() || resolve_) {
        return;
    }
    resolve_ = std::move(resolve);
    http_ = &http;
    inline_ = runInline;
    if (!inline_) {
        thread_ = std::thread([this] { loop(); });
    }
}

void Downloads::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        currentCancel_.cancel();
    }
    wake_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
}

std::vector<Download> Downloads::list() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Download> out;
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
        if (!it->removed) {
            out.push_back(it->download);
        }
    }
    return out;
}

std::vector<std::string> Downloads::groups() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> out;
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {  // the newest download first
        const std::string& group = it->download.group;
        if (!it->removed && !group.empty() && std::find(out.begin(), out.end(), group) == out.end()) {
            out.push_back(group);
        }
    }
    return out;
}

bool Downloads::setGroup(const std::string& videoId, const std::string& group) {
    std::lock_guard<std::mutex> lock(mutex_);
    Entry* e = entry(videoId);
    if (e == nullptr || e->removed) {
        return false;
    }
    e->download.group = groupName(group);
    changed();
    save();
    return true;
}

bool Downloads::renameGroup(const std::string& group, const std::string& newName) {
    const std::string name = groupName(newName);
    std::lock_guard<std::mutex> lock(mutex_);
    bool exists = false;
    bool taken = false;
    for (const Entry& e : entries_) {
        exists = exists || (!e.removed && e.download.group == group);
        taken = taken || (!e.removed && e.download.group == name);
    }
    if (group.empty() || name.empty() || !exists || (taken && name != group)) {
        return false;
    }
    for (Entry& e : entries_) {
        if (e.download.group == group) {
            e.download.group = name;
        }
    }
    changed();
    save();
    return true;
}

void Downloads::dissolveGroup(const std::string& group) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (group.empty()) {
        return;
    }
    for (Entry& e : entries_) {
        if (e.download.group == group) {
            e.download.group.clear();
        }
    }
    changed();
    save();
}

std::optional<Download> Downloads::find(const std::string& videoId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const Entry* e = entry(videoId);
    if (e == nullptr || e->removed) {
        return std::nullopt;
    }
    return e->download;
}

std::optional<DownloadFiles> Downloads::files(const std::string& videoId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const Entry* e = entry(videoId);
    if (e == nullptr || e->removed || e->download.state != DownloadState::Done) {
        return std::nullopt;
    }
    DownloadFiles files;
    files.video = pathOf(videoId, "video.mp4");
    files.audio = e->download.separateAudio ? pathOf(videoId, "audio.m4a") : std::string();
    files.thumbnail = e->download.hasThumbnail ? pathOf(videoId, "thumb.jpg") : std::string();
    if (files.video.empty() || (e->download.separateAudio && files.audio.empty())) {
        return std::nullopt;
    }
    return files;
}

unsigned Downloads::generation() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return generation_;
}

bool Downloads::add(Download details) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (folder_.empty() || !isVideoId(details.videoId) || entries_.size() >= kMaxDownloads) {
            return false;
        }
        if (Entry* known = entry(details.videoId); known != nullptr) {
            if (!known->removed) {
                return false;
            }
            return false;  // still being removed: asked again once it is gone
        }
        details.title = bounded(details.title, kMaxText);
        details.channelName = bounded(details.channelName, kMaxText);
        details.state = DownloadState::Queued;
        details.bytes = 0;
        details.total = 0;
        details.bytesPerSecond = 0;
        details.addedAt = details.addedAt > 0 ? details.addedAt : nowSeconds();
        entries_.push_back({std::move(details), false});
        save();
        changed();
    }
    wake_.notify_all();
    if (inline_) {
        while (runOne()) {
        }
    }
    return true;
}

void Downloads::pause(const std::string& videoId) {
    std::lock_guard<std::mutex> lock(mutex_);
    Entry* e = entry(videoId);
    if (e == nullptr || e->removed) {
        return;
    }
    if (current_ == videoId) {
        pauseCurrent_ = true;
        currentCancel_.cancel();
        return;
    }
    if (e->download.state == DownloadState::Queued) {
        e->download.state = DownloadState::Paused;
        save();
        changed();
    }
}

void Downloads::resume(const std::string& videoId) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Entry* e = entry(videoId);
        if (e == nullptr || e->removed ||
            (e->download.state != DownloadState::Paused && e->download.state != DownloadState::Failed)) {
            return;
        }
        e->download.state = DownloadState::Queued;
        save();
        changed();
    }
    wake_.notify_all();
    if (inline_) {
        while (runOne()) {
        }
    }
}

void Downloads::remove(const std::string& videoId) {
    std::lock_guard<std::mutex> lock(mutex_);
    Entry* e = entry(videoId);
    if (e == nullptr || e->removed) {
        return;
    }
    if (current_ == videoId) {  // its files go once it has stopped writing them
        e->removed = true;
        currentCancel_.cancel();
        changed();
        return;
    }
    deleteFiles(videoId);
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [&videoId](const Entry& other) { return other.download.videoId == videoId; }),
                   entries_.end());
    save();
    changed();
}

void Downloads::loop() {
    for (;;) {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] {
                return stopping_ || std::any_of(entries_.begin(), entries_.end(), [](const Entry& e) {
                           return !e.removed && e.download.state == DownloadState::Queued;
                       });
            });
            if (stopping_) {
                return;
            }
        }
        runOne();
    }
}

bool Downloads::runOne() {
    std::string videoId;
    core::CancelToken cancel;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ || !current_.empty()) {
            return false;
        }
        for (Entry& e : entries_) {
            if (!e.removed && e.download.state == DownloadState::Queued) {
                videoId = e.download.videoId;
                e.download.state = DownloadState::Downloading;
                e.download.bytesPerSecond = 0;
                break;
            }
        }
        if (videoId.empty()) {
            return false;
        }
        current_ = videoId;
        currentCancel_ = core::CancelToken();
        cancel = currentCancel_;
        pauseCurrent_ = false;
        changed();
    }
    fetch(videoId, cancel);
    return true;
}

void Downloads::fetch(const std::string& videoId, const core::CancelToken& cancel) {
    const std::string dir = pathOf(videoId, "");
    if (dir.empty() || !core::makeDirs(dir)) {
        finish(videoId, core::ErrorKind::Storage, false);
        return;
    }
    // the thumbnail first: the card has its picture even without a connection
    bool thumbnail = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const Entry* e = entry(videoId);
        thumbnail = e != nullptr && e->download.hasThumbnail;
    }
    if (!thumbnail && fetchImage) {
        for (const std::string& url : thumbnailUrls(videoId)) {
            auto picture = fetchImage(url, cancel);
            if (picture.ok() && !picture.value().empty() && core::writeFileAtomic(pathOf(videoId, "thumb.jpg"), picture.value())) {
                std::lock_guard<std::mutex> lock(mutex_);
                if (Entry* e = entry(videoId)) {
                    e->download.hasThumbnail = true;
                    changed();
                }
                break;
            }
        }
    }
    // the streams answer only for a while: a refused file is asked for again once, with new addresses
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto streams = resolve_(videoId, cancel);
        if (!streams.ok()) {
            finish(videoId, streams.error().kind, streams.error().kind == core::ErrorKind::Cancelled);
            return;
        }
        const youtube::Streams& s = streams.value();
        if (!s.hls.empty() || s.live || s.video.empty()) {
            finish(videoId, core::ErrorKind::UnsupportedServer, false);  // a live or HLS only: not a file
            return;
        }
        const std::string videoFormat = queryValue(s.video, "itag");
        const std::string audioFormat = s.audio.empty() ? std::string() : queryValue(s.audio, "itag");
        const long long videoSize = std::atoll(queryValue(s.video, "clen").c_str());
        const long long audioSize = s.audio.empty() ? 0 : std::atoll(queryValue(s.audio, "clen").c_str());
        const std::string videoPath = pathOf(videoId, "video.mp4");
        const std::string audioPath = pathOf(videoId, "audio.m4a");
        {
            std::lock_guard<std::mutex> lock(mutex_);
            Entry* e = entry(videoId);
            if (e == nullptr) {
                return;
            }
            Download& d = e->download;
            // another format than the part begun: that part is of no use
            if (d.videoFormat != videoFormat) {
                ::unlink((videoPath + ".part").c_str());
                ::unlink(videoPath.c_str());
            }
            if (d.audioFormat != audioFormat || s.audio.empty()) {
                ::unlink((audioPath + ".part").c_str());
                ::unlink(audioPath.c_str());
            }
            d.videoFormat = videoFormat;
            d.audioFormat = audioFormat;
            d.separateAudio = !s.audio.empty();
            d.height = s.height;
            if (d.title.empty()) {
                d.title = bounded(s.title, kMaxText);
            }
            if (d.durationSeconds <= 0) {
                d.durationSeconds = s.durationSeconds;
            }
            d.total = videoSize > 0 && (s.audio.empty() || audioSize > 0) ? videoSize + audioSize : 0;
            save();
            changed();
        }
        // room for what is left of both files, and the spare kept free
        const auto roomFor = [this](long long bytes) {
            const long long free = freeSpace ? freeSpace() : 0;
            return free <= 0 || free >= bytes + kSpareBytes;
        };
        {
            long long left = videoSize > 0 ? videoSize - (exists(videoPath) ? videoSize : sizeOf(videoPath + ".part")) : 0;
            left += audioSize > 0 ? audioSize - (exists(audioPath) ? audioSize : sizeOf(audioPath + ".part")) : 0;
            if (!roomFor(std::max(0LL, left))) {
                PF_LOG_WARN("downloads: %s: not enough space for %lld bytes", videoId.c_str(), left);
                finish(videoId, core::ErrorKind::Storage, false);
                return;
            }
        }
        PF_LOG_INFO("downloads: %s: %dp from %s%s", videoId.c_str(), s.height, s.client.c_str(),
                    s.audio.empty() ? ", one file" : "");
        auto lastTick = std::chrono::steady_clock::now();
        long long lastBytes = -1;
        long long videoHave = exists(videoPath) ? sizeOf(videoPath) : 0;
        const auto report = [&](long long videoBytes, long long audioBytes) {
            const auto now = std::chrono::steady_clock::now();
            const double elapsed = std::chrono::duration<double>(now - lastTick).count();
            std::lock_guard<std::mutex> lock(mutex_);
            Entry* e = entry(videoId);
            if (e == nullptr) {
                return;
            }
            const long long bytes = videoBytes + audioBytes;
            if (lastBytes < 0) {
                lastBytes = bytes;
                lastTick = now;
            } else if (elapsed >= 1.0) {
                const double speed = static_cast<double>(bytes - lastBytes) / elapsed;
                e->download.bytesPerSecond =
                    e->download.bytesPerSecond > 0 ? e->download.bytesPerSecond * 0.6 + speed * 0.4 : speed;
                lastBytes = bytes;
                lastTick = now;
            }
            e->download.bytes = bytes;
            changed();
        };
        core::Result<long long> video = videoHave;
        if (!exists(videoPath)) {
            video = downloadByRanges(*http_, s.video, s.userAgent, videoPath, videoSize,
                                     [&](long long have) { report(have, 0); }, cancel, roomFor);
        }
        if (!video.ok()) {
            if (video.error().kind == core::ErrorKind::Blocked && attempt == 0 && !cancel.cancelled()) {
                PF_LOG_INFO("downloads: %s: the address was refused, asked again", videoId.c_str());
                continue;
            }
            finish(videoId, video.error().kind, video.error().kind == core::ErrorKind::Cancelled);
            return;
        }
        videoHave = video.value();
        if (!s.audio.empty() && !exists(audioPath)) {
            auto audio = downloadByRanges(*http_, s.audio, s.userAgent, audioPath, audioSize,
                                          [&](long long have) { report(videoHave, have); }, cancel, roomFor);
            if (!audio.ok()) {
                if (audio.error().kind == core::ErrorKind::Blocked && attempt == 0 && !cancel.cancelled()) {
                    PF_LOG_INFO("downloads: %s: the address was refused, asked again", videoId.c_str());
                    continue;
                }
                finish(videoId, audio.error().kind, audio.error().kind == core::ErrorKind::Cancelled);
                return;
            }
        }
        finish(videoId, std::nullopt, false);
        return;
    }
    finish(videoId, core::ErrorKind::Blocked, false);
}

void Downloads::finish(const std::string& videoId, std::optional<core::ErrorKind> error, bool stopped) {
    std::optional<Download> ended;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        current_.clear();
        Entry* e = entry(videoId);
        if (e == nullptr) {
            return;
        }
        if (e->removed) {
            deleteFiles(videoId);
            entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                          [&videoId](const Entry& other) { return other.download.videoId == videoId; }),
                           entries_.end());
            save();
            changed();
            return;
        }
        Download& d = e->download;
        d.bytesPerSecond = 0;
        if (!error) {
            d.state = DownloadState::Done;
            d.bytes = sizeOf(pathOf(videoId, "video.mp4")) + sizeOf(pathOf(videoId, "audio.m4a"));
            d.total = d.bytes;
            ended = d;
            PF_LOG_INFO("downloads: %s done, %lld bytes", videoId.c_str(), d.bytes);
        } else if (stopped || *error == core::ErrorKind::Cancelled) {
            // paused by the user, or the app is closing: it waits again at the next start
            d.state = pauseCurrent_ ? DownloadState::Paused : DownloadState::Queued;
        } else {
            d.state = DownloadState::Failed;
            d.error = *error;
            ended = d;
            PF_LOG_WARN("downloads: %s failed: %s", videoId.c_str(), core::errorKindName(*error));
        }
        pauseCurrent_ = false;
        save();
        changed();
    }
    if (ended && onFinished) {
        onFinished(*ended);
    }
}

Downloads::Entry* Downloads::entry(const std::string& videoId) {
    for (Entry& e : entries_) {
        if (e.download.videoId == videoId) {
            return &e;
        }
    }
    return nullptr;
}

const Downloads::Entry* Downloads::entry(const std::string& videoId) const {
    for (const Entry& e : entries_) {
        if (e.download.videoId == videoId) {
            return &e;
        }
    }
    return nullptr;
}

void Downloads::changed() { ++generation_; }

void Downloads::save() {
    const auto path = core::resolveInside(folder_, kIndex);
    if (!path || !core::makeDirs(folder_)) {
        return;
    }
    core::json::Writer writer;
    writer.object();
    writer.key("version").value(1);
    writer.key("downloads").array();
    for (const Entry& e : entries_) {
        if (e.removed) {
            continue;
        }
        const Download& d = e.download;
        writer.object();
        writer.key("id").value(d.videoId);
        writer.key("title").value(d.title);
        writer.key("channel").value(d.channelName);
        writer.key("channelId").value(d.channelId);
        writer.key("duration").value(d.durationText);
        writer.key("seconds").value(static_cast<std::int64_t>(d.durationSeconds));
        writer.key("state").value(stateName(d.state));
        writer.key("height").value(static_cast<std::int64_t>(d.height));
        writer.key("videoFormat").value(d.videoFormat);
        writer.key("audioFormat").value(d.audioFormat);
        writer.key("separateAudio").value(d.separateAudio);
        writer.key("total").value(static_cast<std::int64_t>(d.total));
        writer.key("added").value(d.addedAt);
        if (!d.group.empty()) {
            writer.key("group").value(d.group);
        }
        writer.end();
    }
    writer.end();
    writer.end();
    const std::string text = writer.str();
    if (text.size() < 16 || !core::writeFileAtomic(*path, text)) {
        PF_LOG_WARN("downloads: the list could not be saved");
    }
}

std::string Downloads::pathOf(const std::string& videoId, const char* name) const {
    if (folder_.empty() || !isVideoId(videoId)) {
        return {};
    }
    const std::string relative = *name != '\0' ? videoId + "/" + name : videoId;
    const auto path = core::resolveInside(folder_, relative);
    return path ? *path : std::string();
}

void Downloads::deleteFiles(const std::string& videoId) const {
    const std::string dir = pathOf(videoId, "");
    if (dir.empty()) {
        return;
    }
    for (const char* name : {"video.mp4", "video.mp4.part", "audio.m4a", "audio.m4a.part", "thumb.jpg"}) {
        const std::string path = pathOf(videoId, name);
        if (!path.empty()) {
            ::unlink(path.c_str());
        }
    }
    ::rmdir(dir.c_str());
}

}  // namespace playtube::app
