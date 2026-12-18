#include "app/app.hpp"

#include <GLES2/gl2.h>
#include <nanovg.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "app/gallery.hpp"
#include "app/profiles.hpp"
#include "app/settings.hpp"
#include "app/shell/cards.hpp"
#include "app/shell/crash_dialog.hpp"
#include "app/shell/nav_bar.hpp"
#include "app/shell/screens.hpp"
#include "app/shell/screensaver.hpp"
#include "player/webp.hpp"
#include "app/shell/session.hpp"
#include "app/update.hpp"
#include "core/boot_trace.hpp"
#include "core/data_dir.hpp"
#include "core/file_io.hpp"
#include "core/task.hpp"
#include "core/version.hpp"
#include "net/http.hpp"
#include "platform/platform.hpp"
#include "platform/text_input.hpp"
#include "render/canvas.hpp"
#include "render/composite.hpp"
#include "render/nvg_sw.hpp"
#include "render/raster.hpp"
#include "ui/application.hpp"
#include "ui/halo.hpp"
#include "ui/i18n.hpp"
#include "ui/images.hpp"
#include "ui/nvg_backend.hpp"

#ifdef PLAYTUBE_TESTING
#include <fstream>
#include <sstream>

#include "testing/image.hpp"
#include "testing/script.hpp"
#endif

namespace playtube::app {

namespace {

constexpr float kLogicalWidth = 1920.0f;
constexpr double kSlowFrameMs = 20.0;  // software frames slower than this are logged with their raster counts

double millisecondsSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// Frame times, logged every 300 frames (and at the end of a bench): how many frames were drawn and how long the
// CPU drawing and the presentation took.
class FrameStats {
public:
    void add(bool drawn, double rasterMs, double presentMs, double updateMs) {
        ++frames_;
        update_.push_back(updateMs);
        const auto now = std::chrono::steady_clock::now();
        if (drawn) {
            raster_.push_back(rasterMs);
            // the time between two drawn frames of one stretch of drawing (a pause of the UI is not counted)
            if (lastDrawn_) {
                const double gap = std::chrono::duration<double, std::milli>(now - *lastDrawn_).count();
                if (gap < 200) {
                    gaps_.push_back(gap);
                }
            }
            lastDrawn_ = now;
        }
        present_.push_back(presentMs);
    }
    bool due() const { return frames_ >= 300; }
    void log(const char* label) {
        const auto slots = [this](double from, double to) {
            return static_cast<int>(std::count_if(gaps_.begin(), gaps_.end(),
                                                  [from, to](double gap) { return gap >= from && gap < to; }));
        };
        PF_LOG_INFO("%s: drawn %d/%d, raster median %.1f ms max %.1f ms, present median %.1f ms, update max %.1f "
                    "ms; between drawn frames median %.1f ms (one slot %d, two %d, three or more %d)",
                    label, static_cast<int>(raster_.size()), frames_, median(raster_), maximum(raster_),
                    median(present_), maximum(update_), median(gaps_), slots(0, 25), slots(25, 42), slots(42, 1e9));
        update_.clear();
        frames_ = 0;
        raster_.clear();
        present_.clear();
        gaps_.clear();
    }

private:
    static double median(std::vector<double> values) {
        std::sort(values.begin(), values.end());
        return values.empty() ? 0.0 : values[values.size() / 2];
    }
    static double maximum(const std::vector<double>& values) {
        return values.empty() ? 0.0 : *std::max_element(values.begin(), values.end());
    }
    int frames_ = 0;
    std::vector<double> raster_;
    std::vector<double> present_;
    std::vector<double> gaps_;
    std::vector<double> update_;
    std::optional<std::chrono::steady_clock::time_point> lastDrawn_;
};
#ifdef PLAYTUBE_TESTING
constexpr float kFrameMs = 1000.0f / 60.0f;  // fixed clock of test mode
#endif

#ifdef PLAYTUBE_TESTING
// Plays a UI test script: frame-counted waits, injected actions and text, screenshots after drawing.
class TestDriver {
public:
    bool load(const std::string& path, const std::string& output) {
        std::ifstream in(path);
        std::stringstream text;
        text << in.rdbuf();
        if (!in) {
            PF_LOG_ERROR("cannot read the test script %s", path.c_str());
            return false;
        }
        script_ = testing::parseScript(text.str());
        if (!script_.ok()) {
            PF_LOG_ERROR("%s:%d: %s", path.c_str(), script_.errorLine, script_.error.c_str());
            return false;
        }
        output_ = output;
        return true;
    }

    void beginFrame(int frame, std::vector<platform::Event>& injected) {
        if (pendingUp_) {
            injected.push_back(platform::actionEvent(platform::Event::Type::ActionUp, *pendingUp_));
            pendingUp_.reset();
        }
        while (frame >= waitUntil_ && next_ < script_.steps.size() && capture_.empty() && !quit_) {
            const testing::Step& step = script_.steps[next_++];
            switch (step.kind) {
            case testing::Step::Kind::Wait:
                waitUntil_ = frame + step.frames;
                break;
            case testing::Step::Kind::Press:
                injected.push_back(platform::actionEvent(platform::Event::Type::ActionDown, step.action));
                pendingUp_ = step.action;
                waitUntil_ = frame + 1;
                break;
            case testing::Step::Kind::Down:
            case testing::Step::Kind::Up:
                injected.push_back(platform::actionEvent(step.kind == testing::Step::Kind::Down
                                                             ? platform::Event::Type::ActionDown
                                                             : platform::Event::Type::ActionUp,
                                                         step.action));
                waitUntil_ = frame + 1;
                break;
            case testing::Step::Kind::Type: {
                platform::Event text;
                text.type = platform::Event::Type::Text;
                text.text = step.name;
                injected.push_back(text);
                waitUntil_ = frame + 1;
                break;
            }
            case testing::Step::Kind::Screenshot:
                capture_ = step.name;
                break;
            case testing::Step::Kind::Quit:
                quit_ = true;
                break;
            }
        }
        if (next_ >= script_.steps.size() && frame >= waitUntil_ && capture_.empty()) {
            quit_ = true;
        }
    }

    bool endFrame(int width, int height, const std::function<std::vector<std::uint8_t>()>& pixels) {
        if (capture_.empty()) {
            return true;
        }
        testing::Image image;
        image.width = width;
        image.height = height;
        image.rgba = pixels();
        const std::string path = output_ + "/" + capture_ + ".png";
        capture_.clear();
        if (!testing::writePng(path, image)) {
            PF_LOG_ERROR("cannot write %s", path.c_str());
            return false;
        }
        PF_LOG_INFO("screenshot %s", path.c_str());
        return true;
    }

    bool quit() const { return quit_; }

private:
    testing::Script script_;
    std::string output_;
    std::size_t next_ = 0;
    int waitUntil_ = 0;
    std::optional<platform::Action> pendingUp_;
    std::string capture_;
    bool quit_ = false;
};
#endif

std::unique_ptr<ui::Screen> firstScreen(const std::string& name, AppSession& session) {
    if (name == "gallery") {
        return makeGallery();
    }
    if (name != "shell") {
        PF_LOG_WARN("unknown screen %s, starting the app", name.c_str());
    }
    return makeTab(session, Tab::Home);
}

}  // namespace

int run(const Options& options) {
    log::setLevel(options.logLevel);
    platform::Config config;
    config.hidden = options.hidden;
    config.dataDirOverride = options.dataDir;
    if (!platform::init(config)) {
        log::closeFile();
        platform::shutdown();
        return 1;
    }
    PF_LOG_INFO("startup: network");
    net::globalInit();
    const std::string language = platform::systemLanguage();
    PF_LOG_INFO("Playtube %s, language %s, data %s", core::version(), language.c_str(), core::dataRoot().c_str());

    bool testMode = false;
#ifdef PLAYTUBE_TESTING
    TestDriver driver;
    testMode = !options.testScript.empty();
    if (testMode && !driver.load(options.testScript, options.testOutput)) {
        log::closeFile();
        platform::shutdown();
        return 1;
    }
#endif

#ifdef PLAYTUBE_PS4
    const bool software = true;
#else
    const bool software = options.renderer != "gl";
#endif
    render::Surface surface(software ? 1920 : 0, software ? 1080 : 0);
    PF_LOG_INFO("startup: canvas (%s)", software ? "software" : "OpenGL");
    NVGcontext* vg = software ? render::createSoftwareCanvas(surface) : render::createCanvas();
    if (vg == nullptr) {
        PF_LOG_ERROR("cannot create the canvas");
        log::closeFile();
        platform::shutdown();
        return 1;
    }
    int exitCode = 0;
    {
        PF_LOG_INFO("startup: fonts and translations");
        const std::string resources = platform::resourceDir();
        net::HttpConfig httpConfig;
        httpConfig.caFile = resources + "/certs/cacert.pem";
        youtube::Endpoints endpoints;
#ifdef PLAYTUBE_TESTING
        if (!options.caFile.empty()) {
            httpConfig.caFile = options.caFile;
        }
        if (!options.youtubeUrl.empty()) {
            endpoints.youtube = endpoints.suggest = endpoints.sponsor = endpoints.oauthRevoke = endpoints.dislikes =
                endpoints.stats = endpoints.dearrow = endpoints.dearrowThumbnails = options.youtubeUrl;
        }
#endif
        const auto settingsPath = core::dataPath("settings.json");
        const std::string consoleUser = platform::consoleUserId();  // each PS4 account has its own sign-in
        const auto accountPath = profileFile(consoleUser, "account.json");
        // an install from before the first-launch setup may have no settings.json (nothing was ever changed) but it
        // has a sign-in or videos left unfinished: it is not a new install
        std::string unused;
        const bool usedBefore =
            (accountPath && core::readSmallFile(*accountPath, 1u << 20, unused) == core::ReadStatus::Ok) ||
            [&] {
                const auto progressPath = profileFile(consoleUser, "progress.json");
                return progressPath && core::readSmallFile(*progressPath, 1u << 20, unused) == core::ReadStatus::Ok;
            }();
        // (asked before the session exists: it may write both files)
        const bool hasSettings =
            settingsPath && core::readSmallFile(*settingsPath, 1u << 20, unused) == core::ReadStatus::Ok;
        AppSession session(httpConfig, settingsPath ? *settingsPath : std::string(),
                           accountPath ? *accountPath : std::string());
        if (!hasSettings) {
            // Said once, and kept at once: a new install writes its account file at its first start (signed out, to
            // remember that the previous app was looked at), so those files tell nothing at the next start, and
            // closing the app in the middle of the setup must bring the setup back.
            session.settings().setupDone = usedBefore;
            session.saveSettings();
        }
        if (const auto progressPath = profileFile(consoleUser, "progress.json")) {
            session.setProgressFile(*progressPath);
        }
        if (const auto libraryPath = profileFile(consoleUser, "library.json")) {
            session.setLibraryFile(*libraryPath);
        }
        if (const auto newsPath = profileFile(consoleUser, "news.json")) {  // the subscriptions' dots
            session.setNewsFile(*newsPath);
        }
        setProgressLookup([&session](const std::string& id) { return session.progress().percent(id); });
        setQueueAdder([&session](const youtube::Video& video) { addToQueue(session, video); });
        setBrandingSource([&session](const std::string& id,
                                     std::function<void(const std::string&, const std::string&)> ready) {
            session.branding(id, [ready](const AppSession::Branding& b) { ready(b.title, b.thumbnail); });
        });
        ui::setExtraDecoder([](const std::string& bytes, int& width, int& height, std::vector<std::uint8_t>& rgba) {
            return player::decodeWebp(bytes, width, height, rgba, ui::kMaxImageSide);
        });
        setShortsOpener([&session](std::vector<youtube::Video> shorts, std::size_t index) {
            openShorts(session, std::make_shared<const std::vector<youtube::Video>>(std::move(shorts)), index);
        });
        // the user's choices apply before the first frame
        session.licensesDir = resources + "/licenses";
        session.noticesFile = resources + "/THIRD_PARTY_LICENSES";
        session.changelogFile = resources + "/CHANGELOG.md";
        const std::string uiLanguage = session.settings().language.empty() ? language : session.settings().language;
        ui::applyAccent(accentById(session.settings().accent));
        setLargeCards(session.settings().largeInterface);
        ui::NanoVgText metrics(vg);
        if (!metrics.useFont(resources + "/fonts", uiLanguage, ui::theme().font)) {
            exitCode = 1;
        }
        ui::translator().load(resources + "/i18n", uiLanguage);
        session.startYoutube(uiLanguage, endpoints);
#ifdef PLAYTUBE_PS4
        if (onlyProfile(consoleUser)) {
            session.importPrevious("/data/Playtube/config.json");  // the previous Playtube's settings, only read
        }
#endif
        session.synchronous = testMode;
        if (testMode) {  // screenshots do not change with the time: 2026-10-17 19:45 UTC, shown at UTC+2
            session.fixedClock = 1792266300;
            session.fixedUtcOffset = 120;
        }
        core::MainQueue mainQueue;  // declared before the pool: outlives it (jobs still post while it joins)
        core::WorkerPool pool(
#ifdef PLAYTUBE_PS4
            2
#else
            4
#endif
        );
        ui::NvgTextures textures(vg);
        ui::ImageLoader::Config imageConfig;
        imageConfig.synchronous = testMode;  // memory cache only: YouTube changes a thumbnail behind the same URL
        ui::ImageLoader images(pool, mainQueue, textures, imageConfig);
        if (options.screen == "gallery") {
            images.setFetch([](const std::string& url, const core::CancelToken&) { return galleryImage(url); });
        } else {
            images.setFetch([&session](const std::string& url, const core::CancelToken& token) {
                return session.fetchImage(url, token);
            });
        }
        ui::Application application(ui::Application::Services{pool, mainQueue, metrics, &images});
        // the downloads go on from where they were (the thread waits for the app's first frames to matter little)
        if (const auto downloadsFolder = core::dataPath("downloads")) {
            session.setDownloadsFolder(*downloadsFolder, [&mainQueue](const Download& d) {
                mainQueue.post([d] {  // translated on the main thread, as every text
                    if (ui::Application* app = ui::Application::current()) {
                        app->toast(downloadEndedText(d));
                    }
                });
            });
            if (testMode) {  // screenshots do not change with the disk: 85 GB free
                session.downloads().freeSpace = [] { return 85LL * 1024 * 1024 * 1024; };
            }
        }
        application.setTransitions(!testMode);  // screenshots of script tests show screens at rest
        session.completeAccount();               // on the worker pool, now that it exists
        // a plain background: the frame is cleared to the theme's (no halo picture since 1.0)
        const auto refreshHalo = [] {};
        refreshHalo();
        session.applyLogo();  // the YouTube logo, when chosen: fetched in the background
        // texts, fonts and YouTube's answers in another language at once (the first-launch setup's choice)
        session.applyLanguage = [&session, &metrics, resources, language, endpoints](const std::string& tag) {
            const std::string chosen = tag.empty() ? language : tag;
            metrics.useFont(resources + "/fonts", chosen, ui::theme().font);
            ui::translator().load(resources + "/i18n", chosen);
            session.startYoutube(chosen, endpoints);
            session.languageAtStart = tag;
        };
        // a new install opens on the setup (never in script tests: their data folders are always new)
        const bool setup = (!testMode || options.firstLaunch) && options.screen == "shell" && !session.settings().setupDone;
        application.push(setup ? makeSetup(session) : firstScreen(options.screen, session));
        // a crash of the run before: offered once the start has settled on a screen
        std::optional<CrashOfferInfo> crashLink;
        if (options.screen != "gallery") {
            std::string crashes;
            const auto crashFile = core::dataPath("crash.txt");
            const core::ReadStatus read =
                crashFile ? core::readSmallFile(*crashFile, 1u << 20, crashes) : core::ReadStatus::Missing;
            if (read != core::ReadStatus::Failed) {  // unreadable or over 1 MB: left alone, nothing is passed
                crashLink = newCrashReport(session, read == core::ReadStatus::Ok ? crashes : std::string(),
                                           {platform::consoleFirmware(), platform::consoleProMode()});
            }
        }
        CrashOffer crashOffer(std::move(crashLink));
        if (testMode) {
            session.updateUrl.clear();  // script tests never ask GitHub
        } else if (options.screen != "gallery") {
            if (const auto folder = core::packageFolder()) {  // the packages of updates already installed
                removeOldPackages(*folder, core::version());
            }
            session.checkForUpdate();  // the settings tab gets a dot when a newer Playtube is published
        }
        if (options.screen != "gallery") {
            session.refreshLocalNews();  // signed out: the followed channels' feeds, for the Subscriptions tab's dot
        }
        PF_LOG_INFO("startup: first frame");

        bool running = exitCode == 0;
        FrameStats stats;
        int frame = 0;
        std::uint32_t last = platform::ticksMs();
        float idleMs = 0;
        while (running) {
            const std::uint32_t now = platform::ticksMs();
            float dt = std::clamp(static_cast<float>(now - last), 0.0f, 100.0f);
            last = now;
            std::vector<platform::Event> events;
            std::uint32_t clock = now;
#ifdef PLAYTUBE_TESTING
            if (testMode) {
                dt = kFrameMs;
                clock = static_cast<std::uint32_t>(frame) * 1000u / 60u;
                driver.beginFrame(frame, events);
            }
#endif
            platform::Event event;
            while (platform::pollEvent(event, clock)) {
                if (testMode && event.type != platform::Event::Type::Quit) {
                    continue;  // only scripted input in test mode
                }
                events.push_back(event);
            }
            for (const platform::Event& e : events) {
                if (e.type == platform::Event::Type::Quit) {
                    running = false;
                } else {
                    application.handle(e);
                }
            }
            // the screensaver: after a few idle minutes on the menus (never over a video)
            idleMs = events.empty() ? idleMs + dt : 0;
            if (!testMode && options.screen != "gallery" && idleMs > Screensaver::kIdleMs && !Screensaver::shown() &&
                !application.hasModal() && application.videoSource() == nullptr) {
                application.showModal(makeScreensaver(session));
            }
            Screensaver::tick(dt);
            refreshHalo();
            ClockLabel::tick(session);  // the header's time, once a minute
            const auto updateStart = std::chrono::steady_clock::now();
            application.update(dt);
            crashOffer.tick(application, session);
            const double updateMs = millisecondsSince(updateStart);

            // test mode too: a frame that should have changed but was not redrawn fails the screenshot comparison
            // draw at the display's full 60 Hz cadence whenever anything changed
            const bool redraw = !software || options.benchFrames > 0 || application.needsDraw();
            // a video under the UI (player): a new picture when mpv has one, the UI drawn on transparency
            ui::VideoSource* videoSource = software ? application.videoSource() : nullptr;
            const bool newPicture = videoSource != nullptr && videoSource->renderVideo();
            const platform::Size size = platform::drawableSize();
            const auto rasterStart = std::chrono::steady_clock::now();
            double viewsMs = 0;
            render::DirtyRows dirty{0, surface.height};
            if (software) {
                if (redraw) {
                    if (frame >= 3) {
                        render::resetRasterStats();
                    }
                    const ui::Color clear = application.clearColor();
                    render::setSoftwareClearColor(vg, clear.r, clear.g, clear.b, clear.a);
                    nvgBeginFrame(vg, static_cast<float>(surface.width), static_cast<float>(surface.height), 1.0f);
                    application.draw(vg);
                    viewsMs = millisecondsSince(rasterStart);
                    nvgEndFrame(vg);
                    dirty = render::lastDirtyRows(vg);
                    application.markDrawn();
                } else {
                    dirty = {0, 0};
                }
            } else {
                const float ratio = static_cast<float>(size.width) / kLogicalWidth;
                glViewport(0, 0, size.width, size.height);
                const ui::Color clear = application.clearColor();
                glClearColor(clear.r / 255.0f, clear.g / 255.0f, clear.b / 255.0f, clear.a / 255.0f);
                glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
                nvgBeginFrame(vg, kLogicalWidth, static_cast<float>(size.height) / ratio, ratio);
                application.draw(vg);
                nvgEndFrame(vg);
                application.markDrawn();
            }
            const double rasterMs = software && redraw ? millisecondsSince(rasterStart) : 0.0;
            if (frame == 0 || frame == 300) {
                PF_LOG_INFO("startup: frame %d drawn", frame);
            }
            if (software && redraw && frame >= 3 && rasterMs > kSlowFrameMs && options.benchFrames == 0) {
                const render::RasterStats r = render::rasterStats();
                const render::FlushTimes t = render::lastFlushTimes();
                PF_LOG_INFO("slow frame: %.1f ms (views %.1f ms, flush %.1f ms, threads %.1f %.1f %.1f %.1f), "
                            "triangles %ld, pixels %ld: shaded %ld (text %ld, image %ld), image path %ld (copied %ld); "
                            "time %% image fills %d solid fills %d other fills %d strokes %d text %d",
                            rasterMs, viewsMs, t.wallMs, t.busyMs[0], t.busyMs[1], t.busyMs[2], t.busyMs[3],
                            r.triangles, r.pixels, r.shaded, r.shadedText, r.shadedImage, r.imaged, r.copied, t.share[0],
                            t.share[1], t.share[2], t.share[3], t.share[4]);
            }
#ifdef PLAYTUBE_TESTING
            if (testMode) {
                const int width = software ? surface.width : size.width;
                const int height = software ? surface.height : size.height;
                if (!driver.endFrame(width, height, [&] {
                        if (videoSource != nullptr) {
                            std::vector<std::uint8_t> composed;
                            render::compositeForTest(composed, surface.width, surface.height,
                                                     videoSource->videoLayer(), surface.rgba);
                            return composed;
                        }
                        return software ? surface.rgba : render::readFramebuffer(size.width, size.height);
                    })) {
                    exitCode = 1;
                    running = false;
                }
                if (driver.quit()) {
                    running = false;
                }
            }
#endif
            const auto presentStart = std::chrono::steady_clock::now();
            if (software) {
                if (videoSource != nullptr) {
                    platform::VideoLayer layer = videoSource->videoLayer();
                    layer.changed = newPicture;
                    platform::presentFrame(surface.rgba.data(), surface.width, surface.height, redraw, &layer, dirty.y0,
                                           dirty.y1);
                } else {
                    platform::presentFrame(surface.rgba.data(), surface.width, surface.height, redraw, nullptr, dirty.y0,
                                           dirty.y1);
                }
            } else {
                platform::swap();
            }
            stats.add(redraw, rasterMs, millisecondsSince(presentStart), updateMs);
            if (stats.due() && options.benchFrames == 0) {
                stats.log("frames");
            }
            ++frame;
            if (options.benchFrames > 0 && frame >= options.benchFrames) {
                stats.log("bench");
                running = false;
            }
            if (options.maxFrames > 0 && frame >= options.maxFrames) {
                running = false;
            }
        }
        PF_LOG_INFO("exiting after %d frames", frame);
        session.stopLocalNews();
        session.downloads().stop();  // its part files stay: it goes on at the next start
        // the screens' last network jobs go out before the pool stops
        application.closeScreens();
        if (!pool.finish(std::chrono::seconds(2))) {
            PF_LOG_WARN("exit: network jobs still running after 2 s, dropped");
        }
        session.progress().save();
        setProgressLookup({});  // they point at the session, which goes now
        setShortsOpener({});
        setQueueAdder({});
    }
    if (software) {
        render::destroySoftwareCanvas(vg);
    } else {
        render::destroyCanvas(vg);
    }
    log::closeFile();
    platform::shutdown();
    return exitCode;
}

}  // namespace playtube::app
