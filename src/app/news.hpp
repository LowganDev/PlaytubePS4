#pragma once

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "youtube/models.hpp"

namespace playtube::app {

// What is new in the subscriptions since the user's last visit of the Subscriptions tab (the dots of issue #22):
// the videos of the subscriptions' feed not among those seen at that visit, and, signed in, the channels YouTube
// marks as having something new. Kept per profile in its news.json: {"version":1,"seen":["videoId",…]}, the
// newest first, at most kMaxSeen. At the first run (no file, or a damaged one) what is there is taken as seen.
// Used on the main thread.
class NewsTracker {
public:
    static constexpr std::size_t kMaxSeen = 500;

    explicit NewsTracker(std::string file = {});  // "" keeps nothing

    // The subscriptions' videos as just read, newest first. `youtubeNewChannels`: signed in, the names of the
    // channels YouTube marks (VideoPage::newChannels); signed out, none.
    void noteFeed(const std::vector<youtube::Video>& feed,
                  std::optional<std::vector<std::string>> youtubeNewChannels = std::nullopt);
    bool subscriptionsHaveNew() const;
    bool channelsHaveNew() const;
    // Signed in: YouTube marks it (by name). Signed out: a video of the channel (its id, else its name) is new.
    bool channelHasNew(const std::string& channelId, const std::string& channelName) const;
    // The Subscriptions tab is opened: the ids new at this visit; from now on all of the feed is seen (saved).
    std::set<std::string> visitSubscriptions();
    // The feed noted belongs to an account that left (a sign-out) or came (a sign-in): forgotten, and the next feed
    // noted is taken as seen, as at a first run (the seen videos stay).
    void forgetFeed();
    // Changes whenever what is new changes (the tabs' dots draw again).
    unsigned generation() const { return generation_; }

private:
    bool isNew(const std::string& videoId) const;
    void save() const;

    std::string file_;
    bool known_ = false;  // a file was read: not the first run
    std::vector<std::string> seen_;  // the newest first
    std::vector<youtube::Video> feed_;
    std::optional<std::vector<std::string>> youtubeNewChannels_;
    unsigned generation_ = 0;
};

}  // namespace playtube::app
