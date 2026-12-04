#include "youtube/feed.hpp"

#include <string>

#include "core/utf.hpp"

namespace playtube::youtube {

namespace {

constexpr std::size_t kMaxText = 300;

// the text between <tag…> and </tag> in `in`, from `from` on; npos-safe: "" when there is none
std::string_view element(std::string_view in, std::string_view tag, std::size_t from = 0) {
    const std::string open = "<" + std::string(tag);
    std::size_t at = from;
    while ((at = in.find(open, at)) != std::string_view::npos) {
        const std::size_t after = at + open.size();
        if (after < in.size() && (in[after] == '>' || in[after] == ' ')) {
            const std::size_t begin = in.find('>', after);
            if (begin == std::string_view::npos || in[begin - 1] == '/') {
                return {};
            }
            const std::size_t end = in.find("</" + std::string(tag) + ">", begin);
            return end == std::string_view::npos ? std::string_view() : in.substr(begin + 1, end - begin - 1);
        }
        at = after;
    }
    return {};
}

void appendUtf8(std::string& out, unsigned long code) {
    if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
        return;
    }
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

// XML text as plain text: the five named entities and the numeric ones; cut at kMaxText bytes, on a character
std::string text(std::string_view raw) {
    std::string out;
    for (std::size_t i = 0; i < raw.size() && out.size() < kMaxText; ++i) {
        if (raw[i] != '&') {
            out += raw[i];
            continue;
        }
        const std::size_t end = raw.find(';', i);
        if (end == std::string_view::npos || end - i > 10) {
            out += '&';
            continue;
        }
        const std::string_view name = raw.substr(i + 1, end - i - 1);
        if (name == "amp") {
            out += '&';
        } else if (name == "lt") {
            out += '<';
        } else if (name == "gt") {
            out += '>';
        } else if (name == "quot") {
            out += '"';
        } else if (name == "apos") {
            out += '\'';
        } else if (name.size() > 1 && name[0] == '#') {
            unsigned long code = 0;
            const bool hex = name[1] == 'x' || name[1] == 'X';
            bool valid = name.size() > (hex ? 2u : 1u);
            for (std::size_t k = hex ? 2 : 1; k < name.size() && valid; ++k) {
                const char c = name[k];
                const int digit = c >= '0' && c <= '9' ? c - '0'
                                  : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10
                                  : hex && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                valid = digit >= 0 && code < 0x200000;
                code = code * (hex ? 16 : 10) + static_cast<unsigned long>(digit < 0 ? 0 : digit);
            }
            if (valid) {
                appendUtf8(out, code);
            }
        } else {
            out += '&';
            continue;
        }
        i = end;
    }
    out = core::cleanUtf8(out, kMaxText);  // whole characters, and nothing that is not UTF-8
    return out;
}

bool plainId(std::string_view id, std::size_t min, std::size_t max) {
    if (id.size() < min || id.size() > max) {
        return false;
    }
    for (const char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

int digits(std::string_view text, std::size_t at, std::size_t count) {
    if (at + count > text.size()) {
        return -1;
    }
    int value = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const char c = text[at + i];
        if (c < '0' || c > '9') {
            return -1;
        }
        value = value * 10 + (c - '0');
    }
    return value;
}

}  // namespace

std::int64_t parseFeedTime(std::string_view t) {
    // YYYY-MM-DDThh:mm:ss, then Z or ±hh:mm
    const int year = digits(t, 0, 4);
    const int month = digits(t, 5, 2);
    const int day = digits(t, 8, 2);
    const int hour = digits(t, 11, 2);
    const int minute = digits(t, 14, 2);
    const int second = digits(t, 17, 2);
    if (year < 1970 || year > 9999 || month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 ||
        minute < 0 || minute > 59 || second < 0 || second > 60 || t.size() < 20 || t[4] != '-' || t[7] != '-' ||
        t[10] != 'T' || t[13] != ':' || t[16] != ':') {
        return 0;
    }
    // days since 1970-01-01 (the civil calendar, as in H. Hinnant's days_from_civil)
    const std::int64_t y = month <= 2 ? year - 1 : year;
    const std::int64_t era = y / 400;
    const std::int64_t yoe = y - era * 400;
    const std::int64_t doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const std::int64_t days = era * 146097 + doe - 719468;
    std::int64_t seconds = days * 86400 + hour * 3600 + minute * 60 + second;
    if (t[19] == '+' || t[19] == '-') {
        const int offsetHours = digits(t, 20, 2);
        const int offsetMinutes = digits(t, 23, 2);
        if (offsetHours < 0 || offsetHours > 14 || offsetMinutes < 0 || offsetMinutes > 59) {
            return 0;
        }
        const std::int64_t offset = offsetHours * 3600 + offsetMinutes * 60;
        seconds += t[19] == '+' ? -offset : offset;
    } else if (t[19] != 'Z') {
        return 0;
    }
    return seconds < 0 ? 0 : seconds;
}

core::Result<std::vector<FeedVideo>> parseChannelFeed(std::string_view in) {
    if (in.find("<feed") == std::string_view::npos) {
        return core::makeError(core::ErrorKind::BadResponse, "channel feed: not a feed");
    }
    std::vector<FeedVideo> videos;
    std::size_t at = 0;
    while (videos.size() < kMaxFeedVideos && (at = in.find("<entry>", at)) != std::string_view::npos) {
        const std::size_t end = in.find("</entry>", at);
        if (end == std::string_view::npos) {
            break;  // cut short: what came before stands
        }
        const std::string_view entry = in.substr(at, end - at);
        at = end + 8;
        const std::string_view id = element(entry, "yt:videoId");
        if (!plainId(id, 6, 20)) {
            continue;
        }
        FeedVideo found;
        found.video.id = std::string(id);
        found.video.title = text(element(entry, "title"));
        found.video.channelName = text(element(element(entry, "author"), "name"));
        const std::string_view channel = element(entry, "yt:channelId");
        if (plainId(channel, 10, 40)) {
            found.video.channelId = std::string(channel);
        }
        // the picture by the id (the feed's own address is the same file on another of YouTube's hosts)
        found.video.thumbnail = "https://i.ytimg.com/vi/" + found.video.id + "/hqdefault.jpg";
        found.published = parseFeedTime(element(entry, "published"));
        videos.push_back(std::move(found));
    }
    return videos;
}

}  // namespace playtube::youtube
