// Téléchargements: the videos kept on the console, the newest first, each with how far it got; ✕ plays a finished
// one, △ (or ✕ on one that is not finished) pauses, resumes or deletes it.
#include <memory>
#include <string>
#include <vector>

#include "app/shell/cards.hpp"
#include "app/shell/chrome.hpp"
#include "app/shell/nav_bar.hpp"
#include "app/shell/screen.hpp"
#include "app/shell/screens.hpp"
#include "core/utf.hpp"
#include "ui/i18n.hpp"
#include "ui/list.hpp"
#include "ui/widgets.hpp"

namespace playtube::app {

namespace {

constexpr float kPollMs = 500;  // the progress shown follows the downloads this often

const char* const kDot = " \xC2\xB7 ";

// a number with one decimal in the language's mark ("2,1"), none from ten up ("286")
std::string decimal(double value) {
    if (value >= 10) {
        return std::to_string(static_cast<long long>(value + 0.5));
    }
    const long long tenths = static_cast<long long>(value * 10 + 0.5);
    return std::to_string(tenths / 10) + ui::tr("number.decimal") + std::to_string(tenths % 10);
}

// "286 Mo", "1,4 Go"
std::string sizeText(long long bytes) {
    if (bytes <= 0) {
        return ui::tr("downloads.mb", {"0"});
    }
    const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb >= 1024) {
        return ui::tr("downloads.gb", {decimal(mb / 1024.0)});
    }
    return ui::tr("downloads.mb", {decimal(mb)});
}

// What a download's card says under its channel: waiting, "43 % · 2,1 Mo/s", paused, failed, or its size.
std::string downloadStatus(const Download& d) {
    switch (d.state) {
    case DownloadState::Queued:
        return ui::tr("downloads.queued");
    case DownloadState::Downloading:
        if (d.total <= 0) {
            return d.bytes > 0 ? sizeText(d.bytes) : ui::tr("downloads.preparing");
        }
        if (d.bytesPerSecond > 0) {
            return ui::tr("downloads.progress", {std::to_string(d.percent())}) + kDot +
                   ui::tr("downloads.speed", {sizeText(static_cast<long long>(d.bytesPerSecond))});
        }
        return ui::tr("downloads.progress", {std::to_string(d.percent())});
    case DownloadState::Paused:
        return ui::tr("downloads.paused", {std::to_string(d.percent())});
    case DownloadState::Failed:
        return ui::tr(d.error == core::ErrorKind::Storage ? "downloads.no_space" : "downloads.failed");
    case DownloadState::Done:
        return d.height > 0 ? sizeText(d.bytes) + kDot + std::to_string(d.height) + "p" : sizeText(d.bytes);
    }
    return {};
}

class DownloadsScreen;

// The cards of the grid: one per download.
class DownloadsSource : public ui::DataSource {
public:
    explicit DownloadsSource(DownloadsScreen& screen) : screen_(screen) {}
    int count() const override { return static_cast<int>(items.size()); }
    std::unique_ptr<ui::View> create() override;
    void bind(ui::View& view, int index) override;
    std::vector<Download> items;

private:
    DownloadsScreen& screen_;
};

class DownloadsScreen : public ShellScreen {
public:
    explicit DownloadsScreen(AppSession& session) : ShellScreen(session) {
        column_ = add<ui::Box>(ui::Axis::Column);
        column_->width = ui::SizeSpec::fill();
        column_->height = ui::SizeSpec::fill();
        column_->padding = pagePadding();
        column_->padding.bottom = 0;
        column_->gap = ui::theme().spacingL;
        auto* bar = column_->add<NavBar>(session_, Tab::Downloads);
        setStart(bar->currentTab());
        bindTabKeys(*this, session_, Tab::Downloads);
        messages_ = column_->add<ui::Box>(ui::Axis::Column);
        storage_ = column_->add<ui::Label>("", ui::FontStyle{ui::theme().fontBody, ui::FontWeight::Regular});
        storage_->color = ui::theme().textSecondary;
        grid_ = addVideoGrid(*column_);
        auto source = std::make_unique<DownloadsSource>(*this);
        source_ = source.get();
        grid_->setSource(std::move(source));
        refresh(true);
        // shown with the focus on the newest download (the tab is one press up)
        later([this] {
            if (!source_->items.empty()) {
                focusContent(grid_);
            }
        });
        poll();
    }

    // ✕: a finished one plays, else its choices
    void press(const Download& d) {
        if (d.state == DownloadState::Done) {
            const std::string id = d.videoId;
            later([this, id] { openVideo(session_, id); });
            return;
        }
        choices(d);
    }

    // △: play, pause or resume, delete
    void choices(const Download& d) {
        ui::Application* app = ui::Application::current();
        if (app == nullptr) {
            return;
        }
        const std::string id = d.videoId;
        const std::string title = d.title;
        std::vector<std::pair<std::string, std::function<void()>>> buttons;
        Downloads* downloads = &session_.downloads();
        switch (d.state) {
        case DownloadState::Done:
            buttons.emplace_back(ui::tr("downloads.play"), [this, id] { later([this, id] { openVideo(session_, id); }); });
            break;
        case DownloadState::Queued:
        case DownloadState::Downloading:
            buttons.emplace_back(ui::tr("downloads.pause"), [downloads, id] { downloads->pause(id); });
            break;
        case DownloadState::Paused:
        case DownloadState::Failed:
            buttons.emplace_back(ui::tr("downloads.resume"), [downloads, id] { downloads->resume(id); });
            break;
        }
        const int deleteIndex = static_cast<int>(buttons.size());
        buttons.emplace_back(ui::tr("downloads.delete"), [this, id, title] { later([this, id, title] { confirmDelete(id, title); }); });
        buttons.emplace_back(ui::tr("ui.cancel"), [] {});
        keepCardLook(*app);
        app->showModal(ui::makeDialog(core::withoutEmoji(title), downloadStatus(d), std::move(buttons), deleteIndex),
                       app->focus().focused());
    }

    void confirmDelete(const std::string& id, const std::string& title) {
        ui::Application* app = ui::Application::current();
        if (app == nullptr) {
            return;
        }
        Downloads* downloads = &session_.downloads();
        keepCardLook(*app);
        app->showModal(ui::makeDialog(ui::tr("downloads.delete.title"), core::withoutEmoji(title),
                                      {{ui::tr("downloads.delete"),
                                        [this, downloads, id] {
                                            downloads->remove(id);
                                            toast(ui::tr("downloads.deleted"));
                                            refresh(false);
                                        }},
                                       {ui::tr("ui.cancel"), [] {}}},
                                      0),
                       app->focus().focused());
    }

    void openChannelOf(const Download& d) {
        if (!d.channelId.empty()) {
            const std::string channel = d.channelId;
            later([this, channel] { openChannel(session_, channel); });
        }
    }

    // where a download's picture is: its own file once fetched, else YouTube's
    std::string thumbnailOf(const Download& d) const {
        if (d.hasThumbnail && session_.downloads().available()) {
            return "file://" + session_.downloads().folder() + "/" + d.videoId + "/thumb.jpg";
        }
        return "https://i.ytimg.com/vi/" + d.videoId + "/hqdefault.jpg";
    }

private:
    // the card a dialog is opened from (it has the focus) keeps its focused look under the dialog
    static void keepCardLook(ui::Application& app) {
        if (auto* card = dynamic_cast<VideoCard*>(app.focus().focused())) {
            card->keepFocusLook();
        }
    }

    void toast(const std::string& text) {
        if (ui::Application* app = ui::Application::current()) {
            app->toast(text);
        }
    }

    // the list as the downloads are now; `first`: built for the first time
    void refresh(bool first) {
        generation_ = session_.downloads().generation();
        source_->items = session_.downloads().list();
        const bool empty = source_->items.empty();
        if (empty && !emptyShown_) {
            moveFocusOff(grid_);
            addMessage(*messages_, ui::tr(session_.downloads().available() ? "downloads.empty" : "downloads.none"));
        } else if (!empty && emptyShown_) {
            moveFocusOff(messages_);
            messages_->clearChildren();
        }
        emptyShown_ = empty;
        refreshStorage();
        grid_->visible = !empty;
        grid_->reload();
        if (!first && !empty) {
            focusContent(grid_);  // the first download arrived while the tab was shown
        }
        markDirty();
    }

    // what the downloads take, and what is left on the console's disk (when the system tells it)
    void refreshStorage() {
        storage_->visible = session_.downloads().available();
        if (!storage_->visible) {
            return;
        }
        long long taken = 0;
        for (const Download& d : source_->items) {
            taken += d.bytes;
        }
        const long long free = session_.downloads().freeSpace ? session_.downloads().freeSpace() : 0;
        storage_->setText(free > 0 ? ui::tr("downloads.storage", {sizeText(taken), sizeText(free)})
                                   : ui::tr("downloads.storage_taken", {sizeText(taken)}));
    }

    void poll() {
        after(kPollMs, [this] {
            if (session_.downloads().generation() != generation_) {
                refresh(false);
            }
            poll();
        });
    }

    ui::Box* column_ = nullptr;
    ui::Box* messages_ = nullptr;
    ui::Label* storage_ = nullptr;
    ui::Grid* grid_ = nullptr;
    DownloadsSource* source_ = nullptr;
    unsigned generation_ = 0;
    bool emptyShown_ = false;
};

std::unique_ptr<ui::View> DownloadsSource::create() {
    return std::make_unique<VideoCard>(true, false, ui::tr("downloads.options"));
}

void DownloadsSource::bind(ui::View& view, int index) {
    auto& card = static_cast<VideoCard&>(view);
    const Download& d = items[static_cast<std::size_t>(index)];
    youtube::Video video;
    video.id = d.videoId;
    video.title = d.title;
    video.channelName = d.channelName;
    video.channelId = d.channelId;
    video.durationText = d.durationText;
    video.durationSeconds = d.durationSeconds;
    video.thumbnail = screen_.thumbnailOf(d);
    card.show(video);
    card.setMeta(downloadStatus(d));
    DownloadsScreen* screen = &screen_;
    const Download copy = d;
    card.onPress = [screen, copy] { screen->press(copy); };
    card.onQueue = [screen, copy] { screen->choices(copy); };
    card.onChannel = [screen, copy] { screen->openChannelOf(copy); };
}

}  // namespace

std::string downloadEndedText(const Download& d) {
    const char* text = d.state == DownloadState::Done        ? "downloads.finished"
                       : d.error == core::ErrorKind::Storage ? "downloads.no_space_toast"
                                                             : "downloads.failed_toast";
    return ui::tr(text, {core::withoutEmoji(d.title)});
}

std::unique_ptr<ui::Screen> makeDownloads(AppSession& session) { return std::make_unique<DownloadsScreen>(session); }

}  // namespace playtube::app
