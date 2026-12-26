// Téléchargements: the videos kept on the console, the newest first, each with how far it got; ✕ plays a finished
// one, △ (or ✕ on one that is not finished) pauses, resumes or deletes it. Videos can be put in named groups: the
// tab shows the groups' cards first, then the videos in none; a group opens on its videos, and a search lists the
// downloads of every group whose title or channel holds what was typed.
#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "app/shell/cards.hpp"
#include "app/shell/chrome.hpp"
#include "app/shell/nav_bar.hpp"
#include "app/shell/screen.hpp"
#include "app/shell/screens.hpp"
#include "core/strings.hpp"
#include "core/utf.hpp"
#include "platform/text_input.hpp"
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

// "3 vidéos · 1,2 Go": what a group holds
std::string groupSummary(const std::vector<Download>& members) {
    long long bytes = 0;
    for (const Download& d : members) {
        bytes += d.bytes;
    }
    return ui::translator().plural("downloads.group.count", static_cast<long long>(members.size())) + kDot +
           sizeText(bytes);
}

class DownloadsScreen;

// a download as the player and the cards take a video (its picture is the screen's to give)
youtube::Video videoOf(const Download& d) {
    youtube::Video video;
    video.id = d.videoId;
    video.title = d.title;
    video.channelName = d.channelName;
    video.channelId = d.channelId;
    video.durationText = d.durationText;
    video.durationSeconds = d.durationSeconds;
    return video;
}

// A card of the grid: a download, or a group with its downloads (the newest first).
struct DownloadsItem {
    Download download;
    std::string group;  // a group's card: its name
    std::vector<Download> members;
};

// The cards of the grid: one per group, one per download.
class DownloadsSource : public ui::DataSource {
public:
    explicit DownloadsSource(DownloadsScreen& screen) : screen_(screen) {}
    int count() const override { return static_cast<int>(items.size()); }
    std::unique_ptr<ui::View> create() override;
    void bind(ui::View& view, int index) override;
    std::vector<DownloadsItem> items;

private:
    DownloadsScreen& screen_;
};

class DownloadsScreen : public ShellScreen {
public:
    // What the screen lists: the tab (groups, then the videos in none), a group's videos, or a search's results.
    enum class Mode { Tab, Group, Search };

    // `what`: the group's name, or the text searched
    explicit DownloadsScreen(AppSession& session, Mode mode = Mode::Tab, std::string what = {})
        : ShellScreen(session), mode_(mode), what_(std::move(what)) {
        column_ = add<ui::Box>(ui::Axis::Column);
        column_->width = ui::SizeSpec::fill();
        column_->height = ui::SizeSpec::fill();
        column_->padding = pagePadding();
        column_->padding.bottom = 0;
        column_->gap = ui::theme().spacingL;
        if (mode_ == Mode::Tab) {
            auto* bar = column_->add<NavBar>(session_, Tab::Downloads);
            setStart(bar->currentTab());
            bindTabKeys(*this, session_, Tab::Downloads);
        } else {
            const std::string title = ui::tr(mode_ == Mode::Group ? "downloads.group.title" : "downloads.search.results",
                                             {core::withoutEmoji(what_)});
            auto* heading = column_->add<ui::Label>(title, ui::FontStyle{56, ui::FontWeight::Bold});
            heading->width = ui::SizeSpec::fill();
            heading->maxLines = 1;
        }
        // on the tab the search, above the first card (Up from it, as the Subscriptions tab's buttons), then the
        // storage line
        auto* top = column_->add<ui::Box>(ui::Axis::Row);
        top->gap = ui::theme().spacingL;
        top->crossAlign = ui::CrossAlign::Center;
        if (mode_ == Mode::Tab) {
            searchButton_ = top->add<ui::Button>(ui::tr("downloads.search"), [this] { later([this] { search(); }); });
        }
        if (mode_ == Mode::Group) {  // shown while the group holds enough finished videos (refresh)
            playAll_ = top->add<ui::Button>(ui::tr("playlist.play_all"), [this] { later([this] { playAll(); }); });
            playAll_->visible = false;
            shuffle_ = top->add<ui::Button>(ui::tr("playlist.shuffle"), [this] { later([this] { shuffle(); }); });
            shuffle_->visible = false;
            top->rememberFocus = true;  // Up from the videos: Play all first, then the button last used
        }
        storage_ = top->add<ui::Label>("", ui::FontStyle{ui::theme().fontBody, ui::FontWeight::Regular});
        storage_->color = ui::theme().textSecondary;
        messages_ = column_->add<ui::Box>(ui::Axis::Column);
        grid_ = addVideoGrid(*column_);
        auto source = std::make_unique<DownloadsSource>(*this);
        source_ = source.get();
        grid_->setSource(std::move(source));
        refresh(true);
        // shown with the focus on the newest download (the tab is one press up)
        later([this] {
            if (!source_->items.empty()) {
                focusVideos();
            }
        });
        poll();
    }

    // back on this screen (a group's screen closed, a video watched): what changed meanwhile shows at once
    void onShow() override {
        ShellScreen::onShow();
        if (session_.downloads().generation() != generation_) {
            refresh(false);
        }
    }

    // ✕ on a group: its videos
    void openGroup(const std::string& group) {
        later([this, group] {
            if (ui::Application* app = ui::Application::current()) {
                app->push(std::make_unique<DownloadsScreen>(session_, Mode::Group, group));
            }
        });
    }

    // △ on a group: open, rename, search, delete (its videos stay)
    void groupChoices(const DownloadsItem& item) {
        ui::Application* app = ui::Application::current();
        if (app == nullptr) {
            return;
        }
        const std::string group = item.group;
        std::vector<std::pair<std::string, std::function<void()>>> buttons;
        buttons.emplace_back(ui::tr("downloads.group.open"), [this, group] { openGroup(group); });
        buttons.emplace_back(ui::tr("downloads.group.rename"), [this, group] { later([this, group] { renameGroup(group); }); });
        buttons.emplace_back(ui::tr("downloads.search"), [this] { later([this] { search(); }); });
        buttons.emplace_back(ui::tr("downloads.group.delete"),
                             [this, group] { later([this, group] { confirmDeleteGroup(group); }); });
        buttons.emplace_back(ui::tr("ui.cancel"), [] {});
        keepCardLook(*app);
        app->showModal(ui::makeDialog(core::withoutEmoji(group), groupSummary(item.members), std::move(buttons)),
                       app->focus().focused());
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

    // the group's finished videos in the order the page lists them
    std::vector<youtube::Video> finishedVideos() const {
        std::vector<youtube::Video> videos;
        for (const DownloadsItem& item : source_->items) {
            if (item.group.empty() && item.download.state == DownloadState::Done) {
                videos.push_back(videoOf(item.download));
            }
        }
        return videos;
    }

    // played from their files
    void playAll() { play(finishedVideos()); }

    void shuffle() { play(shuffled(finishedVideos(), session_.random)); }

    void play(std::vector<youtube::Video> videos) {
        if (!videos.empty()) {
            openQueue(session_, std::make_shared<const std::vector<youtube::Video>>(std::move(videos)), 0);
        }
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
        if (d.group.empty()) {
            buttons.emplace_back(ui::tr("downloads.group.add"), [this, id] { later([this, id] { chooseGroup(id, {}); }); });
        } else {
            const std::string group = d.group;
            buttons.emplace_back(ui::tr("downloads.group.move"),
                                 [this, id, group] { later([this, id, group] { chooseGroup(id, group); }); });
            buttons.emplace_back(ui::tr("downloads.group.remove"), [this, downloads, id] {
                if (downloads->setGroup(id, {})) {
                    toast(ui::tr("downloads.group.removed"));
                    refresh(false);
                }
            });
        }
        if (mode_ != Mode::Search) {
            buttons.emplace_back(ui::tr("downloads.search"), [this] { later([this] { search(); }); });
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
    // The groups a video can go to (not `current`, the one it is in), then "Nouveau groupe"; with no group to
    // offer, the keyboard at once.
    void chooseGroup(const std::string& id, const std::string& current) {
        ui::Application* app = ui::Application::current();
        if (app == nullptr) {
            return;
        }
        std::vector<std::string> groups;
        for (const std::string& group : session_.downloads().groups()) {
            if (group != current) {
                groups.push_back(group);
            }
        }
        if (groups.empty()) {
            newGroup(id);
            return;
        }
        std::vector<std::string> choices;
        for (const std::string& group : groups) {
            choices.push_back(core::withoutEmoji(group));
        }
        choices.push_back(ui::tr("downloads.group.new"));
        keepCardLook(*app);
        app->showModal(ui::makeChoiceDialog(ui::tr(current.empty() ? "downloads.group.add" : "downloads.group.move"),
                                            std::move(choices), 0,
                                            [this, id, groups](int index) {
                                                if (index >= 0 && static_cast<std::size_t>(index) < groups.size()) {
                                                    putInGroup(id, groups[static_cast<std::size_t>(index)]);
                                                } else if (static_cast<std::size_t>(index) == groups.size()) {
                                                    later([this, id] { newGroup(id); });
                                                }
                                            }),
                       app->focus().focused());
    }

    void putInGroup(const std::string& id, const std::string& group) {
        const std::string name = groupName(group);
        if (name.empty() || !session_.downloads().setGroup(id, name)) {
            return;
        }
        toast(ui::tr("downloads.group.added", {core::withoutEmoji(name)}));
        refresh(false);
    }

    // the keyboard for a group's name
    void askName(const std::string& initial, std::function<void(const std::string&)> named) {
        ui::Application* app = ui::Application::current();
        if (app == nullptr) {
            return;
        }
        platform::TextInputRequest request;
        request.title = ui::tr("downloads.group.name");
        request.initial = initial;
        request.maxLength = kMaxGroupName;
        app->requestText(request, [token = token_, named = std::move(named)](std::optional<std::string> text) {
            if (!token.cancelled() && text) {
                named(*text);
            }
        });
    }

    void newGroup(const std::string& id) {
        askName({}, [this, id](const std::string& name) { putInGroup(id, name); });
    }

    void renameGroup(const std::string& group) {
        askName(group, [this, group](const std::string& typed) {
            const std::string name = groupName(typed);
            if (name.empty() || name == group) {
                return;
            }
            if (!session_.downloads().renameGroup(group, name)) {
                toast(ui::tr("downloads.group.exists"));
                return;
            }
            refresh(false);
        });
    }

    void confirmDeleteGroup(const std::string& group) {
        ui::Application* app = ui::Application::current();
        if (app == nullptr) {
            return;
        }
        Downloads* downloads = &session_.downloads();
        keepCardLook(*app);
        app->showModal(ui::makeDialog(ui::tr("downloads.group.delete.title", {core::withoutEmoji(group)}),
                                      ui::tr("downloads.group.delete.text"),
                                      {{ui::tr("downloads.group.delete"),
                                        [this, downloads, group] {
                                            downloads->dissolveGroup(group);
                                            toast(ui::tr("downloads.group.deleted"));
                                            refresh(false);
                                        }},
                                       {ui::tr("ui.cancel"), [] {}}}),
                       app->focus().focused());
    }

    // the keyboard, then the downloads that match on a screen of their own
    void search() {
        ui::Application* app = ui::Application::current();
        if (app == nullptr) {
            return;
        }
        platform::TextInputRequest request;
        request.title = ui::tr("downloads.search");
        request.maxLength = 100;
        request.autoCapitalize = false;
        app->requestText(request, [this, token = token_](std::optional<std::string> text) {
            if (token.cancelled() || !text || core::trimmed(*text).empty()) {
                return;
            }
            const std::string query(core::trimmed(*text));
            later([this, query] {
                if (ui::Application* current = ui::Application::current()) {
                    current->push(std::make_unique<DownloadsScreen>(session_, Mode::Search, query));
                }
            });
        });
    }

    // the cards of this screen, as the downloads are now
    std::vector<DownloadsItem> items() const {
        const std::vector<Download> all = session_.downloads().list();
        std::vector<DownloadsItem> out;
        if (mode_ == Mode::Tab) {
            for (const std::string& group : session_.downloads().groups()) {
                DownloadsItem item;
                item.group = group;
                for (const Download& d : all) {
                    if (d.group == group) {
                        item.members.push_back(d);
                    }
                }
                out.push_back(std::move(item));
            }
        }
        for (const Download& d : all) {
            const bool listed = mode_ == Mode::Tab     ? d.group.empty()
                                : mode_ == Mode::Group ? d.group == what_
                                                       : matchesSearch(d, what_);
            if (listed) {
                DownloadsItem item;
                item.download = d;
                out.push_back(std::move(item));
            }
        }
        return out;
    }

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
        source_->items = items();
        const bool empty = source_->items.empty();
        // a group whose last video left it or was deleted, a search whose last result was: nothing to stay for
        if (empty && mode_ != Mode::Tab && hadItems_) {
            leave();
            return;
        }
        hadItems_ = !empty;
        if (searchButton_ != nullptr) {  // something to search
            if (empty) {
                moveFocusOff(searchButton_);
            }
            searchButton_->visible = !empty;
        }
        const bool wasEmpty = emptyShown_;
        if (empty && !emptyShown_) {
            moveFocusOff(grid_);
            addMessage(*messages_, ui::tr(mode_ == Mode::Search                ? "downloads.search.none"
                                          : session_.downloads().available() ? "downloads.empty"
                                                                             : "downloads.none"));
        } else if (!empty && emptyShown_) {
            moveFocusOff(messages_);
            messages_->clearChildren();
        }
        emptyShown_ = empty;
        if (playAll_ != nullptr) {
            const std::size_t finished = finishedVideos().size();
            playAll_->visible = finished >= 1;
            shuffle_->visible = finished >= 2;
        }
        refreshStorage();
        grid_->visible = !empty;
        grid_->reload();
        ui::Application* app = ui::Application::current();
        if (onGroupButton() && !app->focus().focused()->visible && !empty) {
            focusVideos();  // the button went while it had the focus
        }
        // the first download arrived while the tab was shown, or the focused card went: the grid. Not while the user
        // is in the tab bar (a download in progress changes the list all the time).
        const bool inBar = app != nullptr && start_ != nullptr && app->focus().focused() == start_;
        if (!first && !empty && (wasEmpty || !(inBar || onGroupButton()))) {
            focusVideos();
        }
        markDirty();
    }

    // the focus is on Play all or Shuffle
    bool onGroupButton() const {
        ui::Application* app = ui::Application::current();
        if (playAll_ == nullptr || app == nullptr) {
            return false;
        }
        ui::View* focused = app->focus().focused();
        return focused == playAll_ || focused == shuffle_;
    }

    // the videos take the focus from nothing, the tab's bar, or a group's button
    void focusVideos() {
        if (onGroupButton()) {
            ui::Application::current()->focus().focus(grid_);
        } else {
            focusContent(grid_);
        }
    }

    // closes this screen (a group that holds nothing any more, results all gone), once
    void leave() {
        if (leaving_) {
            return;
        }
        leaving_ = true;
        later([this] {
            ui::Application* app = ui::Application::current();
            if (app != nullptr && app->top() == this && !app->hasModal()) {
                app->pop();
            } else {
                leaving_ = false;  // under a dialog or another screen: at the next look
                generation_ = session_.downloads().generation() - 1;
            }
        });
    }

    // The tab: what the downloads take, and what is left on the console's disk (when the system tells it). A group:
    // what it holds. A search: nothing.
    void refreshStorage() {
        storage_->visible = mode_ != Mode::Search && session_.downloads().available();
        if (!storage_->visible) {
            return;
        }
        const std::vector<Download> all = session_.downloads().list();
        if (mode_ == Mode::Group) {
            std::vector<Download> members;
            for (const Download& d : all) {
                if (d.group == what_) {
                    members.push_back(d);
                }
            }
            storage_->setText(groupSummary(members));
            return;
        }
        long long taken = 0;
        for (const Download& d : all) {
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

    static constexpr int kMaxGroupName = 120;

    Mode mode_;
    std::string what_;
    bool leaving_ = false;
    bool hadItems_ = false;  // the last look found something to list
    ui::Box* column_ = nullptr;
    ui::Box* messages_ = nullptr;
    ui::Label* storage_ = nullptr;
    ui::Button* searchButton_ = nullptr;  // the tab only
    ui::Button* playAll_ = nullptr;       // a group's page only
    ui::Button* shuffle_ = nullptr;       // with it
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
    DownloadsScreen* screen = &screen_;
    const DownloadsItem& item = items[static_cast<std::size_t>(index)];
    if (!item.group.empty()) {
        std::vector<std::string> pictures;
        for (std::size_t i = 0; i < item.members.size() && i < 3; ++i) {
            pictures.push_back(screen_.thumbnailOf(item.members[i]));
        }
        card.showGroup(item.group, pictures, groupSummary(item.members));
        const DownloadsItem copy = item;
        card.onPress = [screen, copy] { screen->openGroup(copy.group); };
        card.onQueue = [screen, copy] { screen->groupChoices(copy); };
        card.onChannel = nullptr;
        return;
    }
    const Download& d = item.download;
    youtube::Video video = videoOf(d);
    video.thumbnail = screen_.thumbnailOf(d);
    card.show(video);
    card.setMeta(downloadStatus(d));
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
