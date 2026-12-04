#include "app/shell/local_feed.hpp"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>
#include <utility>

#include "ui/i18n.hpp"

namespace playtube::app {

std::string agoText(std::int64_t seconds) {
    if (seconds < 0) {
        return {};
    }
    if (seconds < 60) {
        return ui::tr("time.ago.now");
    }
    struct Unit {
        std::int64_t seconds;
        const char* key;
    };
    static constexpr Unit kUnits[] = {{365 * 86400, "time.ago.year"}, {30 * 86400, "time.ago.month"},
                                      {7 * 86400, "time.ago.week"},   {86400, "time.ago.day"},
                                      {3600, "time.ago.hour"},        {60, "time.ago.minute"}};
    for (const Unit& unit : kUnits) {
        if (seconds >= unit.seconds) {
            return ui::translator().plural(unit.key, seconds / unit.seconds);
        }
    }
    return {};
}

youtube::VideoPage mergedFeed(std::vector<youtube::FeedVideo> videos, std::int64_t now, std::size_t max) {
    std::stable_sort(videos.begin(), videos.end(),
                     [](const youtube::FeedVideo& a, const youtube::FeedVideo& b) { return a.published > b.published; });
    youtube::VideoPage page;
    for (youtube::FeedVideo& entry : videos) {
        if (page.items.size() >= max) {
            break;
        }
        const bool twice = std::any_of(page.items.begin(), page.items.end(),
                                       [&entry](const youtube::Video& known) { return known.id == entry.video.id; });
        if (twice) {
            continue;
        }
        if (entry.published > 0) {
            entry.video.publishedText = agoText(std::max<std::int64_t>(0, now - entry.published));
        }
        page.items.push_back(std::move(entry.video));
    }
    return page;
}

First localSubscriptionsFeed(AppSession& session) {
    AppSession* shared = &session;
    std::vector<std::string> channels;
    for (const LocalChannel& channel : session.library().channels()) {
        channels.push_back(channel.id);
    }
    return [shared, channels](const core::CancelToken& cancel) -> core::Result<youtube::VideoPage> {
        const std::int64_t now = shared->now();
        // the channels to ask: those never read, then the ones read longest ago; at most kLocalFeedRefresh a visit
        // (a burst of requests is what YouTube's bot check looks for), the others keep what was read
        std::vector<std::pair<std::int64_t, std::string>> due;
        for (const std::string& id : channels) {
            const auto known = shared->channelFeed(id);
            const std::int64_t age = known ? now - known->at : AppSession::kLocalFeedSeconds;
            if (!known || age < 0 || age >= AppSession::kLocalFeedSeconds) {
                due.emplace_back(known ? known->at : 0, id);
            }
        }
        std::stable_sort(due.begin(), due.end());
        if (due.size() > kLocalFeedRefresh) {
            due.resize(kLocalFeedRefresh);
        }
        std::mutex mutex;
        std::atomic<std::size_t> next{0};
        core::Error failure = core::makeError(core::ErrorKind::Network, "no channel answered");
        const auto work = [&] {
            for (std::size_t i = next++; i < due.size() && !cancel.cancelled(); i = next++) {
                auto feed = shared->youtube().channelFeed(due[i].second, cancel);
                if (feed.ok()) {
                    for (youtube::FeedVideo& video : feed.value()) {
                        if (video.video.channelId.empty()) {
                            video.video.channelId = due[i].second;
                        }
                    }
                    shared->setChannelFeed(due[i].second, std::move(feed.value()), now);  // kept even if cancelled next
                } else {
                    std::lock_guard<std::mutex> lock(mutex);
                    failure = feed.error();
                }
            }
        };
        {
            // one more thread beside this one, never more: the console's pool is small and the pictures need it
            std::thread helper;
            if (!shared->synchronous && due.size() > 1) {
                try {
                    helper = std::thread(work);
                } catch (...) {  // no thread to be had: this one does it all
                }
            }
            work();
            if (helper.joinable()) {
                helper.join();
            }
        }
        if (cancel.cancelled()) {
            return core::makeError(core::ErrorKind::Cancelled, "cancelled");
        }
        std::vector<youtube::FeedVideo> videos;
        bool any = false;
        for (const std::string& id : channels) {  // only the channels followed now
            if (const auto known = shared->channelFeed(id)) {
                any = true;
                videos.insert(videos.end(), known->videos.begin(), known->videos.end());
            }
        }
        if (!any && !channels.empty()) {
            return failure;
        }
        return mergedFeed(std::move(videos), now, kLocalFeedVideos);
    };
}

}  // namespace playtube::app
