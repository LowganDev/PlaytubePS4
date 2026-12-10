#include "app/shell/description_panel.hpp"

#include <memory>
#include <utility>
#include <vector>

#include "app/shell/chrome.hpp"
#include "core/utf.hpp"
#include "ui/bidi.hpp"
#include "ui/application.hpp"
#include "ui/i18n.hpp"
#include "ui/label.hpp"
#include "ui/scroll.hpp"
#include "ui/theme.hpp"

namespace playtube::app {

namespace {

constexpr float kPanelWidth = 760;
constexpr float kHintsRoom = 120;        // the button hints at the bottom stay clear of the last lines
constexpr std::size_t kPieceLines = 6;   // lines of the text scrolled at a time
constexpr std::size_t kPieceBytes = 600;
constexpr std::size_t kMaxPieces = 400;

// A few lines of the description: takes the focus so that ↑ / ↓ scroll the text, and shows nothing of it.
class TextPiece : public ui::Box {
public:
    explicit TextPiece(const std::string& text) : ui::Box(ui::Axis::Column) {
        focusable = true;
        drawsOwnFocus = true;
        width = ui::SizeSpec::fill();
        auto* label = add<ui::Label>(text, bodyText());
        label->width = ui::SizeSpec::fill();
        label->maxLines = 0;
    }
};

}  // namespace

std::vector<std::string> descriptionPieces(const std::string& text, std::size_t maxLines, std::size_t maxBytes) {
    std::vector<std::string> pieces;
    std::string piece;
    std::size_t lines = 0;
    const auto close = [&] {
        while (!piece.empty() && piece.back() == '\n') {
            piece.pop_back();
        }
        if (!piece.empty()) {
            pieces.push_back(std::move(piece));
        }
        piece.clear();
        lines = 0;
    };
    std::size_t at = 0;
    while (at <= text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) {
            end = text.size();
        }
        std::string line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        at = end + 1;
        if (piece.empty() && line.empty()) {
            continue;  // blank lines before a piece
        }
        if (!piece.empty() && (lines >= maxLines || piece.size() + line.size() > maxBytes)) {
            close();
            if (line.empty()) {
                continue;
            }
        }
        piece += line;
        piece += '\n';
        ++lines;
    }
    close();
    return pieces;
}

DescriptionPanel::DescriptionPanel(const VideoAbout& about) {
    name = "description";
    horizontal = ui::CrossAlign::End;
    vertical = ui::CrossAlign::Start;
    auto* card = add<ui::Box>(ui::Axis::Column);
    card->width = ui::SizeSpec::fixed(kPanelWidth);
    card->height = ui::SizeSpec::fill();
    card->background = ui::theme().surfaceRaised;  // opaque: the video plays on at the left
    card->padding = ui::Insets::all(ui::theme().spacingXl);
    card->padding.bottom = kHintsRoom;
    card->gap = ui::theme().spacingM;
    // focused when there is no text, so ◯ still closes the panel
    card->focusable = true;
    card->drawsOwnFocus = true;
    auto* heading = card->add<ui::Label>(ui::tr("player.description"), headingText());
    heading->width = ui::SizeSpec::fill();
    heading->color = ui::theme().textSecondary;
    auto* title = card->add<ui::Label>(core::withoutEmoji(about.title), ui::FontStyle{ui::theme().fontTitle, ui::FontWeight::SemiBold});
    title->width = ui::SizeSpec::fill();
    title->maxLines = 3;
    std::string stats;
    for (const std::string& part : {about.views, about.date}) {
        if (!part.empty()) {
            stats += (stats.empty() ? "" : " \xC2\xB7 ") + part;
        }
    }
    std::string meta = core::withoutEmoji(about.channel);
    // The views and the date read right to left in some languages: on a line of their own then, or a channel
    // named in Latin letters would part the count from its word.
    const bool apart = ui::hasRightToLeft(stats) != ui::hasRightToLeft(meta) && !meta.empty() && !stats.empty();
    if (!apart && !stats.empty()) {
        meta += (meta.empty() ? "" : " \xC2\xB7 ") + stats;
    }
    ui::Label* last = nullptr;
    for (const std::string& text : {meta, apart ? stats : std::string()}) {
        auto* line = card->add<ui::Label>(text, bodyText());
        line->width = ui::SizeSpec::fill();
        line->maxLines = 2;
        line->color = ui::theme().textSecondary;
        line->visible = !text.empty();
        last = line;
    }
    last->margin = {0, 0, ui::theme().spacingS, 0};

    const std::vector<std::string> pieces =
        descriptionPieces(core::withoutEmoji(about.description), kPieceLines, kPieceBytes);
    if (pieces.empty()) {
        auto* none = card->add<ui::Label>(ui::tr("player.description.none"), bodyText());
        none->width = ui::SizeSpec::fill();
        none->color = ui::theme().textSecondary;
    } else {
        auto* scroll = card->add<ui::VScroll>();
        scroll->policy = ui::VScroll::Policy::Nearest;
        scroll->nearestMargin = ui::theme().spacingL;
        scroll->width = ui::SizeSpec::fill();
        scroll->height = ui::SizeSpec::fill();
        scroll->clip = true;
        auto list = std::make_unique<ui::Box>(ui::Axis::Column);
        list->width = ui::SizeSpec::fill();
        list->gap = ui::theme().spacingM;
        ui::View* first = nullptr;
        for (std::size_t i = 0; i < pieces.size() && i < kMaxPieces; ++i) {
            ui::View* piece = list->add<TextPiece>(pieces[i]);
            first = first != nullptr ? first : piece;
        }
        scroll->setContent(std::move(list));
        remembered = first;
    }
    bind(platform::Action::Back, ui::tr("ui.back"), [] {
        if (ui::Application* app = ui::Application::current()) {
            app->closeModal();
        }
        return true;
    });
}

}  // namespace playtube::app
