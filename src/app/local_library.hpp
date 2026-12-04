#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "youtube/models.hpp"

namespace playtube::app {

// A channel followed on the console, without a Google account.
struct LocalChannel {
    std::string id;      // "UC…"
    std::string name;
    std::string avatar;  // its picture's address, "" when not known
};

// A video watched on the console, without a Google account.
struct LocalWatch {
    youtube::Video video;        // what a card shows: id, title, channel, thumbnail, duration
    std::int64_t watched = 0;    // when it was last started (seconds since 1970)
};

// What Playtube keeps on the console for someone who uses it without a Google account: the channels followed and
// the videos watched, in a profile's library.json. It stays on the console: YouTube only sees the followed
// channels' ids, when their feeds are read, and the account gets them if the user says so at sign-in. Main thread.
class LocalLibrary {
public:
    static constexpr std::size_t kMaxChannels = 200;
    static constexpr std::size_t kMaxWatched = 300;

    // Read from `path` (missing or damaged: empty); "" keeps it in memory only.
    explicit LocalLibrary(std::string path = {});

    // The channels followed, the last one followed first.
    const std::vector<LocalChannel>& channels() const { return channels_; }
    bool follows(const std::string& channelId) const;
    // Follows a channel (again: its name and picture are brought up to date); false when the id is not one or the
    // list is full.
    bool follow(const LocalChannel& channel);
    void unfollow(const std::string& channelId);
    // Whether the question "add these channels to your account?" was answered since a channel was last followed
    // (it is not asked again at every sign-in).
    bool offered() const { return offered_; }
    void setOffered();

    // The videos watched, the last one watched first.
    const std::vector<LocalWatch>& watched() const { return watched_; }
    // A video that starts playing: it goes to the front (once in the list); the oldest go past kMaxWatched.
    // A playlist, a channel or a video without an id is not kept.
    void addWatched(const youtube::Video& video, std::int64_t now);
    // A video that could not be played after all leaves the list.
    void forgetWatched(const std::string& videoId);
    void clearWatched();

    // Writes the file when something changed; true when nothing is left to write.
    bool save();

private:
    std::string path_;
    std::vector<LocalChannel> channels_;
    std::vector<LocalWatch> watched_;
    bool offered_ = false;
    bool dirty_ = false;
};

}  // namespace playtube::app
