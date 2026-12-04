#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "core/result.hpp"
#include "youtube/models.hpp"

namespace playtube::youtube {

// A video of a channel's public feed, with when it was published (seconds since 1970, 0 when not readable).
struct FeedVideo {
    Video video;  // id, title, channel, thumbnail; no duration and no view text (the feed has neither)
    std::int64_t published = 0;
};

// The public feed of a channel (/feeds/videos.xml?channel_id=…, Atom): its latest videos, newest first as YouTube
// gives them, at most kMaxFeedVideos. Needs no account. An answer that is not a feed is an error; an entry without
// a video id is left out.
constexpr std::size_t kMaxFeedVideos = 30;
core::Result<std::vector<FeedVideo>> parseChannelFeed(std::string_view text);

// "2026-12-01T17:00:07+00:00" (or "Z", or another offset) as seconds since 1970; 0 when it is not such a date.
std::int64_t parseFeedTime(std::string_view text);

}  // namespace playtube::youtube
