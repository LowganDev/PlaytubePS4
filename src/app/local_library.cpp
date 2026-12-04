#include "app/local_library.hpp"

#include <algorithm>
#include <utility>

#include "core/file_io.hpp"
#include "core/json.hpp"
#include "core/utf.hpp"

namespace playtube::app {

namespace {

constexpr std::size_t kMaxFileBytes = 1024 * 1024;
constexpr std::size_t kMaxId = 64;
constexpr std::size_t kMaxText = 300;
constexpr std::size_t kMaxUrl = 1024;

bool plainId(const std::string& id) {
    if (id.empty() || id.size() > kMaxId) {
        return false;
    }
    for (const char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

// valid UTF-8 of at most `max` bytes (a text that is not would keep the whole file from being written)
std::string bounded(const std::string& text, std::size_t max) { return core::cleanUtf8(text, max); }

// a picture's address is kept only when it is an https one
std::string picture(const std::string& url) {
    return url.size() <= kMaxUrl && url.rfind("https://", 0) == 0 ? url : std::string();
}

}  // namespace

LocalLibrary::LocalLibrary(std::string path) : path_(std::move(path)) {
    std::string text;
    if (path_.empty() || core::readSmallFile(path_, kMaxFileBytes, text) != core::ReadStatus::Ok) {
        return;
    }
    const auto doc = core::json::Document::parse(text);
    if (!doc) {
        return;
    }
    std::size_t index = 0;
    std::size_t max = 0;
    yyjson_val* entry = nullptr;
    const bool offered = core::json::boolean(doc->root(), "offered", false);
    yyjson_arr_foreach(core::json::array(doc->root(), "channels"), index, max, entry) {
        LocalChannel channel{core::json::string(entry, "id"), bounded(core::json::string(entry, "name"), kMaxText),
                             picture(core::json::string(entry, "avatar"))};
        if (plainId(channel.id) && !follows(channel.id) && channels_.size() < kMaxChannels) {
            channels_.push_back(std::move(channel));
        }
    }
    yyjson_arr_foreach(core::json::array(doc->root(), "watched"), index, max, entry) {
        LocalWatch watch;
        watch.video.id = core::json::string(entry, "id");
        watch.video.title = bounded(core::json::string(entry, "title"), kMaxText);
        watch.video.channelName = bounded(core::json::string(entry, "channel"), kMaxText);
        const std::string channelId = core::json::string(entry, "channelId");
        watch.video.channelId = plainId(channelId) ? channelId : std::string();
        watch.video.thumbnail = picture(core::json::string(entry, "thumbnail"));
        watch.video.durationText = bounded(core::json::string(entry, "duration"), 16);
        const std::int64_t seconds = core::json::integer(entry, "seconds", 0);
        watch.video.durationSeconds = seconds > 0 && seconds < 1000000 ? static_cast<int>(seconds) : 0;
        watch.video.isShort = core::json::boolean(entry, "short", false);
        watch.watched = std::max<std::int64_t>(0, core::json::integer(entry, "watched", 0));
        const bool known = std::any_of(watched_.begin(), watched_.end(),
                                       [&watch](const LocalWatch& other) { return other.video.id == watch.video.id; });
        if (plainId(watch.video.id) && !known && watched_.size() < kMaxWatched) {
            watched_.push_back(std::move(watch));
        }
    }
    offered_ = offered;
}

bool LocalLibrary::follows(const std::string& channelId) const {
    return std::any_of(channels_.begin(), channels_.end(),
                       [&channelId](const LocalChannel& channel) { return channel.id == channelId; });
}

bool LocalLibrary::follow(const LocalChannel& channel) {
    if (!plainId(channel.id)) {
        return false;
    }
    LocalChannel kept{channel.id, bounded(channel.name, kMaxText), picture(channel.avatar)};
    for (LocalChannel& known : channels_) {
        if (known.id == kept.id) {
            if (!kept.name.empty() && known.name != kept.name) {
                known.name = kept.name;
                dirty_ = true;
            }
            if (!kept.avatar.empty() && known.avatar != kept.avatar) {
                known.avatar = kept.avatar;
                dirty_ = true;
            }
            return true;
        }
    }
    if (channels_.size() >= kMaxChannels) {
        return false;
    }
    channels_.insert(channels_.begin(), std::move(kept));
    offered_ = false;
    dirty_ = true;
    return true;
}

void LocalLibrary::setOffered() {
    dirty_ = dirty_ || !offered_;
    offered_ = true;
}

void LocalLibrary::unfollow(const std::string& channelId) {
    const auto before = channels_.size();
    channels_.erase(std::remove_if(channels_.begin(), channels_.end(),
                                   [&channelId](const LocalChannel& channel) { return channel.id == channelId; }),
                    channels_.end());
    dirty_ = dirty_ || channels_.size() != before;
}

void LocalLibrary::forgetWatched(const std::string& videoId) {
    for (auto it = watched_.begin(); it != watched_.end(); ++it) {
        if (it->video.id == videoId) {
            watched_.erase(it);
            dirty_ = true;
            return;
        }
    }
}

void LocalLibrary::addWatched(const youtube::Video& video, std::int64_t now) {
    if (!plainId(video.id) || video.playlist || video.isChannel) {
        return;
    }
    LocalWatch watch;
    for (auto it = watched_.begin(); it != watched_.end(); ++it) {
        if (it->video.id == video.id) {  // what was known of it stays where the new card says nothing
            watch = std::move(*it);
            watched_.erase(it);
            break;
        }
    }
    watch.video.id = video.id;
    if (!video.title.empty()) {
        watch.video.title = bounded(video.title, kMaxText);
    }
    if (!video.channelName.empty()) {
        watch.video.channelName = bounded(video.channelName, kMaxText);
    }
    if (plainId(video.channelId)) {
        watch.video.channelId = video.channelId;
    }
    if (!picture(video.thumbnail).empty()) {
        watch.video.thumbnail = video.thumbnail;
    }
    if (video.durationSeconds > 0) {
        watch.video.durationSeconds = video.durationSeconds;
        watch.video.durationText = bounded(video.durationText, 16);
    }
    watch.video.isShort = video.isShort;
    watch.watched = now;
    watched_.insert(watched_.begin(), std::move(watch));
    if (watched_.size() > kMaxWatched) {
        watched_.resize(kMaxWatched);
    }
    dirty_ = true;
}

void LocalLibrary::clearWatched() {
    dirty_ = dirty_ || !watched_.empty();
    watched_.clear();
}

bool LocalLibrary::save() {
    if (!dirty_ || path_.empty()) {
        return true;
    }
    core::json::Writer writer;
    writer.object();
    writer.key("version").value(1);
    writer.key("offered").value(offered_);
    writer.key("channels").array();
    for (const LocalChannel& channel : channels_) {
        writer.object();
        writer.key("id").value(channel.id);
        writer.key("name").value(channel.name);
        writer.key("avatar").value(channel.avatar);
        writer.end();
    }
    writer.end();
    writer.key("watched").array();
    for (const LocalWatch& watch : watched_) {
        writer.object();
        writer.key("id").value(watch.video.id);
        writer.key("title").value(watch.video.title);
        writer.key("channel").value(watch.video.channelName);
        writer.key("channelId").value(watch.video.channelId);
        writer.key("thumbnail").value(watch.video.thumbnail);
        writer.key("duration").value(watch.video.durationText);
        writer.key("seconds").value(static_cast<std::int64_t>(watch.video.durationSeconds));
        writer.key("short").value(watch.video.isShort);
        writer.key("watched").value(watch.watched);
        writer.end();
    }
    writer.end();
    writer.end();
    const std::string text = writer.str();
    if (text.size() < 16) {  // "{}": the document could not be written out (a text that is not UTF-8): the file
        return false;        // on the console is kept as it is
    }
    dirty_ = !core::writeFileAtomic(path_, text);
    return !dirty_;
}

}  // namespace playtube::app
