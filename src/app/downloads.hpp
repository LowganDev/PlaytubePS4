#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/result.hpp"
#include "core/task.hpp"
#include "net/http.hpp"
#include "youtube/streams.hpp"

namespace playtube::app {

enum class DownloadState { Queued, Downloading, Paused, Done, Failed };

// A video kept on the console to watch without a connection: its files in <downloads>/<video id>/ (video.mp4, and
// audio.m4a when YouTube sends the sound apart, thumb.jpg), the card's details, and how far it got.
struct Download {
    std::string videoId;
    std::string title;
    std::string channelName;
    std::string channelId;
    std::string durationText;
    int durationSeconds = 0;
    DownloadState state = DownloadState::Queued;
    int height = 0;
    std::string videoFormat;  // the format (itag) of the file begun: a part file goes on only with the same one
    std::string audioFormat;
    bool separateAudio = false;
    long long bytes = 0;        // received so far, both files
    long long total = 0;        // both files' size when known, else 0
    double bytesPerSecond = 0;  // while it downloads
    core::ErrorKind error = core::ErrorKind::Network;  // Failed: why (Storage: not enough space on the console)
    std::int64_t addedAt = 0;   // seconds since 1970
    bool hasThumbnail = false;
    std::string group;  // the group it was put in (groupName), "" none

    int percent() const;  // 0 to 100 (0 while the size is not known)
};

// Where a finished download's files are.
struct DownloadFiles {
    std::string video;
    std::string audio;      // empty: the sound is in the video file
    std::string thumbnail;  // empty when none could be fetched
};

// One file read in bounded ranges (YouTube sends a request to the end of the file at about twice the speed the
// video plays, and bounded ranges as fast as the connection goes), into "<path>.part", continued from what that
// part already holds. A first range of 256 KiB goes alone; answered as a range, with `size` known, the rest comes
// 4 ranges at once, each on its own connection (threads of this call, all ended when it returns), written in file
// order: the part is always a start of the file. A range's size follows its connection: what the last one's speed
// brings in two seconds, 256 KiB to 8 MiB (at most 4 ranges, 32 MiB, claimed and not yet written; up to 10 MiB
// when one at a time). `size`: the file's length when the address tells it (0: one range at a time until one comes
// short). `progress` gets the bytes the part holds, on the calling thread. The part file is renamed to `path` once
// whole; it stays when the download stops early (cancelled, refused, no network): a range that fails stops them
// all, at once when refused, after 3 tries when its connection failed; a cancel always ends as Cancelled.
// `roomFor` (optional): asked before each range with its length; false stops the file (ErrorKind::Storage, "no
// space") with its part kept.
core::Result<long long> downloadByRanges(const net::HttpClient& http, const std::string& url,
                                         const std::string& userAgent, const std::string& path, long long size,
                                         const std::function<void(long long)>& progress,
                                         const core::CancelToken& cancel,
                                         const std::function<bool(long long)>& roomFor = {});

// What the downloads always leave free on the console's disk (for the system, the saves and the app).
constexpr long long kSpareBytes = 1024LL * 1024 * 1024;

// The downloads: kept in <folder>/downloads.json, fetched one at a time on a thread of their own, the oldest
// waiting first. Every method may be called from any thread.
class Downloads {
public:
    // The video's playable files for the quality chosen (YouTube's streams), on the downloads' thread.
    using Resolve =
        std::function<core::Result<youtube::Streams>(const std::string& videoId, const core::CancelToken& cancel)>;

    // `folder`: <data>/downloads (made when the first download starts); empty: nothing is downloaded. The list is
    // read from <folder>/downloads.json; one that was downloading when the app closed waits again.
    explicit Downloads(std::string folder = {});
    ~Downloads();  // stop()
    Downloads(const Downloads&) = delete;
    Downloads& operator=(const Downloads&) = delete;

    // Starts the thread. `runInline` (test mode): no thread, a download runs to its end inside add() / resume().
    void start(Resolve resolve, const net::HttpClient& http, bool runInline = false);
    // The download running stops (its part files stay: it goes on at the next start); the thread ends.
    void stop();

    bool available() const { return !folder_.empty(); }
    const std::string& folder() const { return folder_; }
    std::vector<Download> list() const;  // the newest first
    std::optional<Download> find(const std::string& videoId) const;
    std::optional<DownloadFiles> files(const std::string& videoId) const;  // a finished one only
    unsigned generation() const;  // grows with every change: a screen draws again when it moved

    // Adds a video to download (false: it is already there, the id is not a video's, or there is no folder).
    bool add(Download details);
    void pause(const std::string& videoId);
    void resume(const std::string& videoId);  // a paused or failed one waits again
    void remove(const std::string& videoId);  // stops it and deletes its files

    // Groups: a download may be in one, by its name; a group exists while a download is in it.
    // The groups' names, the one holding the most recent download first.
    std::vector<std::string> groups() const;
    // Puts a download in `group` (cleaned by groupName; "" takes it out of its group). False: not a download.
    bool setGroup(const std::string& videoId, const std::string& group);
    // False: no such group, an empty new name, or the name of another group.
    bool renameGroup(const std::string& group, const std::string& newName);
    void dissolveGroup(const std::string& group);  // its downloads stay, in no group

    // Called on the downloads' thread when one ends, done or failed (not paused nor removed).
    std::function<void(const Download&)> onFinished;
    // The disk's free space (core::freeBytes of the folder; tests replace it); 0: not known, nothing is checked.
    std::function<long long()> freeSpace;
    // What the thumbnail is fetched with (the session's pictures); none: no thumbnail is kept.
    std::function<core::Result<std::string>(const std::string& url, const core::CancelToken&)> fetchImage;
    // A file could not be had from its address: `resolve` must give new ones next.
    std::function<void(const std::string& videoId)> forgetStreams;

private:
    struct Entry {
        Download download;
        bool removed = false;  // removed while it was downloading: its files go when it stops
    };
    void loop();
    bool runOne();  // the oldest waiting one, to its end; false when none waits
    void fetch(const std::string& videoId, const core::CancelToken& cancel);
    void forgetAddresses(const std::string& videoId, core::ErrorKind error) const;
    void finish(const std::string& videoId, std::optional<core::ErrorKind> error, bool paused);
    Entry* entry(const std::string& videoId);
    const Entry* entry(const std::string& videoId) const;
    void changed();  // under the lock
    void save();     // under the lock
    std::string pathOf(const std::string& videoId, const char* name) const;
    void deleteFiles(const std::string& videoId) const;

    std::string folder_;
    Resolve resolve_;
    const net::HttpClient* http_ = nullptr;
    bool inline_ = false;
    bool stopping_ = false;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::thread thread_;
    std::vector<Entry> entries_;  // oldest first
    std::string current_;         // the one downloading
    core::CancelToken currentCancel_;
    bool pauseCurrent_ = false;
    unsigned generation_ = 1;
};

// A group's name as kept: no control characters, no space around it, 120 characters at most ("" when nothing is
// left).
std::string groupName(const std::string& typed);
// Whether a download's title or channel holds `query`, whatever the case and the accents (Latin letters lose
// their accents; Greek and Cyrillic capitals match their small letters). An empty query matches.
bool matchesSearch(const Download& download, const std::string& query);

// A YouTube video id: 11 letters, digits, "-" or "_".
bool isVideoId(const std::string& id);

}  // namespace playtube::app
