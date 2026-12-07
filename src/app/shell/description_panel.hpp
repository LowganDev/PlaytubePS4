#pragma once

#include <string>
#include <vector>

#include "ui/box.hpp"

namespace playtube::app {

// What a video's description panel shows.
struct VideoAbout {
    std::string title;
    std::string channel;
    std::string views;        // "1 827 626 229 vues", as YouTube writes it; may be empty
    std::string date;         // "19 août 2026"; may be empty
    std::string description;  // the uploader's text; empty: the panel says there is none
};

// The description of a video in a panel on the right, over the playing video (shown as a modal): its title, its
// channel, the views and the date, then the uploader's text. ↑ / ↓ scroll the text, a few lines at a time; ◯ closes
// the panel.
class DescriptionPanel : public ui::Stack {
public:
    explicit DescriptionPanel(const VideoAbout& about);
};

// The text in pieces of a few lines each, cut at line ends (a line longer than `maxBytes` alone in its piece):
// what the panel scrolls by. No piece is empty; blank lines between two pieces are dropped.
std::vector<std::string> descriptionPieces(const std::string& text, std::size_t maxLines, std::size_t maxBytes);

}  // namespace playtube::app
