#pragma once

#include <functional>
#include <set>
#include <string>
#include <vector>

#include "youtube/models.hpp"

namespace playtube::app {

// What is new in the subscriptions (the dots): the videos of the subscriptions' feed not among those
// seen (at the last visit of the Subscriptions tab, or opened one by one), and, per channel, the feed videos the
// user has not seen by opening the channel. Kept per profile in its news.json:
// {"version":1,"seen":["videoId",…],"channelSeen":["videoId",…]}, each the newest first, at most kMaxSeen. At the
// first run (no file, or a damaged one) what is there is taken as seen; a file of 1.7 has no "channelSeen": the
// first feed noted is then all seen for the channels. Used on the main thread.
class NewsTracker {
public:
    static constexpr std::size_t kMaxSeen = 500;

    explicit NewsTracker(std::string file = {});  // "" keeps nothing

    // The subscriptions' videos as just read, newest first.
    void noteFeed(const std::vector<youtube::Video>& feed);
    bool subscriptionsHaveNew() const;
    // A feed video of the channel (matched by id when both have one, else by name) not seen for the channel.
    bool channelHasNew(const std::string& channelId, const std::string& channelName) const;
    // The Subscriptions tab is opened: the ids new at this visit; from now on all of the feed is seen (saved).
    std::set<std::string> visitSubscriptions();
    // A video is opened: it is seen (saved, once a feed was noted), and remembered as opened until the app closes.
    void opened(const std::string& videoId);
    bool wasOpened(const std::string& videoId) const { return openedNow_.count(videoId) != 0; }
    // A channel is opened: its feed videos are seen for the channel (saved).
    void channelOpened(const std::string& channelId, const std::string& channelName);
    // "Mark all as seen": all of the feed's videos are seen for the channels (saved); nothing while no feed was noted.
    void markChannelsSeen();
    // The feed noted belongs to an account that left (a sign-out) or came (a sign-in): forgotten, and the next feed
    // noted is taken as seen, as at a first run (the seen videos stay).
    void forgetFeed();
    // Changes whenever what is new changes (the tabs' dots draw again).
    unsigned generation() const { return generation_; }

private:
    bool isNew(const std::string& videoId) const;
    bool isNewForChannel(const std::string& videoId) const;
    void adoptChannelSeen();  // when pending: all of the feed is seen for the channels
    // The feed's videos that `which` answers true for are seen for their channels (saved).
    void seenForChannels(const std::function<bool(const youtube::Video&)>& which);
    void save() const;

    std::string file_;
    bool known_ = false;  // a file was read: not the first run
    bool channelsPending_ = true;  // no "channelSeen" yet: the next feed noted is all seen for the channels
    std::vector<std::string> seen_;  // the newest first
    std::vector<std::string> channelSeen_;  // the newest first
    std::set<std::string> openedNow_;  // opened in this run only
    std::vector<youtube::Video> feed_;
    unsigned generation_ = 0;
};

}  // namespace playtube::app
