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
    std::size_t index = 0;
    std::size_t max = 0;
    yyjson_val* entry = nullptr;
    yyjson_arr_foreach(core::json::array(doc->root(), "seen"), index, max, entry) {
        const std::string id = core::json::textOf(entry);
        if (!id.empty() && id.size() <= kMaxIdBytes && seen_.size() < kMaxSeen) {
            seen_.push_back(id);
        }
    }
    known_ = true;
}

bool NewsTracker::isNew(const std::string& videoId) const {
    return std::find(seen_.begin(), seen_.end(), videoId) == seen_.end();
}

void NewsTracker::noteFeed(const std::vector<youtube::Video>& feed,
                           std::optional<std::vector<std::string>> youtubeNewChannels) {
    feed_ = feed;
    youtubeNewChannels_ = std::move(youtubeNewChannels);
    if (!known_) {  // the first run: what is there now is what the user has
        known_ = true;
        visitSubscriptions();
        return;
    }
    ++generation_;
}

void NewsTracker::forgetFeed() {
    feed_.clear();
    youtubeNewChannels_.reset();
    known_ = false;
    ++generation_;
}

bool NewsTracker::subscriptionsHaveNew() const {
    return std::any_of(feed_.begin(), feed_.end(), [this](const youtube::Video& v) { return isNew(v.id); });
}

bool NewsTracker::channelsHaveNew() const {
    if (youtubeNewChannels_) {
        return !youtubeNewChannels_->empty();
    }
    return subscriptionsHaveNew();
}

bool NewsTracker::channelHasNew(const std::string& channelId, const std::string& channelName) const {
    if (youtubeNewChannels_) {
        return !channelName.empty() && std::find(youtubeNewChannels_->begin(), youtubeNewChannels_->end(),
                                                 channelName) != youtubeNewChannels_->end();
    }
    return std::any_of(feed_.begin(), feed_.end(), [&](const youtube::Video& v) {
        const bool same = !channelId.empty() && !v.channelId.empty() ? v.channelId == channelId
                                                                     : !channelName.empty() && v.channelName == channelName;
        return same && isNew(v.id);
    });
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
    writer.end();
    if (!core::writeFileAtomic(file_, writer.str())) {
        PF_LOG_WARN("news: %s not saved", file_.c_str());
    }
}

}  // namespace playtube::app
