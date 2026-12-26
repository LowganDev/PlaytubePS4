#include "app/news.hpp"

#include <algorithm>
#include <utility>

#include "core/file_io.hpp"
#include "core/json.hpp"
#include "core/log.hpp"

namespace playtube::app {

namespace {

constexpr std::size_t kMaxFileBytes = 64 * 1024;
constexpr std::size_t kMaxIdBytes = 64;

bool sameChannel(const youtube::Video& v, const std::string& channelId, const std::string& channelName) {
    return !channelId.empty() && !v.channelId.empty() ? v.channelId == channelId
                                                      : !channelName.empty() && v.channelName == channelName;
}

bool contains(const std::vector<std::string>& list, const std::string& id) {
    return std::find(list.begin(), list.end(), id) != list.end();
}

// The sane ids of a JSON array.
std::vector<std::string> readIds(yyjson_val* array) {
    std::vector<std::string> ids;
    std::size_t index = 0;
    std::size_t max = 0;
    yyjson_val* entry = nullptr;
    yyjson_arr_foreach(array, index, max, entry) {
        const std::string id = core::json::textOf(entry);
        if (!id.empty() && id.size() <= kMaxIdBytes && ids.size() < NewsTracker::kMaxSeen) {
            ids.push_back(id);
        }
    }
    return ids;
}

}  // namespace

NewsTracker::NewsTracker(std::string file) : file_(std::move(file)) {
    std::string text;
    if (file_.empty() || core::readSmallFile(file_, kMaxFileBytes, text) != core::ReadStatus::Ok) {
        return;
    }
    const auto doc = core::json::Document::parse(text);
    if (!doc) {
        return;  // damaged: as a first run
    }
    seen_ = readIds(core::json::array(doc->root(), "seen"));
    if (yyjson_val* channelSeen = core::json::array(doc->root(), "channelSeen")) {
        channelSeen_ = readIds(channelSeen);
        channelsPending_ = false;
    }
    known_ = true;
}

bool NewsTracker::isNew(const std::string& videoId) const {
    return !contains(seen_, videoId);
}

bool NewsTracker::isNewForChannel(const std::string& videoId) const {
    return !contains(channelSeen_, videoId);
}

void NewsTracker::noteFeed(const std::vector<youtube::Video>& feed) {
    feed_ = feed;
    if (!known_) {  // the first run: what is there now is what the user has
        known_ = true;
        channelsPending_ = true;
        visitSubscriptions();  // adopts the channels' too, and saves
        return;
    }
    if (channelsPending_) {  // a file of 1.7: no dot for what was already there
        adoptChannelSeen();
        ++generation_;
        save();
        return;
    }
    ++generation_;
}

void NewsTracker::adoptChannelSeen() {
    if (!channelsPending_) {
        return;
    }
    channelSeen_.clear();
    for (const youtube::Video& v : feed_) {
        if (!v.id.empty() && !contains(channelSeen_, v.id)) {
            channelSeen_.push_back(v.id);
        }
    }
    channelSeen_.resize(std::min(channelSeen_.size(), kMaxSeen));
    channelsPending_ = false;
}

void NewsTracker::forgetFeed() {
    feed_.clear();
    known_ = false;
    ++generation_;
}

bool NewsTracker::subscriptionsHaveNew() const {
    return std::any_of(feed_.begin(), feed_.end(), [this](const youtube::Video& v) { return isNew(v.id); });
}

bool NewsTracker::channelHasNew(const std::string& channelId, const std::string& channelName) const {
    return std::any_of(feed_.begin(), feed_.end(), [&](const youtube::Video& v) {
        return sameChannel(v, channelId, channelName) && isNewForChannel(v.id);
    });
}

void NewsTracker::opened(const std::string& videoId) {
    if (videoId.empty()) {
        return;
    }
    openedNow_.insert(videoId);
    if (isNew(videoId)) {
        seen_.insert(seen_.begin(), videoId);
        seen_.resize(std::min(seen_.size(), kMaxSeen));
    }
    ++generation_;
    if (known_) {  // before the first feed, a file would make that feed read as all new; it saves this one with it
        save();
    }
}

void NewsTracker::channelOpened(const std::string& channelId, const std::string& channelName) {
    seenForChannels([&](const youtube::Video& v) { return sameChannel(v, channelId, channelName); });
}

void NewsTracker::markChannelsSeen() {
    seenForChannels([](const youtube::Video&) { return true; });
}

void NewsTracker::seenForChannels(const std::function<bool(const youtube::Video&)>& which) {
    if (feed_.empty()) {  // nothing noted yet: a 1.7 profile's first feed is still to adopt
        return;
    }
    std::vector<std::string> seen;
    for (const youtube::Video& v : feed_) {
        if (!v.id.empty() && which(v) && !contains(seen, v.id)) {
            seen.push_back(v.id);
        }
    }
    for (const std::string& id : channelSeen_) {  // the older ones after, as long as there is room
        if (!contains(seen, id)) {
            seen.push_back(id);
        }
    }
    seen.resize(std::min(seen.size(), kMaxSeen));
    channelSeen_ = std::move(seen);
    channelsPending_ = false;  // a choice was made: no more adopting
    ++generation_;
    save();
}

std::set<std::string> NewsTracker::visitSubscriptions() {
    std::set<std::string> fresh;
    std::vector<std::string> seen;
    for (const youtube::Video& v : feed_) {
        if (v.id.empty()) {
            continue;
        }
        if (isNew(v.id)) {
            fresh.insert(v.id);
        }
        if (std::find(seen.begin(), seen.end(), v.id) == seen.end()) {
            seen.push_back(v.id);
        }
    }
    for (const std::string& id : seen_) {  // the older ones after, as long as there is room
        if (seen.size() >= kMaxSeen) {
            break;
        }
        if (std::find(seen.begin(), seen.end(), id) == seen.end()) {
            seen.push_back(id);
        }
    }
    seen.resize(std::min(seen.size(), kMaxSeen));
    seen_ = std::move(seen);
    adoptChannelSeen();
    ++generation_;
    save();
    return fresh;
}

void NewsTracker::save() const {
    if (file_.empty()) {
        return;
    }
    core::json::Writer writer;
    writer.object();
    writer.key("version").value(1);
    writer.key("seen").array();
    for (const std::string& id : seen_) {
        writer.value(id);
    }
    writer.end();
    if (!channelsPending_) {  // pending: no key, so a restart still adopts the first feed
        writer.key("channelSeen").array();
        for (const std::string& id : channelSeen_) {
            writer.value(id);
        }
        writer.end();
    }
    writer.end();
    if (!core::writeFileAtomic(file_, writer.str())) {
        PF_LOG_WARN("news: %s not saved", file_.c_str());
    }
}

}  // namespace playtube::app
