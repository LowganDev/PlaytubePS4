#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "app/shell/video_pages.hpp"
#include "youtube/feed.hpp"

namespace playtube::app {

// "3 days ago", in the UI's language, for something `seconds` old ("just now" under a minute, "" when negative).
std::string agoText(std::int64_t seconds);

// The videos of several channels' feeds as one page: newest first, a video once, at most `max`; each with its
// "… ago" text for `now`.
youtube::VideoPage mergedFeed(std::vector<youtube::FeedVideo> videos, std::int64_t now, std::size_t max);

// The Subscriptions tab without a Google account: the latest videos of the channels followed on the console, from
// their public feeds (a few asked at a time; a channel that does not answer is left out; kept by the session for a
// while). An error only when channels are followed and not one of them answered.
constexpr std::size_t kLocalFeedVideos = 120;
constexpr std::size_t kLocalFeedRefresh = 40;  // channels asked at one visit of the tab, at most
First localSubscriptionsFeed(AppSession& session);

}  // namespace playtube::app
