#include "client/streaming.h"
#include "client/presentationpacer.h"
#include "client/mainmenu.h"
#include "client/renderdriver.h"
#include "client/uitext.h"
#include "client/videofilter.h"
#include "client/runtimesettings.h"
#include "client/artscale.h"
#include "client/gpuvram.h"

#include "gaf/gaf.h"
#include "net/auth.h"
#include "net/crypto.h"
#include "net/replaywriter.h"   // recoverReplayParts
#include "util/png.h"
#include "version.h"
#include "video/bink.h"
#include "client/campaignscreen.h"
#include "client/resultscreen.h"
#include "client/cursors.h"
#include "client/menumusic.h"
#include "client/menusfx.h"
#include "client/hotkeys.h"
#include "client/hotkeysscreen.h"
#include "client/options.h"
#include "client/ccdpin.h"
#include "client/settings.h"
#include "client/benchmarkpath.h"
#include "client/replaybar.h"    // timeText: a listed replay's length
#include "client/replayfile.h"   // peekReplayFile
#include "client/voice.h"
#include "client/dev.h"
#include "client/appquit.h"
#include "net/discovery.h"

#include <memory>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>
#include "util/u8path.h"

namespace fs = std::filesystem;

namespace ta {

namespace {

// Resolve a subpath under `base` case-insensitively, segment by segment. Retail
// folders (Data, Music, ...) may be ANY case on a case-sensitive filesystem -- a fixed
// "Data" silently finds nothing if the install uses "data". Returns empty if any
// segment is missing.
fs::path ciResolve(fs::path base, std::initializer_list<const char*> parts) {
    std::error_code ec;
    auto low = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return char(std::tolower(c)); });
        return s;
    };
    if (!fs::exists(base, ec)) return {};
    for (const char* want : parts) {
        std::string wl = low(want);
        fs::path found;
        for (auto& e : fs::directory_iterator(base, ec)) {
            if (low(e.path().filename().string()) == wl) { found = e.path(); break; }
        }
        if (found.empty()) return {};
        base = std::move(found);
    }
    return base;
}

}  // namespace

struct MainMenu::Impl {
    SDL_Renderer* ren;
    const hpi::Vfs& vfs;
    std::string install;

    SDL_Texture* bg = nullptr;   // TA's title backdrop (taBackdrop)
    bool smoothArt_ = art::g_smoothArt;

    // Click SFX for the overlays (client/menusfx.h, client/menuclick.h).
    MenuSfx sfx_;

    // The Options overlay, opened from the SETTINGS menu (see run()).
    std::unique_ptr<OptionsScreen> options_;
    DataFolderRow dataFolder_;   // its GAME DATA FOLDER row (MainMenu::setDataFolder)
    std::unique_ptr<HotkeysScreen> hotkeys_;   // opened from the SETTINGS menu -> CONTROLS
    // The SETTINGS menu overlay -- the lower-right menu button opens THIS (OPTIONS / CONTROLS)
    // instead of jumping straight into Options, mirroring the in-game Esc GAME MENU.
    bool settingsMenu_ = false;
    // By id: GRAPHICS / CONTROLS / VOICE CHAT / BENCHMARK / LOAD REPLAY / STREAMING / AUDIO /
    // USER INTERFACE / GAME, shown in kSettingsOrder: GAME, GRAPHICS, USER INTERFACE, AUDIO,
    // VOICE CHAT, CONTROLS, BENCHMARK, LOAD REPLAY, YOUTUBE STREAMING.
    SDL_FRect setBtnRect_[9]{};
    static constexpr int kSettingsOrder[9] = {8, 0, 7, 6, 2, 1, 3, 4, 5};
    SDL_FRect menuBackRect_{};         // the BACK button of SETTINGS, BENCHMARK and LOAD REPLAY (set each render)
    VoiceEngine* voice_ = nullptr;     // main()'s voice engine (MainMenu::setVoice)

    // The VOICE CHAT page (SETTINGS > VOICE CHAT, or Options > VOICE CHAT), in options_.
    void openVoicePage(Settings* settings) {
        VoicePageHooks hooks;
        if (VoiceEngine* v = voice_) {
            hooks.micLevel = [v] { return v->micLevel(); };
            hooks.micNote = [v] { return VoiceEngine::note(v->micState()); };
            hooks.outNote = [v] { return VoiceEngine::note(v->outState()); };
            hooks.monitor = [v](bool on) { v->setMonitoring(on); };
        }
        // The engine reads the settings every frame (run()); each change is saved as made.
        options_ = std::make_unique<OptionsScreen>(ren, *settings, [] {},
            [settings] { saveSettings(*settings); }, std::move(hooks),
            [this, settings] {   // PUSH TO TALK -> CONTROLS, over this page
                hotkeys_ = std::make_unique<HotkeysScreen>(ren, *settings,
                    [] {}, [settings] { saveSettings(*settings); });
            });
    }
    bool benchMenu_ = false;          // benchmark intensity submenu (opened from SETTINGS)
    bool replayMenu_ = false;         // replay picker (opened from SETTINGS)
    int replayScroll_ = 0;            // first listed row
    static constexpr int kReplayRows = 10;   // rows on show at once
    SDL_FRect replayTrack_{}, replayThumb_{};   // the scroll bar (empty while it all fits)
    bool replayDrag_ = false;                   // the thumb is held
    float replayDragOff_ = 0;                   // where on the thumb it was taken
    int replayMaxTop() const { return std::max(0, int(replayFiles_.size()) - kReplayRows); }
    // The list scrolled so the thumb's top sits at y (the thumb dragged there).
    void replayScrollTo(float thumbTop) {
        const float room = replayTrack_.h - replayThumb_.h;
        const float t = room > 0 ? std::clamp((thumbTop - replayTrack_.y) / room, 0.0f, 1.0f) : 0.0f;
        replayScroll_ = int(std::lround(t * float(replayMaxTop())));
    }
    std::vector<std::string> replayFiles_;   // full paths, newest first: the ones this build can play
    std::vector<std::string> replayLength_;  // each one's game length ("" when its header does not say)
    size_t replayOthers_ = 0;                // .tarep files of other versions, not listed
    std::string chosenReplay_;
    std::string replayError_;         // shown on the picker
    SDL_FRect replayBtnRect_[kReplayRows]{};   // one per listed row (set each render)
    SDL_FRect benchBtnRect_[6]{};      // LOW..EXTRA ABSURD hit-rects (set each render)
    SDL_FRect benchPathRect_[2]{};     // its PATHFINDING choices, kBenchmarkPaths order (set each render)
    SDL_FRect benchSpeedRect_[3]{};    // its SPEED choices, kBenchmarkSpeeds order (set each render)
    int chosenBenchmark_ = 0;         // picked benchmark level 1..6 (0 = none)

    // The campaign / mission picker (openOnly(Choice::Campaign), or a failed mission
    // launch reopening it; see run()). When the player picks a mission it closes and
    // chosenMission_ names the bundle stem.
    std::unique_ptr<CampaignScreen> campaign_;
    std::string chosenMission_;    // set when a campaign mission is picked (bundle stem)
    std::string chosenCampaign_;   // ...and which campaign it belongs to (id)

    // The retail mouse cursor on the front-end, same art as in-game. Loaded once on the
    // first run(). We never restore the OS arrow on teardown (see run()).
    CursorSet cursors_;
    bool cursorsInit_ = false;

    Impl(SDL_Renderer* r, const hpi::Vfs& v, std::string in)
        : ren(r), vfs(v), install(std::move(in)), sfx_(v) {}
    ~Impl() {
        if (bg) gpuvram::destroy(bg);
    }

    // ---- setup ----------------------------------------------------------------

    // The menu sits on TA's title backdrop (bitmaps/frontendx.pcx), the one TA's
    // title screen shows.
    void taBackdrop() {
        if (bg) return;
        try {
            const auto bytes = vfs.read("bitmaps/frontendx.pcx");
            const auto img = gaf::loadPcx(bytes, "bitmaps/frontendx.pcx");
            // Through the art path: SMOOTH GUI ART applies to it too (applyArtSettings
            // rebuilds it when that changes).
            bg = ta::art::makeTexture(ren, img.rgba, img.width, img.height);
            if (bg) SDL_SetTextureBlendMode(bg, SDL_BLENDMODE_NONE);
        } catch (...) {}
    }

    void load() { taBackdrop(); }

    // Rebuild only static interface art. Audio, login fields and the open Options
    // overlay survive a smoothing change.
    void applyArtSettings(const Settings& s) {
        ta::applyRuntimeSettings(s);
        if (smoothArt_ == s.smoothArt) return;
        smoothArt_ = s.smoothArt;
        if (bg) { gpuvram::destroy(bg); bg = nullptr; }
        taBackdrop();
        if (cursorsInit_) cursors_.load(ren, vfs, &s);
    }

#ifndef NDEBUG
    void testSmoothArt(const Settings& current, int width, int height) {
        auto check = [](bool ok, const char* message) {
            if (!ok) throw std::runtime_error(message);
        };
        Settings s = current; s.hardwareCursor = false;
        s.smoothArt = false; applyArtSettings(s);
        cursorsInit_ = true; cursors_.load(ren, vfs, &s);
        auto capture = [&] {
            render(width, height);
            std::vector<uint8_t> pixels(size_t(width) * height * 4);
            check(SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_RGBA32, pixels.data(), width * 4) == 0,
                  "title art readback failed");
            return pixels;
        };
        const auto original = capture();
        // Counted after the first frame: it builds the interface font's glyph sheets
        // (client/uitext.h), which the following frames reuse.
        const auto bytes = gpuvram::bytes(), count = gpuvram::count();
        for (int i = 0; i < 3; ++i) {
            s.smoothArt = true; applyArtSettings(s);
            check(capture() != original, "title art smoothing did not apply live");
            s.smoothArt = false; applyArtSettings(s);
            check(capture() == original, "title art did not restore exactly after live toggle");
            check(gpuvram::bytes() == bytes && gpuvram::count() == count,
                  "title art smoothing leaks textures");
        }
        applyArtSettings(current);
        std::puts("PASS: title art smoothing applies live, restores pixels and releases textures");
    }

    // TA_OPTIONS_CCD_TEST: Options > PERFORMANCE's PIN TO CCDS on sysfs fixtures (Linux
    // trees, read through TA_CPU_SYSFS, which this sets): two CCDs offer it, and while
    // it is on the two sliders take input, SIMULATION THREADS and its pinning do not, and
    // each slider's lines describe its CCD; one CCD greys it. Nothing is saved or pinned.
    // TA_OPTIONS_SHOT_DIR=<dir> writes the two-CCD page as ccd.png.
    void testCcdOptions(const Settings& current, int width, int height) {
        namespace fs = std::filesystem;
        auto check = [](bool ok, const std::string& message) {
            if (!ok) throw std::runtime_error("ccd option: " + message);
        };
        const fs::path scratch = fs::temp_directory_path() / ("ta-ccd-test-" + std::to_string(SDL_GetPerformanceCounter()));
        auto put = [](const fs::path& file, const std::string& text) {
            fs::create_directories(file.parent_path());
            std::ofstream(file) << text << "\n";
        };
        // A 7950X3D: two dies of 8 hyperthreaded cores, 96 MB of L3 on the first. One L3: a single CCD.
        auto tree = [&](const char* name, bool twoDies) {
            const fs::path root = scratch / name;
            for (int i = 0; i < 32; ++i) {
                const int core = i % 16;
                const bool first = !twoDies || core < 8;
                const fs::path cpu = root / "devices" / "system" / "cpu" / ("cpu" + std::to_string(i));
                put(cpu / "topology" / "thread_siblings_list", std::to_string(core) + "," + std::to_string(core + 16));
                const fs::path l3 = cpu / "cache" / "index3";
                put(l3 / "level", "3"); put(l3 / "type", "Unified");
                put(l3 / "size", first ? "98304K" : "32768K");
                put(l3 / "shared_cpu_list", !twoDies ? "0-31" : first ? "0-7,16-23" : "8-15,24-31");
            }
            return fs::absolute(root).string();
        };
        const std::string two = tree("two", true), one = tree("one", false);
        auto use = [](const std::string& root) {
#ifdef _WIN32
            _putenv_s("TA_CPU_SYSFS", root.c_str());
#else
            setenv("TA_CPU_SYSFS", root.c_str(), 1);
#endif
        };
        auto frame = [&](OptionsScreen& o) { render(width, height); o.render(width, height); };
        use(two);
        Settings on = current; on.ccdPin = true; on.ccdGame = -1; on.ccdServer = -1;
        {
            OptionsScreen opts(ren, on, [] {}, [] {}, 2);
            frame(opts);
            check(opts.rowEnabled("PIN TO CCDS"), "two CCDs offer it");
            check(opts.rowEnabled("GAME CCD") && opts.rowEnabled("LOCAL SERVER CCD"), "while on, both sliders take input");
            check(!opts.rowEnabled("SIMULATION THREADS") && !opts.rowEnabled("PIN SIMULATION THREADS"),
                  "while on, SIMULATION THREADS and its pinning are greyed");
            const auto game = opts.rowLines("GAME CCD INFO"), server = opts.rowLines("LOCAL SERVER CCD INFO");
            auto has = [](const std::vector<std::string>& lines, const std::string& text) {
                for (const auto& l : lines) if (l.find(text) != std::string::npos) return true;
                return false;
            };
            check(has(game, "CCD 1 OF 2") && has(game, "CPUS 0-7,16-23") && has(game, "L3 96 MB") && has(game, "3D V-CACHE"),
                  "AUTO puts the game on the V-Cache die and says so");
            check(has(server, "CCD 2 OF 2") && has(server, "CPUS 8-15,24-31") && has(server, "L3 32 MB") && !has(server, "3D V-CACHE"),
                  "AUTO puts the local server on the other die");
            if (const char* dir = devEnv("TA_OPTIONS_SHOT_DIR")) {
                std::vector<uint8_t> px(size_t(width) * height * 4);
                if (SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_RGBA32, px.data(), width * 4) == 0)
                    png::write((fs::path(dir) / "ccd.png").string(), width, height, px);
            }
        }
        {
            Settings same = on; same.ccdGame = 1; same.ccdServer = 1;
            OptionsScreen opts(ren, same, [] {}, [] {}, 2);
            frame(opts);
            bool shared = false;
            for (const auto& l : opts.rowLines("LOCAL SERVER CCD INFO")) shared |= l.find("SHARE THIS CCD") != std::string::npos;
            check(shared, "both on one CCD is allowed, and says they share it");
            const auto plan = client::resolveCcds(sim::detectCcds(), same.ccdGame, same.ccdServer);
            check(plan.game == 1 && plan.server == 1, "the chosen CCDs, not AUTO's");
            // The session plan: a thread per core of each CCD apart, half each sharing one.
            const auto apart = client::planCcds(on, true), together = client::planCcds(same, true);
            check(apart.on && sim::cpuRangesText(apart.game) == "0-7,16-23" && sim::cpuRangesText(apart.server) == "8-15,24-31" &&
                  apart.gameThreads == 8 && apart.serverThreads == 8, "apart: each simulation a thread per core of its CCD");
            check(together.on && together.game == together.server && together.gameThreads == 4 && together.serverThreads == 4,
                  "sharing a CCD: half each");
            Settings offPlan = on; offPlan.ccdPin = false;
            check(!client::planCcds(offPlan, true).on, "off: no plan");
        }
        {
            Settings off = on; off.ccdPin = false;
            OptionsScreen opts(ren, off, [] {}, [] {}, 2);
            frame(opts);
            check(!opts.rowEnabled("GAME CCD") && opts.rowEnabled("SIMULATION THREADS"), "off: the sliders are greyed, the old rows back");
        }
        use(one);
        {
            OptionsScreen opts(ren, on, [] {}, [] {}, 2);
            frame(opts);
            check(!opts.rowEnabled("PIN TO CCDS") && opts.rowEnabled("SIMULATION THREADS"),
                  "one CCD: not offered, and a saved ON does not grey the old rows");
            bool said = false;
            for (const auto& l : opts.rowLines("PIN TO CCDS INFO")) said |= l.find("ONE CCD") != std::string::npos;
            check(said, "one CCD says why");
        }
#ifdef _WIN32
        _putenv_s("TA_CPU_SYSFS", "");
#else
        unsetenv("TA_CPU_SYSFS");
#endif
        std::error_code ec; fs::remove_all(scratch, ec);
        std::puts("PASS: Options PIN TO CCDS offers, greys and describes the CCDs");
    }

    // TA_OPTIONS_DATADIR_TEST: the Options GAME DATA FOLDER row, driven with real input
    // through a fake picker -- an invalid folder, a cancel, a valid install, the same one
    // again -- checking the settings FILE and the screen after each, then RESTART NOW and
    // the locked form. The launch itself passed --data, so the menu's own row must say
    // that overrides it. TA_OPTIONS_SHOT_DIR=<dir> also writes each state as a PNG. The
    // file written must be named by TA_SETTINGS_FILE, never the player's: XDG_* alone
    // does not move SDL_GetPrefPath on Windows or macOS, so the test refuses to run without it.
    void testDataFolder(const Settings& current, int width, int height) {
        namespace fs = std::filesystem;
        auto check = [](bool ok, const std::string& message) {
            if (!ok) throw std::runtime_error("data folder option: " + message);
        };
        const char* file = devEnv("TA_SETTINGS_FILE");
        check(file && *file && settingsPath() == file, "TA_SETTINGS_FILE must name a scratch settings file");
        auto text = [](const fs::path& p) { const auto t = p.u8string(); return std::string(t.begin(), t.end()); };
        check(dataFolder_.locked.find("--data") != std::string::npos,
              "a --data launch greys the menu's row and names --data (got '" + dataFolder_.locked + "')");
        const fs::path scratch = fs::temp_directory_path() / ("ta-datadir-test-" + std::to_string(SDL_GetPerformanceCounter()));
        fs::create_directories(scratch / "not-an-install");
        const std::string bad = text(scratch / "not-an-install"), old = text(scratch / "old-install"), good = install;
        // The launch "mounted" a folder that is not the real install, so picking the real
        // one is a change that needs a restart.
        auto picks = std::make_shared<std::vector<std::string>>(std::vector<std::string>{bad, "", good, good, good});
        auto next = std::make_shared<size_t>(0);
        auto picker = [picks, next](const std::string&, const std::string&) {
            return *next < picks->size() ? (*picks)[(*next)++] : std::string();
        };
        check(saveDataFolderSetting(old, "old"), "cannot write the test profile's settings file");
        Settings s = current; s.dataDir = old; s.dataManifest = "old";
        const char* shotDir = devEnv("TA_OPTIONS_SHOT_DIR");
        auto frame = [&](OptionsScreen& o, const char* name) {
            render(width, height);
            o.render(width, height);
            if (!shotDir || !name) return;
            std::vector<uint8_t> px(size_t(width) * height * 4);
            if (SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_RGBA32, px.data(), width * 4) == 0)
                png::write(text(ta::u8path(shotDir) / name), width, height, px);
        };
        auto send = [&](OptionsScreen& o, Uint32 type, float x, float y) {
            SDL_Event e{}; e.type = type;
            if (type == SDL_MOUSEMOTION) { e.motion.x = int(x); e.motion.y = int(y); }
            else { e.button.button = SDL_BUTTON_LEFT; e.button.x = int(x); e.button.y = int(y); }
            return o.input(e, width, height);
        };
        auto settle = [&](OptionsScreen& o) {
            for (int i = 0; i < 4000 && o.folderPicking(); ++i) SDL_Delay(5);
            frame(o, nullptr);   // folds the finished pick in
        };
        auto fileDir = [] { return loadSettings().dataDir; };
        bool saved = false;
        OptionsScreen opts(ren, s, [] {}, [&] { saved = true; }, 2, {}, {}, DataFolderRow{old, {}, picker});
        frame(opts, nullptr);
        const SDL_FRect* row = opts.rowRect("DATA FOLDER");
        check(row && row->w > 0, "Options has a DATA FOLDER row");
        const float rx = row->x + row->w - 30, ry = row->y + 16;
        send(opts, SDL_MOUSEMOTION, rx, ry);   // hover: the help box shows the full path
        frame(opts, "options-datafolder.png");
        check(opts.folderStatus().rfind("SHARED WITH CARTOGRAPHER", 0) == 0, "an idle row explains itself");

        send(opts, SDL_MOUSEBUTTONDOWN, rx, ry); settle(opts);   // 1: not an install
        check(opts.folderStatus().rfind("NOT A GAME FOLDER", 0) == 0, "an invalid pick says so (got '" + opts.folderStatus() + "')");
        check(s.dataDir == old && fileDir() == old, "an invalid pick keeps the folder, in memory and on disk");
        check(opts.restartNowRect().w == 0, "an invalid pick offers no restart");
        send(opts, SDL_MOUSEMOTION, 1, 1);
        frame(opts, "options-datafolder-invalid.png");

        send(opts, SDL_MOUSEBUTTONDOWN, rx, ry); settle(opts);   // 2: cancelled
        check(s.dataDir == old && fileDir() == old && opts.restartNowRect().w == 0, "a cancelled pick changes nothing");

        send(opts, SDL_MOUSEBUTTONDOWN, rx, ry); settle(opts);   // 3: the real install
        check(s.dataDir == good && fileDir() == good, "a valid pick is saved at once (file has '" + fileDir() + "')");
        check(loadSettings().dataManifest == hpi::rootManifest(ta::u8path(good)), "a valid pick saves its manifest");
        check(opts.restartNowRect().w > 0, "a valid pick offers RESTART NOW");
        check(!saved, "picking a folder writes only the folder, not the whole screen's settings");
        frame(opts, "options-datafolder-restart.png");
        check(!send(opts, SDL_MOUSEBUTTONDOWN, rx, ry) && !opts.folderPicking(), "the prompt takes every click");
        const SDL_FRect later = opts.restartLaterRect();
        check(!send(opts, SDL_MOUSEBUTTONDOWN, later.x + 4, later.y + 4), "LATER stays in Options");
        check(opts.restartNowRect().w == 0 && opts.folderStatus().rfind("RESTART TO USE: ", 0) == 0,
              "after LATER the row says a restart is pending");
        frame(opts, "options-datafolder-pending.png");

        send(opts, SDL_MOUSEBUTTONDOWN, rx, ry); settle(opts);   // 4: the same folder again
        check(opts.restartNowRect().w > 0, "re-picking the pending folder offers the restart again");
        const SDL_FRect now = opts.restartNowRect();
        check(send(opts, SDL_MOUSEBUTTONDOWN, now.x + 4, now.y + 4) && opts.restartRequested(),
              "RESTART NOW leaves Options asking for a restart");

        // Where it is unsafe (in a game, a lobby) the row is greyed and never opens the picker.
        Settings g = s;
        OptionsScreen locked(ren, g, [] {}, [] {}, 2, {}, {},
                             DataFolderRow{good, "Change it from Options on the main menu, not during a game.", picker});
        frame(locked, nullptr);
        const SDL_FRect* lrow = locked.rowRect("DATA FOLDER");
        const size_t before = *next;
        send(locked, SDL_MOUSEBUTTONDOWN, lrow->x + lrow->w - 30, lrow->y + 16);
        check(!locked.folderPicking() && *next == before, "a locked row never opens the picker");
        check(locked.folderStatus().find("not during a game") != std::string::npos, "a locked row says why");
        frame(locked, "options-datafolder-locked.png");
        // DEFAULTS is not a way to lose the folder.
        check(preferenceDefaults(s).dataDir == good, "DEFAULTS keeps the data folder");

        std::error_code ec;
        fs::remove_all(scratch, ec);
        std::puts("PASS: Options data folder (invalid kept, cancel, saved at once, restart prompt, LATER, RESTART NOW, locked)");
    }
#endif

    // ---- render ---------------------------------------------------------------

    // Uniform 640x480 -> window scale with letterbox centering.
    void layout(int winW, int winH, float& scale, float& offX, float& offY) const {
        scale = std::min(winW / 640.0f, winH / 480.0f);
        offX = (winW - 640.0f * scale) * 0.5f;
        offY = (winH - 480.0f * scale) * 0.5f;
    }

    void render(int winW, int winH) {
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        float s, ox, oy; layout(winW, winH, s, ox, oy);
        if (bg) { SDL_FRect r{ox, oy, 640 * s, 480 * s}; SDL_RenderCopyF(ren, bg, nullptr, &r); }
        // Bottom-centre placard, in the backdrop's 640x480 coordinates: the build version.
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        auto placard = [&](const std::string& text, int dx, int dw, int dy, float dpx, SDL_Color c) {
            dpx = uiTextFitPx(text, dpx, float(dw));                       // within the static
            const float tw = uiTextWidth(text, dpx);                        // design-space width
            shadowText(text, ox + (dx + (dw - tw) / 2) * s, oy + dy * s, dpx * s, c);
        };
        placard(std::string("VERSION ") + ta::kVersion, 174, 295, 409, 2.0f, {185, 180, 160, 220});
        // One-time renderer fallback notice (Options -> RENDERER could not be used this
        // launch). Across the top; gone once this menu visit ends.
        if (std::string n = ta::renderdriver::pendingNotice(); !n.empty())
            placard(n, 0, 640, 6, 1.8f, {245, 195, 95, 240});
    }

    // ---- minimal block font + multiplayer server-select overlay ---------------
    // A dropdown: the default server on top, then LOCAL SERVER and the LAN games heard,
    // then NEW SERVER... (with a text field under it), then every server that has connected successfully before (Settings::knownServers,
    // up to 64, most recent first) in a list that scrolls past kServerRowsShown rows.
    static constexpr const char* kDefaultServer = "ta.pgnet.us";
    bool serverSelect = false;
    std::vector<std::string> serverItems;   // the default server, then the remembered ones
    // The selected row: 0 the default server, 1 CUSTOM (NEW SERVER...), kRowLocal, the
    // LAN games, then rememberedRow0()+k the remembered server serverItems[1+k]. On screen
    // CUSTOM follows the LAN games (rowOrder()); the numbers stay put.
    int serverSel = 0;
    static constexpr int kServerRowsShown = 6;   // remembered rows on show at once
    int serverScroll = 0;                        // first remembered row on show
    SDL_FRect serverListRect{};                  // the remembered rows (the wheel's target)
    std::string serverText = "127.0.0.1";   // custom-entry text
    std::vector<SDL_FRect> serverRects;     // row hit-rects by display row (rebuilt each render; empty off screen)
    std::vector<SDL_FRect> serverDeleteRects;   // DELETE per display row (remembered rows only)
    SDL_FRect serverBoxRect{};              // custom text-box hit-rect
    SDL_FRect serverConnectRect{}, serverBackRect{};   // button hit-rects
    SDL_FRect serverSpectateRect{};         // SPECTATE, beside CONNECT while a LAN game is picked
    std::string serverError;                // shown in red after a failed connect
    // LOCAL SERVER (row 2) starts this player's own unencrypted server and hosts on
    // it; the LAN games heard on the network follow it (rows 3..), never remembered.
    // lanSelNonce keeps a picked LAN game picked while the list changes under it.
    static constexpr int kRowLocal = 2, kRowLan = 3;
    ta::net::LanListener lanListener;
    std::vector<ta::net::LanGame> lanGames;
    uint64_t lanSelNonce = 0;
    MainMenu::Connect chosenConnect_ = MainMenu::Connect::Server;
    int rememberedRow0() const { return kRowLan + int(lanGames.size()); }
    // The rows top to bottom as drawn: default, LOCAL SERVER, the LAN games, NEW SERVER...,
    // the remembered servers. The arrow keys walk this order.
    std::vector<int> rowOrder() const {
        std::vector<int> o{0, kRowLocal};
        for (int k = 0; k < int(lanGames.size()); ++k) o.push_back(kRowLan + k);
        o.push_back(1);
        for (int i = rememberedRow0(); i < serverRows(); ++i) o.push_back(i);
        return o;
    }
    void stepServerSel(int dir) {
        const auto o = rowOrder();
        const auto at = std::find(o.begin(), o.end(), serverSel);
        const int pos = at == o.end() ? 0 : int(at - o.begin());
        setServerSel(o[size_t(std::clamp(pos + dir, 0, int(o.size()) - 1))]);
    }
    int lanIndex() const { return serverSel >= kRowLan && serverSel < rememberedRow0() ? serverSel - kRowLan : -1; }
    bool serverLocal() const { return serverSel == kRowLocal; }
    // The rows that sign in to an account. The others take a player name, and their
    // password box is the GAME's password: optional, set by the LOCAL SERVER host
    // (its game room starts with it) and given by a joiner to get into a locked game.
    bool serverAccount() const { return serverSel < kRowLocal || serverSel >= rememberedRow0(); }
    // CONNECT (START/CONNECT) is live once there is a name, an account's password,
    // and a typed address for CUSTOM.
    bool canConnect() const {
        return !loginUser.empty() && (!serverAccount() || !loginPass.empty()) &&
               (!serverCustom() || !serverText.empty()) &&
               !(lanIndex() >= 0 && lanGames[size_t(lanIndex())].announce.running);   // started: watch only
    }
    // SPECTATE: a picked LAN game whose host allows spectators, and a name.
    bool canSpectate() const {
        return lanIndex() >= 0 && !loginUser.empty() && lanGames[size_t(lanIndex())].announce.spectators;
    }
    // Take in the LAN announcements, keeping the picked row on the same server.
    void pollLan() {
        const int lan = lanIndex(), remembered = serverSel >= rememberedRow0() ? serverSel - rememberedRow0() : -1;
        lanListener.poll(SDL_GetTicks64());
        lanGames = lanListener.games();
        if (remembered >= 0) serverSel = rememberedRow0() + remembered;
        else if (lan >= 0) {
            const auto at = std::find_if(lanGames.begin(), lanGames.end(),
                                         [&](const ta::net::LanGame& g) { return g.announce.nonce == lanSelNonce; });
            serverSel = at == lanGames.end() ? 0 : kRowLan + int(at - lanGames.begin());
            if (at == lanGames.end()) lanSelNonce = 0;
        }
    }
    // A failed launch handed back by setFailure() before run(); applied (the screen it
    // came from reopened) at the top of run(). notice_ is the modal panel over that
    // screen for the destinations without an error line of their own.
    SessionFailure pendingFailure;
    std::string notice_;
    std::string reopenConnect_;     // MainMenu::reopenConnect
    bool reopenPending_ = false;
    Choice openOnly_ = Choice::None;   // MainMenu::openOnly

    // Reopen the screen a failed launch came from and put its message there. The
    // CONNECT dropdown and the replay picker have their own red error line; the
    // title screen, the benchmark and the campaign picker get the notice panel.
    void applyFailure(SessionFailure f, Settings* settings) {
        static constexpr const char* kTo[] = {"exit", "notice", "server select", "replay picker",
                                              "benchmark menu", "campaign picker"};
        std::fprintf(stderr, "menu: launch failed -> %s: %s\n", kTo[int(f.to)], f.message.c_str());
        switch (f.to) {
            case FailTo::ServerSelect:
                openServerSelect(settings);
                serverError = std::move(f.message);
                return;
            case FailTo::ReplayPicker:
                scanReplays();
                replayMenu_ = true;
                replayError_ = std::move(f.message);
                return;
            case FailTo::BenchmarkMenu: benchMenu_ = true; break;
            case FailTo::CampaignPicker:
                if (settings)
                    campaign_ = std::make_unique<CampaignScreen>(ren, vfs, *settings, 0,
                        [this](const std::string& sound) { sfx_.play(sound); });
                break;
            case FailTo::Notice: case FailTo::Exit: break;
        }
        notice_ = std::move(f.message);
    }

    // The launch-failure notice: a modal panel above every overlay; the next click or
    // key press dismisses it (run() swallows that press). The message is a sentence
    // (often an exception's text), so it wraps instead of running off the panel.
    void renderNotice(int winW, int winH) {
        if (notice_.empty()) return;
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_FRect dim{0, 0, float(winW), float(winH)};
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 150);
        SDL_RenderFillRectF(ren, &dim);
        const float px = 1.8f, pad = 30, pw = 620;
        std::vector<std::string> lines = uiTextWrap(notice_, px, pw - pad * 2);
        if (lines.size() > 5) { lines.resize(5); lines[4] = uiTextFit(lines[4] + " ...", px, pw - pad * 2); }
        const float titlePx = 3.0f, lineH = 7 * px + 8;
        const float ph = pad * 2 + 7 * titlePx + 18 + float(lines.size()) * lineH + 20;
        const float x0 = (winW - pw) / 2, y0 = (winH - ph) / 2;
        SDL_FRect panel{x0, y0, pw, ph};
        SDL_SetRenderDrawColor(ren, 28, 30, 40, 245); SDL_RenderFillRectF(ren, &panel);
        SDL_SetRenderDrawColor(ren, 190, 110, 100, 255); SDL_RenderDrawRectF(ren, &panel);
        blockText("COULD NOT START THE GAME", x0 + pad, y0 + pad, titlePx, {210, 205, 160, 255});
        float y = y0 + pad + 7 * titlePx + 18;
        for (const auto& l : lines) { blockText(l, x0 + pad, y, px, {235, 120, 110, 255}); y += lineH; }
        shadowText("CLICK TO CONTINUE", x0 + pad, y + 8, 1.6f, {150, 155, 175, 255});
    }
    // Account login. Servers require a name and password; an unused name is
    // registered on the spot, so there is no separate sign-up screen (the server
    // decides which of the two happened and says so). The password lives here
    // only until main.cpp has used it, and is wiped the moment it has.
    std::string loginUser, loginPass;
    SDL_FRect loginUserRect{}, loginPassRect{};
    // Which text field has the caret: 0 = none (the server list), 1 = the CUSTOM
    // address box, 2 = username, 3 = password.
    int field = 2;

    void openServerSelect(const Settings* settings) {
        serverItems.clear();
        serverItems.push_back(kDefaultServer);
        auto ieq = [](const std::string& a, const std::string& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i]))
                    return false;
            return true;
        };
        if (settings)
            for (const auto& sv : settings->knownServers) {
                bool dup = false;
                for (const auto& it : serverItems) if (ieq(it, sv)) { dup = true; break; }
                if (!dup) serverItems.push_back(sv);
            }
        serverSel = 0;
        serverScroll = 0;
        serverError.clear();
        lanListener.open();   // nothing heard if the port is taken; the rest works
        lanGames.clear();
        lanSelNonce = 0;
        // The name is remembered between sessions; the password never is.
        if (settings && loginUser.empty()) loginUser = settings->accountName;
        loginPass.clear();
        field = loginUser.empty() ? 2 : 3;   // land on whichever still needs typing
        serverSelect = true;
        SDL_StartTextInput();
    }
    int serverRows() const { return rememberedRow0() + int(serverItems.size()) - 1; }
    bool serverCustom() const { return serverSel == 1; }
    void setServerSel(int i) {
        bool wasCustom = serverCustom();
        serverSel = std::clamp(i, 0, serverRows() - 1);
        // Keep a remembered row picked by the keyboard in view.
        lanSelNonce = lanIndex() >= 0 ? lanGames[size_t(lanIndex())].announce.nonce : 0;
        if (serverSel >= rememberedRow0()) {
            const int k = serverSel - rememberedRow0();
            if (k < serverScroll) serverScroll = k;
            if (k >= serverScroll + kServerRowsShown) serverScroll = k - kServerRowsShown + 1;
        }
        // Picking CUSTOM puts the caret in the address box; leaving it hands the
        // caret back to the account fields rather than dropping it entirely.
        if (serverCustom() && !wasCustom) field = 1;
        if (!serverCustom() && wasCustom && field == 1) field = 2;
    }
    // Tab order: the address box only participates while CUSTOM is selected.
    void cycleField(int dir) {
        const int lo = serverCustom() ? 1 : 2;
        field = field < lo ? lo : field;
        field = lo + ((field - lo + dir) % (4 - lo) + (4 - lo)) % (4 - lo);
    }
    std::string* activeField() {
        switch (field) {
            case 1: return serverCustom() ? &serverText : nullptr;
            case 2: return &loginUser;
            case 3: return &loginPass;
            default: return nullptr;
        }
    }
    // DELETE on a remembered row (display row `row`): drop it from the list and from
    // Settings::knownServers (saved at once), keeping the selection on the same row
    // where one is left.
    void deleteServer(int row, Settings* settings) {
        const int i = row - rememberedRow0() + 1;   // its serverItems index
        if (row < rememberedRow0() || i >= int(serverItems.size())) return;   // remembered rows only
        const std::string gone = serverItems[size_t(i)];
        serverItems.erase(serverItems.begin() + i);
        if (settings) {
            std::erase_if(settings->knownServers, [&](const std::string& sv) {
                if (sv.size() != gone.size()) return false;
                for (size_t k = 0; k < sv.size(); ++k)
                    if (std::tolower((unsigned char)sv[k]) != std::tolower((unsigned char)gone[k])) return false;
                return true;
            });
            saveSettings(*settings);
        }
        if (serverSel > row) --serverSel;
        else if (serverSel == row && serverSel >= serverRows())   // the last row went
            serverSel = serverRows() > rememberedRow0() ? serverRows() - 1 : 0;
    }
    std::string serverChoice() const {
        if (serverCustom()) return serverText;
        if (serverSel == 0) return serverItems[0];
        if (serverLocal()) return {};
        if (const int k = lanIndex(); k >= 0)   // a LAN game is unencrypted, at its own port
            return "tcp://" + lanGames[size_t(k)].address + ":" + std::to_string(lanGames[size_t(k)].announce.port);
        return serverItems[size_t(serverSel - rememberedRow0() + 1)];
    }

    // Plain text in the chosen UI FONT (client/uitext.h), and with a dark drop shadow
    // so it stays legible over any menu art.
    void blockText(const std::string& str, float x, float y, float px, SDL_Color c) { uiText(ren, str, x, y, px, c); }
    void shadowText(const std::string& s, float x, float y, float px, SDL_Color c) { uiTextShadow(ren, s, x, y, px, c); }

    void renderServerSelect(int winW, int winH) {
        pollLan();
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 160);
        SDL_FRect dim{0, 0, float(winW), float(winH)}; SDL_RenderFillRectF(ren, &dim);
        const int remembered = int(serverItems.size()) - 1;
        const int shownRows = std::min(remembered, kServerRowsShown);
        serverScroll = std::clamp(serverScroll, 0, std::max(0, remembered - kServerRowsShown));
        // 900 wide at least; wider when a row's name (a server, or a LAN game and its
        // map) needs it, up to the title art's width -- and never past the window.
        float pw = 900;
        {
            float need = 0;
            const auto& rows = serverItems;
            for (size_t k = 0; k < rows.size(); ++k) need = std::max(need, uiTextWidth(rows[k], 2.4f) + 140);
            for (const auto& g : lanGames)
                need = std::max(need, uiTextWidth(g.announce.game, 2.4f) + 16 + uiTextWidth(g.announce.map, 1.8f) + 140);
            if (serverCustom()) need = std::max(need, uiTextWidth(serverText, 3.0f) + 30);
            float artScale = 0, artX = 0, artY = 0;
            layout(winW, winH, artScale, artX, artY);
            pw = std::clamp(need + 60, pw, std::max(pw, 640.0f * artScale));
            pw = std::min(pw, float(winW) - 40);
        }
        const float rowH = 40;
        const float errH = serverError.empty() ? 0 : 26;
        // The default row, LOCAL SERVER and the LAN games, NEW SERVER... and its address
        // box when it is picked, the remembered rows on show (+ a gap before
        // them), then the two account fields side by side (label + box) and the hint line.
        float ph = 78 + errH + (3 + float(lanGames.size())) * rowH + (serverCustom() ? 56 : 0) +
                   (shownRows ? shownRows * rowH + 8 : 0) + 82 + 64;
        float x0 = (winW - pw) / 2, y0 = (winH - ph) / 2;
        SDL_SetRenderDrawColor(ren, 28, 30, 40, 245);
        SDL_FRect panel{x0, y0, pw, ph}; SDL_RenderFillRectF(ren, &panel);
        SDL_SetRenderDrawColor(ren, 150, 150, 175, 255); SDL_RenderDrawRectF(ren, &panel);
        blockText("CONNECT TO SERVER", x0 + 30, y0 + 24, 3.0f, {210, 205, 160, 255});
        if (!serverError.empty()) {
            // Server messages ("that password is not right") are sentences, so wrap
            // rather than truncating mid-word at the panel edge.
            // Two lines at most, wrapped to the panel (the second cut with "...").
            auto lines = uiTextWrap(serverError, 1.8f, pw - 60);
            if (lines.size() > 2) lines[1] = uiTextFit(lines[1] + " " + lines[2], 1.8f, pw - 60);
            // 14 apart clears the block caps; MODERN's descenders need their depth too.
            const float step = std::max(14.0f, 7 * 1.8f + ta::uiTextDescent(1.8f) + 1);
            for (size_t k = 0; k < lines.size() && k < 2; ++k)
                blockText(lines[k], x0 + 30, y0 + 50 + step * float(k), 1.8f, {235, 120, 110, 255});
        }
        // Dropdown rows: the default server, LOCAL SERVER and the LAN games, NEW SERVER...
        // (its address box under it when picked), then the remembered servers, scrolling.
        serverRects.assign(size_t(serverRows()), SDL_FRect{0, 0, 0, 0});
        serverDeleteRects.assign(size_t(serverRows()), SDL_FRect{0, 0, 0, 0});
        float ry = y0 + 66 + errH;
        auto drawRow = [&](int i, float rw) {
            SDL_FRect r{x0 + 30, ry, rw, rowH - 6};
            bool sel = (i == serverSel);
            SDL_SetRenderDrawColor(ren, sel ? 52 : 16, sel ? 66 : 18, sel ? 96 : 26, 255);
            SDL_RenderFillRectF(ren, &r);
            SDL_SetRenderDrawColor(ren, sel ? 160 : 90, sel ? 185 : 100, sel ? 235 : 130, 255);
            SDL_RenderDrawRectF(ren, &r);
            const int lan = i >= kRowLan && i < rememberedRow0() ? i - kRowLan : -1;
            std::string label = i == 0 ? serverItems[0] : i == 1 ? std::string("NEW SERVER...")
                              : i == kRowLocal ? std::string("LOCAL SERVER")
                              : lan >= 0 ? lanGames[size_t(lan)].announce.game
                              : serverItems[size_t(i - rememberedRow0() + 1)];
            const bool rememberedRow = i >= rememberedRow0();
            const float room = r.w - (i == 1 ? 28 : 140);
            const SDL_Color ink = sel ? SDL_Color{235, 240, 250, 255} : SDL_Color{175, 180, 195, 255};
            if (lan >= 0 && !lanGames[size_t(lan)].announce.map.empty()) {
                // A LAN game: its name, then its map, smaller. Each is shortened on its
                // own, the name to at most 55% of the row, so neither crowds the other out.
                const std::string& map = lanGames[size_t(lan)].announce.map;
                const float gap = 16, mapPx = 1.8f;
                const float nameW = std::min(uiTextWidth(label, 2.4f),
                                             std::max(room * 0.55f, room - gap - uiTextWidth(map, mapPx)));
                const std::string name = uiTextFit(label, 2.4f, nameW);
                blockText(name, r.x + 14, r.y + 9, 2.4f, ink);
                const float mx = r.x + 14 + uiTextWidth(name, 2.4f) + gap;
                blockText(uiTextFit(map, mapPx, r.x + 14 + room - mx), mx, r.y + 13, mapPx,
                          sel ? SDL_Color{200, 210, 228, 255} : SDL_Color{145, 152, 170, 255});
            } else {
                blockText(uiTextFit(label, 2.4f, room), r.x + 14, r.y + 9, 2.4f, ink);
            }
            if (i == 0)   // mark the official default server
                blockText("DEFAULT", r.x + r.w - 110, r.y + 13, 1.6f, {150, 165, 145, 255});
            if (i == kRowLocal)   // this machine hosts it
                blockText("HOST", r.x + r.w - 110, r.y + 13, 1.6f, {150, 165, 145, 255});
            if (lan >= 0) {   // a game heard on the network: LAN and its seats
                const auto& a = lanGames[size_t(lan)].announce;
                const std::string seats = (a.running ? "LIVE " : a.locked ? "LOCK " : "LAN ") + std::to_string(a.players) + "/" +
                                          std::to_string(a.capacity);
                blockText(seats, r.x + r.w - 110, r.y + 13, 1.6f,
                          a.locked ? SDL_Color{230, 200, 120, 255} : SDL_Color{150, 175, 200, 255});
            }
            if (rememberedRow) {   // a remembered server can be forgotten
                SDL_FRect del{r.x + r.w - 104, r.y + 5, 96, r.h - 10};
                SDL_SetRenderDrawColor(ren, 70, 34, 38, 255); SDL_RenderFillRectF(ren, &del);
                SDL_SetRenderDrawColor(ren, 190, 120, 125, 255); SDL_RenderDrawRectF(ren, &del);
                const float tw = uiTextWidth("DELETE", 1.6f);
                blockText("DELETE", del.x + (del.w - tw) / 2, del.y + (del.h - 7 * 1.6f - uiTextDescent(1.6f)) / 2, 1.6f,
                          {240, 215, 215, 255});
                serverDeleteRects[size_t(i)] = del;
            }
            serverRects[size_t(i)] = r;
            ry += rowH;
        };
        drawRow(0, pw - 60);
        drawRow(kRowLocal, pw - 60);
        for (int k = 0; k < int(lanGames.size()); ++k) drawRow(kRowLan + k, pw - 60);
        drawRow(1, pw - 60);
        // NEW SERVER... selected: the address entry field under it.
        serverBoxRect = {0, 0, 0, 0};
        if (serverCustom()) {
            SDL_SetRenderDrawColor(ren, 16, 18, 26, 255);
            SDL_FRect box{x0 + 30, ry, pw - 60, 46}; SDL_RenderFillRectF(ren, &box);
            SDL_SetRenderDrawColor(ren, 120, 140, 180, 255); SDL_RenderDrawRectF(ren, &box);
            const std::string shown = uiTextFitStart(serverText, 3.0f, box.w - 30);
            blockText(shown, box.x + 12, box.y + 14, 3.0f, {230, 235, 245, 255});
            if ((SDL_GetTicks() / 500) % 2 == 0) {   // blinking caret
                float cx = box.x + 12 + uiTextWidth(shown, 3.0f) + 2;
                SDL_SetRenderDrawColor(ren, 230, 235, 245, 255);
                SDL_FRect car{cx, box.y + 12, 3, 22}; SDL_RenderFillRectF(ren, &car);
            }
            serverBoxRect = box;
            ry += 56;
        }
        // The remembered servers: kServerRowsShown at a time, the mouse wheel scrolling
        // them, with a scroll bar beside them once there are more.
        serverListRect = {0, 0, 0, 0};
        if (shownRows) {
            ry += 8;
            const bool scrolls = remembered > kServerRowsShown;
            const float listY = ry, rw = pw - 60 - (scrolls ? 16 : 0);
            for (int k = serverScroll; k < serverScroll + shownRows; ++k) drawRow(rememberedRow0() + k, rw);
            serverListRect = {x0 + 30, listY, pw - 60, float(shownRows) * rowH};
            if (scrolls) {
                SDL_FRect track{x0 + pw - 30 - 10, listY, 10, float(shownRows) * rowH - 6};
                SDL_SetRenderDrawColor(ren, 16, 18, 26, 255); SDL_RenderFillRectF(ren, &track);
                const float th = std::max(20.0f, track.h * float(kServerRowsShown) / float(remembered));
                const float ty = track.y + (track.h - th) * float(serverScroll) / float(remembered - kServerRowsShown);
                SDL_FRect thumb{track.x, ty, track.w, th};
                SDL_SetRenderDrawColor(ren, 110, 125, 165, 255); SDL_RenderFillRectF(ren, &thumb);
            }
        }
        // ---- account: name + password -------------------------------------
        // One pair of fields does both jobs. A name the server has never seen is
        // registered as you sign in, so there is no separate create-account step
        // -- which also means the hint below has to say so, or a new player will
        // sit here looking for a SIGN UP button that does not exist.
        ry += 10;
        // The name and the password side by side, half the panel each.
        const float fieldW = (pw - 60 - 20) / 2;
        auto textField = [&](float fx, const char* label, const std::string& text, bool mask,
                             bool focused, SDL_FRect& out) {
            blockText(label, fx, ry, 1.8f, {170, 178, 195, 255});
            SDL_FRect box{fx, ry + 18, fieldW, 42};
            SDL_SetRenderDrawColor(ren, 16, 18, 26, 255);
            SDL_RenderFillRectF(ren, &box);
            SDL_SetRenderDrawColor(ren, focused ? 150 : 90, focused ? 175 : 100,
                                   focused ? 225 : 130, 255);
            SDL_RenderDrawRectF(ren, &box);
            const float px = 2.8f, adv = 6 * px;
            float tx = box.x + 12;
            const std::string shown = mask ? text : uiTextFitStart(text, px, box.w - 30);
            if (mask) {
                // Draw the password as filled pips rather than glyphs: a real
                // character would be readable over someone's shoulder, and the
                // block font has no bullet.
                SDL_SetRenderDrawColor(ren, 215, 220, 235, 255);
                for (size_t i = 0; i < std::min(text.size(), size_t((box.w - 30) / adv)); ++i) {
                    SDL_FRect pip{tx + float(i) * adv + 1, box.y + 17, px * 3, px * 3};
                    SDL_RenderFillRectF(ren, &pip);
                }
            } else {
                blockText(shown, tx, box.y + (box.h - 7 * px - uiTextDescent(px)) / 2, px, {230, 235, 245, 255});
            }
            if (focused && (SDL_GetTicks() / 500) % 2 == 0) {
                float cx = tx + (mask ? float(std::min(text.size(), size_t((box.w - 30) / adv))) * adv
                                      : uiTextWidth(shown, px) + 2);
                SDL_SetRenderDrawColor(ren, 230, 235, 245, 255);
                SDL_FRect car{cx, box.y + 10, 3, 22}; SDL_RenderFillRectF(ren, &car);
            }
            out = box;
        };
        const bool account = serverAccount();
        textField(x0 + 30, account ? "ACCOUNT NAME" : "PLAYER NAME", loginUser, false, field == 2, loginUserRect);
        textField(x0 + 30 + fieldW + 20, account ? "PASSWORD" : "GAME PASSWORD (OPTIONAL)", loginPass, true, field == 3,
                  loginPassRect);
        ry += 70;
        blockText(account ? "A NEW NAME IS REGISTERED WHEN YOU SIGN IN"
                  : serverLocal() ? "STARTS A SERVER HERE: PLAYERS ON YOUR NETWORK CAN JOIN"
                                  : "A GAME ON YOUR NETWORK: NO ACCOUNT NEEDED",
                  x0 + 30, ry - 2, 1.6f, {140, 152, 138, 255});
        ry += 10;
        // CONNECT / BACK buttons (clicking a row only SELECTS -- connecting is
        // always an explicit action, so a stray click can't fire a connection).
        auto button = [&](float bx, float bw, const char* label, SDL_FRect& out, bool bright) {
            SDL_FRect b{bx, ry + 12, bw, 36};
            SDL_SetRenderDrawColor(ren, bright ? 46 : 30, bright ? 66 : 34, bright ? 100 : 46, 255);
            SDL_RenderFillRectF(ren, &b);
            SDL_SetRenderDrawColor(ren, bright ? 160 : 110, bright ? 185 : 120,
                                   bright ? 235 : 150, 255);
            SDL_RenderDrawRectF(ren, &b);
            const float tw = uiTextWidth(label, 2.2f);
            blockText(label, b.x + (b.w - tw) / 2, b.y + 11, 2.2f,
                      bright ? SDL_Color{230, 238, 250, 255} : SDL_Color{185, 190, 205, 255});
            out = b;
        };
        // Greyed, and deaf to clicks, until canConnect().
        // BACK at the left, CONNECT (START/CONNECT) at the right, as the lobby's footers.
        button(x0 + 30, 150, "BACK", serverBackRect, true);
        button(x0 + pw - 30 - 210, 210, serverLocal() ? "START/CONNECT" : "CONNECT", serverConnectRect, canConnect());
        if (!canConnect()) serverConnectRect = {0, 0, 0, 0};
        // SPECTATE to CONNECT's left, always there; live only for a picked LAN game whose
        // host allows spectators.
        button(x0 + pw - 30 - 210 - 16 - 170, 170, "SPECTATE", serverSpectateRect, canSpectate());
        if (!canSpectate()) serverSpectateRect = {0, 0, 0, 0};
    }

    // The layout unit of SETTINGS, BENCHMARK and LOAD REPLAY: the Options screen's (1x at
    // 1280x720 up to 3x), so they grow with the window as Options does, then lowered when
    // a panel of `w` x `h` at 1x would not fit.
    static float menuUnit(int winW, int winH, float w, float h) {
        const float u = std::clamp(std::min(winW / 1280.0f, winH / 720.0f), 1.0f, 3.0f);
        return std::max(0.4f, std::min({u, winW * 0.95f / w, winH * 0.95f / h}));
    }

    // A panel's BACK button, right-aligned on its footer line (Esc does the same), sized
    // like Options'. Records menuBackRect_ for run(); only one of these panels is up at a time.
    void menuBackButton(float px0, float pw, float pad, float by, float u) {
        int mx = 0, my = 0; SDL_GetMouseState(&mx, &my);
        { float lx, ly; SDL_RenderWindowToLogical(ren, mx, my, &lx, &ly); mx = int(lx); my = int(ly); }
        SDL_FRect r{px0 + pw - pad - 150 * u, by - 6 * u, 150 * u, 32 * u};
        menuBackRect_ = r;
        bool hot = mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h;
        SDL_SetRenderDrawColor(ren, hot ? 90 : 60, hot ? 110 : 66, hot ? 150 : 86, 255);
        SDL_RenderFillRectF(ren, &r);
        SDL_SetRenderDrawColor(ren, hot ? 180 : 90, hot ? 200 : 100, hot ? 240 : 130, 255);
        SDL_RenderDrawRectF(ren, &r);
        const float lw = uiTextWidth("BACK", 2.2f * u);
        blockText("BACK", r.x + (r.w - lw) / 2, r.y + (r.h - 7 * 2.2f * u) / 2, 2.2f * u, {228, 232, 242, 255});
    }

    // The SETTINGS menu overlay, styled like the in-game GAME MENU.
    // Records the button hit-rects in setBtnRect_ for the click handler in run().
    void renderSettingsMenu(int winW, int winH) {
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_FRect dim{0, 0, float(winW), float(winH)};
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 150);
        SDL_RenderFillRectF(ren, &dim);
        const int nBtn = 9;
        const float u = menuUnit(winW, winH, 388, 560);
        const float bw = 320 * u, gap = 16 * u, pad = 34 * u, titlePx = 3.2f * u;
        const float titleH = 7 * titlePx + 22 * u;
        // Buttons shrink on a short window rather than run off it.
        const float bh = std::clamp((float(winH) - 2 * pad - titleH - 44 * u - 24 * u - (nBtn - 1) * gap) / float(nBtn),
                                    30.0f * u, 54.0f * u);
        const float pw = bw + pad * 2;
        const float ph = pad * 2 + titleH + nBtn * bh + (nBtn - 1) * gap + 44 * u;
        const float px0 = (winW - pw) / 2, py0 = (winH - ph) / 2;
        SDL_FRect panel{px0, py0, pw, ph};
        SDL_SetRenderDrawColor(ren, 26, 28, 36, 240); SDL_RenderFillRectF(ren, &panel);
        SDL_SetRenderDrawColor(ren, 120, 130, 160, 255); SDL_RenderDrawRectF(ren, &panel);
        auto tw = [](const std::string& s, float px) { return uiTextWidth(s, px); };
        shadowText("SETTINGS", px0 + (pw - tw("SETTINGS", titlePx)) / 2, py0 + pad, titlePx, {235, 225, 180, 255});
        int mx = 0, my = 0; SDL_GetMouseState(&mx, &my);
        { float lx, ly; SDL_RenderWindowToLogical(ren, mx, my, &lx, &ly); mx = int(lx); my = int(ly); }
        const char* labels[nBtn] = {"GRAPHICS", "CONTROLS", "VOICE CHAT", "BENCHMARK", "LOAD REPLAY", "YOUTUBE STREAMING",
                                    "AUDIO", "USER INTERFACE", "GAME"};
        float by = py0 + pad + titleH;
        for (int i : kSettingsOrder) {
            SDL_FRect r{px0 + pad, by, bw, bh};
            setBtnRect_[i] = r;
            bool hot = mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h;
            SDL_SetRenderDrawColor(ren, hot ? 90 : 60, hot ? 110 : 66, hot ? 150 : 86, 255);
            SDL_RenderFillRectF(ren, &r);
            SDL_SetRenderDrawColor(ren, hot ? 180 : 90, hot ? 200 : 100, hot ? 240 : 130, 255);
            SDL_RenderDrawRectF(ren, &r);
            const float lpx = uiTextFitPx(labels[i], 2.5f * u, bw - 16 * u), lw = tw(labels[i], lpx);
            blockText(labels[i], r.x + (bw - lw) / 2, r.y + (bh - 7 * lpx) / 2, lpx, {228, 232, 242, 255});
            by += bh + gap;
        }
        menuBackButton(px0, pw, pad, by + 8 * u, u);
    }

    // Scan the user's config directory for saved replays, newest first. That is where
    // every human player's and spectator's client records its own .tarep (see
    // GameView::beginGameRecording) -- beside settings.ini -- so the picker lists
    // exactly what this machine has recorded. A recording another client on this
    // profile left unfinished (it crashed or was killed) is finished first, so it is
    // listed too; one still being recorded is locked and left alone.
    //
    // Only what this build can play is listed: a replay plays on the version that recorded
    // it, and a folder a few releases old holds far more of the others (the file's first
    // bytes say which, so no file is read through). The picker says how many it left out.
    void scanReplays() {
        replayFiles_.clear();
        replayLength_.clear();
        replayOthers_ = 0;
        replayScroll_ = 0;
        replayDrag_ = false;
        const std::string dir = ta::replayDir();
        if (dir.empty()) return;
        ta::net::recoverReplayParts(dir);
        std::vector<std::pair<std::filesystem::file_time_type, std::string>> found;
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(ta::u8path(dir), ec)) {
            if (ec) break;
            if (!e.is_regular_file(ec)) continue;
            if (e.path().extension() != ".tarep") continue;
            // UTF-8, as loadReplayFile expects: path::string() is the ANSI code page
            // on Windows, which cannot name a profile folder outside it.
            const auto u8 = e.path().u8string();
            found.push_back({e.last_write_time(ec), std::string(u8.begin(), u8.end())});
        }
        // Newest first: the replay you just played is the one you want to watch.
        std::sort(found.begin(), found.end(),
                  [](const auto& a, const auto& b) { return a.first > b.first; });
        for (auto& f : found) {
            ReplayPeek peek;
            if (!peekReplayFile(f.second, peek)) continue;   // not a replay at all
            if (!peek.playable) { ++replayOthers_; continue; }
            replayLength_.push_back(peek.ticks ? ta::replaybar::timeText(peek.ticks) : std::string());
            replayFiles_.push_back(std::move(f.second));
        }
    }

    // The replay picker. Same shape as the benchmark submenu, but its rows come from
    // the filesystem, so it scrolls and can be empty.
    void renderReplayMenu(int winW, int winH) {
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_FRect dim{0, 0, float(winW), float(winH)};
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 150);
        SDL_RenderFillRectF(ren, &dim);
        const int kRows = kReplayRows;
        const int shown = std::min(kRows, int(replayFiles_.size()) - replayScroll_);
        const int nBtn = std::max(1, shown);
        const float u = menuUnit(winW, winH, 688, 2 * 34 + 7 * 3.2f + 22 + kRows * 54 + 34 + 44);
        const float bw = 620 * u, bh = 44 * u, gap = 10 * u, pad = 34 * u, titlePx = 3.2f * u;
        const float titleH = 7 * titlePx + 22 * u;
        const float pw = bw + pad * 2;
        const float ph = pad * 2 + titleH + nBtn * bh + (nBtn - 1) * gap + 44 * u;
        const float px0 = (winW - pw) / 2, py0 = (winH - ph) / 2;
        SDL_FRect panel{px0, py0, pw, ph};
        SDL_SetRenderDrawColor(ren, 26, 28, 36, 240); SDL_RenderFillRectF(ren, &panel);
        SDL_SetRenderDrawColor(ren, 120, 130, 160, 255); SDL_RenderDrawRectF(ren, &panel);
        auto tw = [](const std::string& t, float px) { return uiTextWidth(t, px); };
        shadowText("LOAD REPLAY", px0 + (pw - tw("LOAD REPLAY", titlePx)) / 2, py0 + pad,
                   titlePx, {235, 225, 180, 255});
        int mx = 0, my = 0; SDL_GetMouseState(&mx, &my);
        { float lx, ly; SDL_RenderWindowToLogical(ren, mx, my, &lx, &ly); mx = int(lx); my = int(ly); }
        for (auto& r : replayBtnRect_) r = SDL_FRect{0, 0, 0, 0};
        float by = py0 + pad + titleH;
        // The scroll bar, in the margin right of the rows: a track the rows' height and a
        // thumb sized to the share on show, dragged, or clicked above/below to page.
        replayTrack_ = replayThumb_ = SDL_FRect{0, 0, 0, 0};
        if (replayMaxTop() > 0) {
            const float listH = kRows * bh + (kRows - 1) * gap;
            replayTrack_ = {px0 + pad + bw + (pad - 10 * u) / 2, by, 10 * u, listH};
            const float th = std::max(28 * u, listH * float(kRows) / float(replayFiles_.size()));
            const float ty = by + (listH - th) * float(replayScroll_) / float(replayMaxTop());
            replayThumb_ = {replayTrack_.x, ty, replayTrack_.w, th};
            SDL_SetRenderDrawColor(ren, 16, 18, 26, 255); SDL_RenderFillRectF(ren, &replayTrack_);
            SDL_SetRenderDrawColor(ren, 70, 78, 96, 255); SDL_RenderDrawRectF(ren, &replayTrack_);
            const bool hotThumb = replayDrag_ || (mx >= replayThumb_.x && mx <= replayThumb_.x + replayThumb_.w &&
                                                  my >= replayThumb_.y && my <= replayThumb_.y + replayThumb_.h);
            SDL_SetRenderDrawColor(ren, hotThumb ? 180 : 120, hotThumb ? 200 : 130, hotThumb ? 240 : 160, 255);
            SDL_RenderFillRectF(ren, &replayThumb_);
        }
        if (replayFiles_.empty()) {
            // Say WHERE they would be, so an empty list is an answer rather than a dead end.
            const std::string m1 = replayOthers_ ? "NO REPLAYS THIS VERSION CAN PLAY" : "NO REPLAYS SAVED YET";
            const std::string m2 = "EVERY GAME YOU PLAY OR WATCH IS SAVED AUTOMATICALLY";
            blockText(m1, px0 + (pw - tw(m1, 2.2f * u)) / 2, by + 6 * u, 2.2f * u, {225, 215, 175, 255});
            blockText(m2, px0 + (pw - tw(m2, 1.5f * u)) / 2, by + 34 * u, 1.5f * u, {150, 155, 175, 255});
            by += bh + gap;   // the message fills the one row the panel keeps for it
        }
        for (int i = 0; i < shown; ++i) {
            const std::string& full = replayFiles_[size_t(replayScroll_ + i)];
            SDL_FRect r{px0 + pad, by, bw, bh};
            replayBtnRect_[i] = r;
            bool hot = mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h;
            SDL_SetRenderDrawColor(ren, hot ? 90 : 60, hot ? 110 : 66, hot ? 150 : 86, 255);
            SDL_RenderFillRectF(ren, &r);
            SDL_SetRenderDrawColor(ren, hot ? 180 : 90, hot ? 200 : 100, hot ? 240 : 130, 255);
            SDL_RenderDrawRectF(ren, &r);
            // The file's own name (its own capitals under MODERN), cut to the button, and the
            // game's length at the right: what tells an evening's game from a minute's test.
            const float lpx = 1.9f * u;
            const std::string& length = replayLength_[size_t(replayScroll_ + i)];
            const float lengthW = length.empty() ? 0 : tw(length, lpx) + 16 * u;
            const std::string name = uiTextFit(std::filesystem::path(full).stem().string(), lpx, bw - 24 * u - lengthW);
            blockText(name, r.x + 12 * u, r.y + (bh - 7 * lpx) / 2, lpx, {228, 232, 242, 255});
            if (!length.empty())
                blockText(length, r.x + bw - 12 * u - tw(length, lpx), r.y + (bh - 7 * lpx) / 2, lpx, {190, 196, 214, 255});
            by += bh + gap;
        }
        if (!replayError_.empty()) {
            // The loader's message in its own case, like the server's sentences.
            const std::string e = uiTextFit(replayError_, 1.6f * u, pw - pad * 2);
            blockText(e, px0 + (pw - tw(e, 1.6f * u)) / 2, by + 2 * u, 1.6f * u, {235, 130, 110, 255});
            by += 22 * u;
        }
        if (int(replayFiles_.size()) > kRows)
            shadowText(std::to_string(replayScroll_ + 1) + "-" + std::to_string(replayScroll_ + shown) + " OF " +
                       std::to_string(replayFiles_.size()),
                       px0 + pad, by + 8 * u, 1.8f * u, {150, 155, 175, 255});
        if (replayOthers_) {
            // Under the count, left of BACK: the replays of other versions, which cannot play here.
            const std::string others = std::to_string(replayOthers_) + (replayOthers_ == 1 ? " FROM ANOTHER VERSION NOT SHOWN"
                                                                                       : " FROM OTHER VERSIONS NOT SHOWN");
            const float opx = 1.5f * u;
            const std::string fit = uiTextFit(others, opx, bw - 160 * u);
            blockText(fit, px0 + pad, by + (int(replayFiles_.size()) > kRows ? 31 : 10) * u, opx, {150, 155, 175, 255});
        }
        menuBackButton(px0, pw, pad, by + 8 * u, u);
    }

    // Benchmark submenu: the PATHFINDING and SPEED choices over the spawn-rate levels.
    // Records benchPathRect_, benchSpeedRect_ and benchBtnRect_ for run().
    void renderBenchMenu(int winW, int winH, const Settings* settings) {
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_FRect dim{0, 0, float(winW), float(winH)};
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 150);
        SDL_RenderFillRectF(ren, &dim);
        const int nBtn = 6;
        const float u = menuUnit(winW, winH, 628, 2 * 34 + 7 * 3.2f + 22 + 2 * 62 + nBtn * 54 + 34);
        const float bw = 560 * u, bh = 44 * u, gap = 10 * u, pad = 34 * u, titlePx = 3.2f * u;
        const float titleH = 7 * titlePx + 22 * u;
        const float pathH = bh + 18 * u;   // a choice row (PATHFINDING, SPEED) and the space that sets it apart
        const float pw = bw + pad * 2;
        const float ph = pad * 2 + titleH + 2 * pathH + nBtn * bh + (nBtn - 1) * gap + 44 * u;
        const float px0 = (winW - pw) / 2, py0 = (winH - ph) / 2;
        SDL_FRect panel{px0, py0, pw, ph};
        SDL_SetRenderDrawColor(ren, 26, 28, 36, 240); SDL_RenderFillRectF(ren, &panel);
        SDL_SetRenderDrawColor(ren, 120, 130, 160, 255); SDL_RenderDrawRectF(ren, &panel);
        auto tw = [](const std::string& s, float px) { return uiTextWidth(s, px); };
        shadowText("BENCHMARK", px0 + (pw - tw("BENCHMARK", titlePx)) / 2, py0 + pad, titlePx, {235, 225, 180, 255});
        int mx = 0, my = 0; SDL_GetMouseState(&mx, &my);
        { float lx, ly; SDL_RenderWindowToLogical(ren, mx, my, &lx, &ly); mx = int(lx); my = int(ly); }
        const char* labels[nBtn] = {
            "LOW  -  1 UNIT / FACTION / 1S", "MEDIUM  -  EVERY 0.5S", "HIGH  -  EVERY 0.25S",
            "VERY HIGH  -  EVERY 0.125S", "ABSURD  -  EVERY 0.0625S",
            "EXTRA ABSURD  -  EVERY 0.03125S"};
        float by = py0 + pad + titleH;
        // A labelled row of choices sharing its width; the picked one is lit.
        const float rowPx = 1.9f * u, rowLabelW = std::max(tw("PATHFINDING", rowPx), tw("SPEED", rowPx)) + 16 * u;
        auto choiceRow = [&](const char* name, SDL_FRect* rects, int count, auto label, auto picked) {
            const float choiceW = (bw - rowLabelW - (count - 1) * gap) / count;
            blockText(name, px0 + pad, by + (bh - 7 * rowPx) / 2, rowPx, {205, 210, 225, 255});
            for (int i = 0; i < count; ++i) {
                SDL_FRect r{px0 + pad + rowLabelW + i * (choiceW + gap), by, choiceW, bh};
                rects[i] = r;
                const bool on = picked(i);
                bool hot = mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h;
                if (on) SDL_SetRenderDrawColor(ren, 122, 104, 52, 255);
                else SDL_SetRenderDrawColor(ren, hot ? 90 : 60, hot ? 110 : 66, hot ? 150 : 86, 255);
                SDL_RenderFillRectF(ren, &r);
                if (on) SDL_SetRenderDrawColor(ren, 235, 225, 180, 255);
                else SDL_SetRenderDrawColor(ren, hot ? 180 : 90, hot ? 200 : 100, hot ? 240 : 130, 255);
                SDL_RenderDrawRectF(ren, &r);
                const char* text = label(i);
                blockText(text, r.x + (choiceW - tw(text, rowPx)) / 2, r.y + (bh - 7 * rowPx) / 2, rowPx,
                          on ? SDL_Color{255, 245, 205, 255} : SDL_Color{190, 196, 212, 255});
            }
            by += pathH;
        };
        const auto path = settings ? settings->benchmarkPathfinding : sim::PathfindingMode::Retail;
        const int speed = settings ? settings->benchmarkSpeed : 10;
        choiceRow("PATHFINDING", benchPathRect_, 2, [](int i) { return benchmarkPathLabel(kBenchmarkPaths[i]); },
                  [&](int i) { return kBenchmarkPaths[i] == path; });
        choiceRow("SPEED", benchSpeedRect_, 3, [](int i) { return benchmarkSpeedLabel(kBenchmarkSpeeds[i]); },
                  [&](int i) { return kBenchmarkSpeeds[i] == speed; });
        for (int i = 0; i < nBtn; ++i) {
            SDL_FRect r{px0 + pad, by, bw, bh};
            benchBtnRect_[i] = r;
            bool hot = mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h;
            SDL_SetRenderDrawColor(ren, hot ? 90 : 60, hot ? 110 : 66, hot ? 150 : 86, 255);
            SDL_RenderFillRectF(ren, &r);
            SDL_SetRenderDrawColor(ren, hot ? 180 : 90, hot ? 200 : 100, hot ? 240 : 130, 255);
            SDL_RenderDrawRectF(ren, &r);
            const float lpx = uiTextFitPx(labels[i], 1.9f * u, bw - 16 * u), lw = tw(labels[i], lpx);
            blockText(labels[i], r.x + (bw - lw) / 2, r.y + (bh - 7 * lpx) / 2, lpx, {228, 232, 242, 255});
            by += bh + gap;
        }
        menuBackButton(px0, pw, pad, by + 8 * u, u);
    }

    // A click on the PATHFINDING row picks that pathfinder for this and later runs and
    // starts nothing. True when the click landed on the row.
    bool pickBenchPath(float x, float y, Settings* settings) {
        if (!settings) return false;
        for (int i = 0; i < 2; ++i) {
            const SDL_FRect& r = benchPathRect_[i];
            if (x < r.x || x > r.x + r.w || y < r.y || y > r.y + r.h) continue;
            if (settings->benchmarkPathfinding != kBenchmarkPaths[i]) {
                settings->benchmarkPathfinding = kBenchmarkPaths[i];
                saveSettings(*settings);
            }
            return true;
        }
        return false;
    }

    // A click on the SPEED row picks NORMAL, +10 or +100 for this and later runs and
    // starts nothing. True when the click landed on the row.
    bool pickBenchSpeed(float x, float y, Settings* settings) {
        if (!settings) return false;
        for (int i = 0; i < 3; ++i) {
            const SDL_FRect& r = benchSpeedRect_[i];
            if (x < r.x || x > r.x + r.w || y < r.y || y > r.y + r.h) continue;
            if (settings->benchmarkSpeed != kBenchmarkSpeeds[i]) {
                settings->benchmarkSpeed = kBenchmarkSpeeds[i];
                saveSettings(*settings);
            }
            return true;
        }
        return false;
    }

#ifndef NDEBUG
    // TA_BENCH_MENU_TEST: the Benchmark screen's PATHFINDING and SPEED rows, clicked where it is
    // drawn, checking the settings FILE after each click. The file must be named by
    // TA_SETTINGS_FILE, never the player's (see testDataFolder).
    void testBenchPath(const Settings& current, int width, int height) {
        auto check = [](bool ok, const std::string& message) {
            if (!ok) throw std::runtime_error("benchmark pathfinding: " + message);
        };
        const char* file = devEnv("TA_SETTINGS_FILE");
        check(file && *file && settingsPath() == file, "TA_SETTINGS_FILE must name a scratch settings file");
        Settings s = current;
        check(s.benchmarkPathfinding == sim::PathfindingMode::Retail, "a new profile starts on Retail");
        renderBenchMenu(width, height, &s);
        auto click = [&](const SDL_FRect& r) { return pickBenchPath(r.x + r.w / 2, r.y + r.h / 2, &s); };
        auto apart = [](const SDL_FRect& a, const SDL_FRect& b) {
            return a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
        };
        for (const SDL_FRect& p : benchPathRect_) {
            check(p.w > 0 && p.h > 0, "the row is drawn");
            for (const SDL_FRect& b : benchBtnRect_) check(apart(p, b), "the row clears the intensity buttons");
            check(apart(p, menuBackRect_), "the row clears BACK");
        }
        check(click(benchPathRect_[1]) && s.benchmarkPathfinding == sim::PathfindingMode::Legion,
              "clicking LEGION picks it");
        check(loadSettings().benchmarkPathfinding == sim::PathfindingMode::Legion, "the pick is saved");
        check(!click(benchBtnRect_[0]) && s.benchmarkPathfinding == sim::PathfindingMode::Legion,
              "an intensity button is not the row");
        check(click(benchPathRect_[0]) && s.benchmarkPathfinding == sim::PathfindingMode::Retail,
              "clicking RETAIL picks it");
        check(loadSettings().benchmarkPathfinding == sim::PathfindingMode::Retail, "Retail is saved too");
        // SPEED: +10 by default; NORMAL and +10 are picked and saved; the row clears the others.
        auto speedClick = [&](const SDL_FRect& r) { return pickBenchSpeed(r.x + r.w / 2, r.y + r.h / 2, &s); };
        check(s.benchmarkSpeed == 10, "a new profile starts at +10");
        for (const SDL_FRect& p : benchSpeedRect_) {
            check(p.w > 0 && p.h > 0, "the SPEED row is drawn");
            for (const SDL_FRect& q : benchPathRect_) check(apart(p, q), "the SPEED row clears PATHFINDING");
            for (const SDL_FRect& b : benchBtnRect_) check(apart(p, b), "the SPEED row clears the intensity buttons");
            check(apart(p, menuBackRect_), "the SPEED row clears BACK");
        }
        check(!speedClick(benchPathRect_[0]) && s.benchmarkSpeed == 10, "a PATHFINDING choice is not the SPEED row");
        check(speedClick(benchSpeedRect_[0]) && s.benchmarkSpeed == 0, "clicking NORMAL picks it");
        check(loadSettings().benchmarkSpeed == 0, "NORMAL is saved");
        check(speedClick(benchSpeedRect_[2]) && s.benchmarkSpeed == 100, "clicking +100 picks it");
        check(loadSettings().benchmarkSpeed == 100, "+100 is saved");
        check(speedClick(benchSpeedRect_[1]) && s.benchmarkSpeed == 10, "clicking +10 picks it");
        check(loadSettings().benchmarkSpeed == 10, "+10 is saved too");
        std::puts("PASS: Benchmark pathfinding row picks and saves");
    }
#endif

    void screenshot(int winW, int winH, const std::string& path) {
        std::vector<uint8_t> px(size_t(winW) * size_t(winH) * 4);
        if (SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_ABGR8888, px.data(), winW * 4) == 0)
            png::write(path, winW, winH, px);
    }

};

MainMenu::MainMenu(SDL_Renderer* ren, const hpi::Vfs& vfs, std::string install)
    : d_(new Impl(ren, vfs, std::move(install))) { d_->load(); }
MainMenu::~MainMenu() { delete d_; }

void MainMenu::setFailure(const SessionFailure& failure) { d_->pendingFailure = failure; }
void MainMenu::reopenConnect(const std::string& server) { d_->reopenConnect_ = server; d_->reopenPending_ = true; }
void MainMenu::openOnly(Choice door) { d_->openOnly_ = door; }
void MainMenu::setDataFolder(DataFolderRow row) { d_->dataFolder_ = std::move(row); }
void MainMenu::setVoice(VoiceEngine* voice) { d_->voice_ = voice; }

MainMenu::Choice MainMenu::run(const std::string& shotPath, std::string* serverOut,
                               MenuMusic* music, Settings* settings, Streaming* streaming) {
    if (settings) d_->applyArtSettings(*settings);
    d_->sfx_.settings = settings;   // clicks follow the MASTER / SOUND EFFECTS levels
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(d_->ren, &w, &h);

#ifndef NDEBUG
    if (settings && ta::devFlag("TA_GUI_SMOOTH_TEST")) d_->testSmoothArt(*settings, w, h);
    if (settings && ta::devFlag("TA_OPTIONS_DATADIR_TEST")) d_->testDataFolder(*settings, w, h);
    if (settings && ta::devFlag("TA_OPTIONS_CCD_TEST")) d_->testCcdOptions(*settings, w, h);
    if (settings && ta::devFlag("TA_BENCH_MENU_TEST")) d_->testBenchPath(*settings, w, h);
#endif

#ifndef NDEBUG
    // TA_MENU_PICK=singleplayer|benchmark|campaign:<stem>: the FIRST visit picks that
    // with no input, so a headless harness can drive a menu launch -- and a failed
    // one back here, which a --shot then captures (the menu_launch_failure test).
    static bool menuPicked = false;
    if (const char* pick = ta::devEnv("TA_MENU_PICK"); pick && *pick && !menuPicked) {
        menuPicked = true;
        const std::string p = pick;
        if (p == "singleplayer") return Choice::SinglePlayer;
        // lanhost:<name>[:<game password>] = LOCAL SERVER + START/CONNECT;
        // lanjoin:<name>[:<game password>]@<address> = a LAN game picked from the list
        // (its tcp:// address), for the LAN tests.
        auto namePass = [&](const std::string& text) {
            const size_t colon = text.find(':');
            d_->loginUser = text.substr(0, colon);
            d_->loginPass = colon == std::string::npos ? std::string() : text.substr(colon + 1);
        };
        if (p.rfind("lanhost:", 0) == 0) {
            namePass(p.substr(8)); d_->chosenConnect_ = Connect::LanHost;
            return Choice::Multiplayer;
        }
        // connect:<name>:<password>@<address> = CONNECT to a typed server address.
        if (p.rfind("connect:", 0) == 0 && p.find('@') != std::string::npos && p.find(':', 8) < p.find('@')) {
            const size_t colon = p.find(':', 8), at = p.find('@');
            d_->loginUser = p.substr(8, colon - 8); d_->loginPass = p.substr(colon + 1, at - colon - 1);
            d_->chosenConnect_ = Connect::Server;
            if (serverOut) *serverOut = p.substr(at + 1);
            return Choice::Multiplayer;
        }
        // lanwatch:<name>[:<game password>]@<address> = SPECTATE on a LAN game.
        if (p.rfind("lanwatch:", 0) == 0 && p.find('@') != std::string::npos) {
            namePass(p.substr(9, p.find('@') - 9)); d_->chosenConnect_ = Connect::LanSpectate;
            if (serverOut) *serverOut = "tcp://" + p.substr(p.find('@') + 1);
            return Choice::Multiplayer;
        }
        if (p.rfind("lanjoin:", 0) == 0 && p.find('@') != std::string::npos) {
            namePass(p.substr(8, p.find('@') - 8)); d_->chosenConnect_ = Connect::LanJoin;
            if (serverOut) *serverOut = "tcp://" + p.substr(p.find('@') + 1);
            return Choice::Multiplayer;
        }
        if (p == "benchmark") { d_->chosenBenchmark_ = 1; return Choice::Benchmark; }
        if (p.rfind("campaign:", 0) == 0) { d_->chosenMission_ = p.substr(9); return Choice::Campaign; }
        // restart:<folder> = Options' GAME DATA FOLDER pick + RESTART NOW, so the
        // client_restart test can drive the real relaunch (main clears this pick first).
        if (p.rfind("restart:", 0) == 0) {
            const std::string folder = p.substr(8);
            saveDataFolderSetting(folder, hpi::rootManifest(ta::u8path(folder)));
            return Choice::Restart;
        }
    }
#endif
    // Returning from a failed launch: reopen the screen it was picked from with the
    // reason shown, so the player lands back where they were, not at a bare menu --
    // and never in the server dialog for a launch that was not multiplayer.
    if (d_->pendingFailure) d_->applyFailure(std::exchange(d_->pendingFailure, {}), settings);
    if (std::exchange(d_->reopenPending_, false)) {
        d_->openServerSelect(settings);
        const auto at = std::find(d_->serverItems.begin(), d_->serverItems.end(), d_->reopenConnect_);
        if (at != d_->serverItems.end()) {   // its display row (CUSTOM sits second)
            const int i = int(at - d_->serverItems.begin());
            d_->setServerSel(i == 0 ? 0 : d_->rememberedRow0() + i - 1);
        }
    }

    const Choice only = std::exchange(d_->openOnly_, Choice::None);
    if (only == Choice::Multiplayer && !d_->serverSelect) d_->openServerSelect(settings);
    else if (only == Choice::Options && settings) d_->settingsMenu_ = true;
    else if (only == Choice::Campaign && settings)   // the campaign picker
        d_->campaign_ = std::make_unique<CampaignScreen>(d_->ren, d_->vfs, *settings, 0,
            [this](const std::string& sound) { d_->sfx_.play(sound); });

    if (!shotPath.empty()) {
        d_->render(w, h);
        // A failure handed to this visit: capture the screen it reopened.
        if (d_->serverSelect) d_->renderServerSelect(w, h);
        if (d_->settingsMenu_) d_->renderSettingsMenu(w, h);
        if (d_->replayMenu_) d_->renderReplayMenu(w, h);
        if (d_->benchMenu_) d_->renderBenchMenu(w, h, settings);
        if (d_->campaign_) d_->campaign_->render(w, h);
        d_->renderNotice(w, h);
        // Debug: TA_SHOT_CAMPAIGN captures the campaign picker overlay for tests.
        if (const char* sc = settings ? ta::devEnv("TA_SHOT_CAMPAIGN") : nullptr) {
            int tab = std::atoi(sc);   // TA_SHOT_CAMPAIGN=1 -> Iron Plague tab
            Settings tmp = *settings;
            // Mark a mix of Iron Plague missions completed so the shot shows DONE + PLAY
            // rows and the next-up highlight (nothing is locked either way).
            if (tab == 1)
                for (int i = 0; i < 12; ++i) tmp.campaignCompleted["the iron plague"].insert(i);
            // TA data (the any-mission screen, tab = side): Arm Campaign's first six
            // missions done (0), Core Campaign's first three (1).
            if (tab == 0)
                for (int i = 0; i < 6; ++i) tmp.campaignCompleted["arm campaign"].insert(i);
            if (tab == 1)
                for (int i = 0; i < 3; ++i) tmp.campaignCompleted["core campaign"].insert(i);
            CampaignScreen cs(d_->ren, d_->vfs, tmp, tab);
            cs.render(w, h);
        }
        // Debug: TA_SHOT_SERVER captures the CONNECT dropdown (2 = CUSTOM selected,
        // showing the address field; 3 = failed-connect error shown); seeds sample
        // remembered servers if none saved.
        if (settings && ta::devEnv("TA_SHOT_SERVER")) {
            Settings tmp = *settings;
            if (tmp.knownServers.empty())
                tmp.knownServers = {"192.168.1.50:7677", "example.dyndns.org"};
            d_->openServerSelect(&tmp);
            int m = std::atoi(ta::devEnv("TA_SHOT_SERVER"));
            if (m == 2) d_->setServerSel(1);   // CUSTOM view
            if (m == 3) d_->serverError = "COULD NOT CONNECT TO TA.PGNET.US";
            if (m == 4) {   // signed-in state: name filled, password part-typed
                d_->loginUser = "aldric"   /* the user guide's picture */;
                d_->loginPass = "hunter2hunter";
                d_->field = 3;
            }
            if (m == 5) {   // the server refused the password
                d_->loginUser = "curtis";
                d_->serverError = "that password is not right";
                d_->field = 3;
            }
            if (m == 6 || m == 7) {   // listen 2.5 s for LAN games; 7 picks the first one heard
                d_->loginUser = "curtis";
                for (int k = 0; k < 25; ++k) { d_->pollLan(); SDL_Delay(100); }
                d_->setServerSel(m == 7 && !d_->lanGames.empty() ? Impl::kRowLan : Impl::kRowLocal);
            }
            d_->renderServerSelect(w, h);
        }
        if (streaming && ta::devEnv("TA_SHOT_STREAM")) {
            SDL_Event event{}; event.type=SDL_KEYDOWN; event.key.keysym.sym=SDLK_F9;
            streaming->input(event,w,h);
            streaming->waitKeyStore(3000);   // show the REMEMBER KEY row settled, not CHECKING
            streaming->draw(w,h);
        }
        // Debug: TA_SHOT_OPTIONS captures the Options screen as this launch opens it
        // (its GAME DATA FOLDER row free, or greyed by --data / the launch folder).
        // TA_SHOT_OPTIONS=audio[:<wheel steps>] captures the AUDIO page instead, scrolled.
        if (const char* opt = ta::devEnv("TA_SHOT_OPTIONS"); settings && opt && std::string(opt).rfind("audio", 0) == 0) {
            OptionsScreen o(d_->ren, *settings, [] {}, [] {}, music::sideTracks(d_->vfs), 2);
            o.render(w, h);
            const char* colon = std::strchr(opt, ':');
            for (int k = colon ? std::atoi(colon + 1) : 0; k > 0; --k) {
                SDL_Event wheel{}; wheel.type = SDL_MOUSEWHEEL; wheel.wheel.y = -1;
                o.input(wheel, w, h);
            }
            o.render(w, h);
        } else if (settings && ta::devFlag("TA_SHOT_OPTIONS") && std::string(ta::devEnv("TA_SHOT_OPTIONS")) == "controls") {
            HotkeysScreen hk(d_->ren, *settings, [] {}, [] {});
            hk.render(w, h);
        } else if (settings && ta::devFlag("TA_SHOT_OPTIONS")) {   // =graphics|interface|voice|controls|game (default)
            const std::string page = ta::devEnv("TA_SHOT_OPTIONS");
            OptionsScreen o = page == "voice"
                ? OptionsScreen(d_->ren, *settings, [] {}, [] {}, VoicePageHooks{}, {})
                : OptionsScreen(d_->ren, *settings, [] {}, [] {}, 2, {}, {}, d_->dataFolder_,
                                page == "graphics" ? OptionsPage::Graphics : page == "interface" ? OptionsPage::Interface
                                                                                                 : OptionsPage::Game);
            o.render(w, h);
            if (const char* hover = ta::devEnv("TA_SHOT_HOVER")) {   // =x,y: the pointer there (hover help)
                SDL_Event m{}; m.type = SDL_MOUSEMOTION;
                m.motion.x = std::atoi(hover);
                if (const char* comma = std::strchr(hover, ',')) m.motion.y = std::atoi(comma + 1);
                o.input(m, w, h);
                o.render(w, h);
            }
        }
        // Debug: TA_SHOT_MENU=settings|benchmark|replay captures that panel.
        if (const char* m = ta::devEnv("TA_SHOT_MENU")) {
            const std::string which = m;
            if (which == "settings") d_->renderSettingsMenu(w, h);
            else if (which == "benchmark") d_->renderBenchMenu(w, h, settings);
            else if (which == "replay") { d_->scanReplays(); d_->renderReplayMenu(w, h); }
        }
        d_->screenshot(w, h, shotPath);
        // Debug: TA_SHOT_RESULT captures the victory result screen (saves to its path).
        if (settings && ta::devEnv("TA_SHOT_RESULT"))
            ResultScreen::run(d_->ren, d_->vfs, true, "MISSION 1", true, settings, nullptr);
        return Choice::None;
    }

    // Drop any mouse events queued by the previous screen. Returning here from the
    // lobby's MAIN MENU button (which fires on mouse-DOWN) leaves its matching
    // mouse-UP in the queue; without this it would land as a phantom click on the
    // screen opened here.
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_MOUSEBUTTONDOWN, SDL_MOUSEBUTTONUP);

    // Front-end mouse cursor: the same retail art as in-game. Load once, then hide the OS
    // arrow while the menu draws its own; if the art is missing, show the OS arrow as a
    // fallback (a prior screen may have hidden it). We deliberately never restore the OS
    // arrow on teardown -- both the menu and the game keep it hidden and draw a custom
    // cursor, so restoring on a transition only flashes the arrow during the next
    // screen's load; window destruction returns the desktop cursor at app exit.
    // The menu owns its OWN CursorSet -- the game's warmCursors() does nothing for it --
    // so this load must happen here, before the loop, and hand over the settings so the
    // hardware reconstruction does not land on the first menu frame.
    if (!d_->cursorsInit_) {
        d_->cursorsInit_ = true;
        d_->cursors_.load(d_->ren, d_->vfs, settings);
    }
    SDL_ShowCursor(d_->cursors_.ok() ? SDL_DISABLE : SDL_ENABLE);

    // A screen opened from SETTINGS (Options, Controls, Voice Chat, Benchmark, YouTube
    // Streaming) goes back to SETTINGS on BACK / Esc, as LOAD REPLAY does.
    bool fromSettings = false;
    auto openGeneralOptions = [&](OptionsPage page) {
        d_->options_ = std::make_unique<OptionsScreen>(d_->ren, *settings,
            [this, ren = d_->ren, music, settings, fsWas = settings->fullscreen,
             vsWas = settings->vsync]() mutable {
                if (music) music->setVolume(settings->masterVol, settings->bgmVol);
                d_->applyArtSettings(*settings);   // incl. DEFAULTS
                // onChange fires on EVERY control tweak (a volume-slider drag
                // fires it many times a second). ANY window/renderer reconfigure
                // here re-commits the Wayland surface -- which rescales it and
                // drops pointer-button events, so later clicks miss or die. Touch
                // the surface ONLY when that display setting actually changed since
                // this Options screen opened. (Compare the VALUE, not
                // SDL_GetWindowFlags, which is unreliable on Wayland.)
                if (settings->fullscreen != fsWas) {
                    if (SDL_Window* wnd = SDL_RenderGetWindow(ren))
                        ta::applyFullscreen(wnd, settings->fullscreen);
                    fsWas = settings->fullscreen;
                }
                if (settings->vsync != vsWas) {
                    SDL_RenderSetVSync(ren, settings->vsync ? 1 : 0);
                    vsWas = settings->vsync;
                }
            },
            [settings] { saveSettings(*settings); }, 0, [] {},
            [music] { if (music) music->reopen(); },   // live output-device switch
            d_->dataFolder_, page);
    };

    PresentationPacer streamPacer;
    for (;;) {
        if (ta::termRequested()) return Choice::Exit;   // SIGTERM/SIGINT -> quit the app
        // Every screen of this menu is closed (the one TA's title screen handed over with
        // openOnly(), or the one a failed launch reopened): back to TA's title screen.
        // This menu has nothing of its own to show under them.
        if (!d_->serverSelect && !d_->settingsMenu_ && !d_->replayMenu_ &&
            !d_->benchMenu_ && !d_->options_ && !d_->hotkeys_ && !d_->campaign_ && d_->notice_.empty() &&
            !(streaming && streaming->shown()))
            return Choice::None;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) continue;   // ignore the WM close button; EXIT is on TA's title screen
            // TOGGLE FULLSCREEN (F11 by default) works on every screen.
            if (settings && toggleFullscreenKey(e, settings->hotkeys, settings->fullscreen)) {
                saveSettings(*settings);
                continue;
            }
            // Mouse events arrive in window points; our hit-rects are in output pixels.
            // Map with SDL_RenderWindowToLogical -- reliable on Wayland fractional scaling,
            // where the size getters report window==drawable yet pointer events are in a
            // smaller logical space. Without this, after a game re-commits the surface at a
            // non-1:1 scale, what's drawn no longer matches where clicks land. Mirrors the
            // in-game input path (main.cpp).
            if (e.type == SDL_MOUSEMOTION) {
                float lx, ly;
                SDL_RenderWindowToLogical(d_->ren, e.motion.x, e.motion.y, &lx, &ly);
                e.motion.x = int(lx); e.motion.y = int(ly);
            } else if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) {
                float lx, ly;
                SDL_RenderWindowToLogical(d_->ren, e.button.x, e.button.y, &lx, &ly);
                e.button.x = int(lx); e.button.y = int(ly);
            }

            if (streaming && streaming->input(e, w, h)) {
                if (fromSettings && !streaming->shown()) { fromSettings = false; d_->settingsMenu_ = true; }
                continue;
            }
            if (!d_->notice_.empty()) {   // launch-failure notice: the next press dismisses it
                if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_KEYDOWN) d_->notice_.clear();
                continue;
            }
            if (d_->serverSelect) {   // multiplayer: server + account sign-in
                auto connect = [&](bool spectate = false) -> bool {
                    std::string sv = d_->serverChoice();
                    if (sv.empty() && !d_->serverLocal()) return false;   // empty custom field: stay
                    // Check the account locally before spending a round trip on it,
                    // and say the same things the server would.
                    std::string why;
                    if (!ta::auth::validUsername(d_->loginUser, &why)) {
                        d_->serverError = d_->loginUser.empty() ? "enter an account name" : why;
                        d_->field = 2;
                        return false;
                    }
                    if (d_->serverAccount() && d_->loginPass.empty()) {
                        d_->serverError = "enter your password";
                        d_->field = 3;
                        return false;
                    }
                    d_->chosenConnect_ = d_->serverLocal() ? MainMenu::Connect::LanHost
                                       : d_->serverAccount() ? MainMenu::Connect::Server
                                       : spectate ? MainMenu::Connect::LanSpectate : MainMenu::Connect::LanJoin;
                    SDL_StopTextInput();
                    if (serverOut) *serverOut = sv;
                    return true;
                };
                if (e.type == SDL_TEXTINPUT) {
                    std::string* f = d_->activeField();
                    for (const char* p = e.text.text; f && *p; ++p) {
                        unsigned char ch = (unsigned char)*p;
                        // Each field takes only what it can legitimately hold: an
                        // address, an account name (auth.h's rules), or a password
                        // (any printable character, since nothing parses it).
                        if (d_->field == 1) {
                            if (f->size() < 64 &&
                                (std::isalnum(ch) || ch == '.' || ch == ':' || ch == '-'))
                                *f += char(ch);
                        } else if (d_->field == 2) {
                            // 16 at most: the name a room and the game show (accounts may
                            // be 20 long; the multiplayer screens fit 16).
                            if (f->size() < std::min<size_t>(16, ta::auth::kMaxUsername) &&
                                (std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.'))
                                *f += char(ch);
                        } else {
                            if (f->size() < ta::auth::kMaxPassword && ch >= 0x20 && ch < 0x7f)
                                *f += char(ch);
                        }
                    }
                } else if (e.type == SDL_KEYDOWN) {
                    SDL_Keycode k = e.key.keysym.sym;
                    const bool shift = (e.key.keysym.mod & KMOD_SHIFT) != 0;
                    if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && d_->canConnect()) {
                        d_->sfx_.play(menuclick::kOk);
                        if (connect()) return Choice::Multiplayer;
                    }
                    // UP/DOWN still walk the server list; TAB walks the text fields,
                    // which is what a keyboard user reaches for between name and
                    // password.
                    if (k == SDLK_UP) d_->stepServerSel(-1);
                    if (k == SDLK_DOWN) d_->stepServerSel(+1);
                    if (k == SDLK_TAB) d_->cycleField(shift ? -1 : 1);
                    if (k == SDLK_ESCAPE) {
                        d_->sfx_.play(menuclick::kBack);
                        d_->serverSelect = false;
                        ta::crypto::wipe(d_->loginPass);
                        SDL_StopTextInput();
                    }
                    if (k == SDLK_BACKSPACE) {
                        if (std::string* f = d_->activeField(); f && !f->empty()) f->pop_back();
                    }
                } else if (e.type == SDL_MOUSEWHEEL) {   // scroll the remembered servers
                    int mx = 0, my = 0;
                    SDL_GetMouseState(&mx, &my);
                    const auto& r = d_->serverListRect;
                    if (r.w > 0 && mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h)
                        d_->serverScroll -= e.wheel.y;   // clamped as it draws
                } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                    float mx = float(e.button.x), my = float(e.button.y);
                    auto in = [&](const SDL_FRect& r) {
                        return r.w > 0 && mx >= r.x && mx <= r.x + r.w &&
                               my >= r.y && my <= r.y + r.h;
                    };
                    // Rows only SELECT; connecting is the explicit button (or ENTER).
                    // A remembered row's DELETE forgets that server instead.
                    bool deleted = false;
                    for (size_t i = 0; i < d_->serverDeleteRects.size(); ++i)
                        if (in(d_->serverDeleteRects[i])) {
                            d_->sfx_.play(menuclick::kOk);
                            d_->deleteServer(int(i), settings);
                            deleted = true;
                            break;
                        }
                    if (!deleted)
                        for (size_t i = 0; i < d_->serverRects.size(); ++i)
                            if (in(d_->serverRects[i])) { d_->setServerSel(int(i)); break; }
                    if (in(d_->serverBoxRect)) {
                        d_->setServerSel(1);   // focus the field
                        d_->field = 1;
                    }
                    if (in(d_->loginUserRect)) d_->field = 2;
                    if (in(d_->loginPassRect)) d_->field = 3;
                    if (in(d_->serverConnectRect)) {
                        d_->sfx_.play(menuclick::kOk);
                        if (connect()) return Choice::Multiplayer;
                    }
                    if (in(d_->serverSpectateRect)) {
                        d_->sfx_.play(menuclick::kOk);
                        if (connect(true)) return Choice::Multiplayer;
                    }
                    if (in(d_->serverBackRect)) {
                        d_->sfx_.play(menuclick::kBack);
                        d_->serverSelect = false;
                        ta::crypto::wipe(d_->loginPass);
                        SDL_StopTextInput();
                    }
                }
                continue;   // swallow everything else while the dropdown is open
            }

            if (d_->hotkeys_) {   // hotkey overlay sits on top of Options
                if (d_->hotkeys_->input(e, w, h)) {   // BACK / Esc -> Options, or SETTINGS
                    d_->hotkeys_.reset();
                    if (fromSettings && !d_->options_) { fromSettings = false; d_->settingsMenu_ = true; }
                }
                continue;
            }
            if (d_->options_) {   // Options overlay is up: route everything to it
                if (d_->options_->input(e, w, h)) {   // BACK / Esc (all saved), or RESTART NOW
                    if (d_->options_->restartRequested()) { d_->options_.reset(); return Choice::Restart; }
                    d_->options_.reset();
                    if (fromSettings) { fromSettings = false; d_->settingsMenu_ = true; }
                }
                continue;
            }
            if (d_->settingsMenu_) {   // the SETTINGS menu (OPTIONS / CONTROLS) is up
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
                    d_->sfx_.play(menuclick::kBack);
                    d_->settingsMenu_ = false;
                }
                else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                    float fx = float(e.button.x), fy = float(e.button.y);
                    auto hit = [&](const SDL_FRect& r) { return fx >= r.x && fx <= r.x + r.w && fy >= r.y && fy <= r.y + r.h; };
                    SDL_Renderer* ren = d_->ren;
                    // Each opens a page: the menu-button click (menuclick.h).
                    for (int i = 0; i < 9; ++i)
                        if (hit(d_->setBtnRect_[i]) && (i != 5 || streaming)) d_->sfx_.play(menuclick::kForward);
                    if (hit(d_->menuBackRect_)) {          // BACK -> the title screen, as Esc
                        d_->sfx_.play(menuclick::kBack);
                        d_->settingsMenu_ = false;
                    } else if (hit(d_->setBtnRect_[0]) || hit(d_->setBtnRect_[7]) || hit(d_->setBtnRect_[8])) {
                        // GRAPHICS / USER INTERFACE / GAME -> that page of Options
                        d_->settingsMenu_ = false;
                        fromSettings = true;
                        // Cartographer may have changed the shared data folder since this
                        // launch read the file: show the setting as it is now.
                        if (const Settings disk = loadSettings(); !disk.dataDir.empty()) {
                            settings->dataDir = disk.dataDir;
                            settings->dataManifest = disk.dataManifest;
                        }
                        openGeneralOptions(hit(d_->setBtnRect_[0]) ? OptionsPage::Graphics
                                           : hit(d_->setBtnRect_[7]) ? OptionsPage::Interface : OptionsPage::Game);
                    } else if (hit(d_->setBtnRect_[6])) {   // AUDIO -> its own page of Options
                        d_->settingsMenu_ = false;
                        fromSettings = true;
                        d_->options_ = std::make_unique<OptionsScreen>(ren, *settings,
                            [this, music, settings] {   // live: volumes, and CUSTOM MUSIC on the playing track
                                if (music) music->setVolume(settings->masterVol, settings->bgmVol);
                                music::setCustom(settings->customMusicTracks);
                                if (music) music->refresh();
                            },
                            [settings] { saveSettings(*settings); }, music::sideTracks(d_->vfs), 0,
                            [music] { if (music) music->reopen(); });   // live output-device switch
                    } else if (hit(d_->setBtnRect_[2])) {   // VOICE CHAT -> its own page of Options
                        d_->settingsMenu_ = false;
                        fromSettings = true;
                        d_->openVoicePage(settings);
                    } else if (hit(d_->setBtnRect_[5]) && streaming) {
                        d_->settingsMenu_ = false;
                        fromSettings = true;
                        SDL_Event event{};event.type=SDL_USEREVENT;event.user.code=kStreamingEvent;
                        streaming->input(event,w,h);
                    } else if (hit(d_->setBtnRect_[1])) {   // CONTROLS -> hotkey rebinding
                        d_->settingsMenu_ = false;
                        fromSettings = true;
                        d_->hotkeys_ = std::make_unique<HotkeysScreen>(ren, *settings,
                            [] {}, [settings] { saveSettings(*settings); });
                    } else if (hit(d_->setBtnRect_[4])) {   // LOAD REPLAY -> the picker
                        d_->settingsMenu_ = false;
                        d_->scanReplays();                 // rescan on every open
                        d_->replayMenu_ = true;
                    } else if (hit(d_->setBtnRect_[3])) {   // BENCHMARK -> its submenu
                        d_->settingsMenu_ = false;
                        d_->benchMenu_ = true;
                    }
                }
                continue;
            }
            if (d_->replayMenu_) {   // replay picker
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
                    d_->sfx_.play(menuclick::kBack);
                    d_->replayMenu_ = false;
                    d_->settingsMenu_ = true;   // back to SETTINGS, not out of the menu
                } else if (e.type == SDL_MOUSEWHEEL) {
                    d_->replayScroll_ = std::clamp(d_->replayScroll_ - e.wheel.y, 0, d_->replayMaxTop());
                } else if (e.type == SDL_MOUSEMOTION && d_->replayDrag_) {
                    d_->replayScrollTo(float(e.motion.y) - d_->replayDragOff_);
                } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
                    d_->replayDrag_ = false;
                } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                    float fx = float(e.button.x), fy = float(e.button.y);
                    auto hit = [&](const SDL_FRect& r) {
                        return r.w > 0 && fx >= r.x && fx <= r.x + r.w && fy >= r.y && fy <= r.y + r.h;
                    };
                    // The scroll bar: take the thumb, or page toward the click on the track.
                    // (The bar is a little wider to the hand than to the eye.)
                    SDL_FRect grab = d_->replayTrack_;
                    grab.x -= 6; grab.w += 12;
                    if (hit(grab)) {
                        const SDL_FRect& t = d_->replayThumb_;
                        if (fy >= t.y && fy <= t.y + t.h) {
                            d_->replayDrag_ = true;
                            d_->replayDragOff_ = fy - t.y;
                        } else {
                            const int page = fy < t.y ? -Impl::kReplayRows : Impl::kReplayRows;
                            d_->replayScroll_ = std::clamp(d_->replayScroll_ + page, 0, d_->replayMaxTop());
                        }
                        continue;
                    }
                    if (hit(d_->menuBackRect_)) {   // BACK -> SETTINGS, as Esc
                        d_->sfx_.play(menuclick::kBack);
                        d_->replayMenu_ = false;
                        d_->settingsMenu_ = true;
                        continue;
                    }
                    for (int i = 0; i < Impl::kReplayRows; ++i)
                        if (hit(d_->replayBtnRect_[i])) {
                            const size_t k = size_t(d_->replayScroll_ + i);
                            if (k >= d_->replayFiles_.size()) break;
                            d_->sfx_.play(menuclick::kOk);
                            d_->chosenReplay_ = d_->replayFiles_[k];
                            d_->replayError_.clear();
                            d_->replayMenu_ = false;
                            return Choice::Replay;
                        }
                }
                continue;
            }

            if (d_->benchMenu_) {   // benchmark submenu (PATHFINDING, SPEED, LOW..EXTRA ABSURD)
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
                    d_->sfx_.play(menuclick::kBack);
                    d_->benchMenu_ = false;
                    d_->settingsMenu_ = true;   // back to SETTINGS, not out of the menu
                }
                else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                    float fx = float(e.button.x), fy = float(e.button.y);
                    auto hit = [&](const SDL_FRect& r) { return fx >= r.x && fx <= r.x + r.w && fy >= r.y && fy <= r.y + r.h; };
                    if (hit(d_->menuBackRect_)) {   // BACK -> SETTINGS, as Esc
                        d_->sfx_.play(menuclick::kBack);
                        d_->benchMenu_ = false;
                        d_->settingsMenu_ = true;
                        continue;
                    }
                    if (d_->pickBenchPath(fx, fy, settings)) { d_->sfx_.play(menuclick::kToggle); continue; }
                    if (d_->pickBenchSpeed(fx, fy, settings)) { d_->sfx_.play(menuclick::kToggle); continue; }
                    for (int i = 0; i < 6; ++i)
                        if (hit(d_->benchBtnRect_[i])) {
                            d_->sfx_.play(menuclick::kOk);
                            d_->chosenBenchmark_ = i + 1;   // 1=Low .. 6=Extra Absurd
                            d_->benchMenu_ = false;
                            return Choice::Benchmark;
                        }
                }
                continue;
            }

            if (d_->campaign_) {   // campaign picker is up: route everything to it
                if (d_->campaign_->input(e, w, h)) {
                    bool picked = d_->campaign_->picked();
                    if (picked) { d_->chosenMission_ = d_->campaign_->pickedStem();
                                  d_->chosenCampaign_ = d_->campaign_->pickedCampaign(); }
                    d_->campaign_.reset();
                    if (picked) return Choice::Campaign;
                }
                continue;
            }

            // Nothing else takes input: this menu has no buttons of its own (TA's title
            // screen is TaFrontEnd; this is the engine's overlays on its backdrop).
        }
        SDL_GetRendererOutputSize(d_->ren, &w, &h);
        if (music) music->poll();
        // Voice chat: never in a room here, but the VOICE CHAT screen meters the mic.
        if (d_->voice_ && settings) {
            d_->voice_->configure(*settings, currentAudioDevice());
            d_->voice_->update(false, false, {});
        }
        d_->render(w, h);
        // Capture only the title artwork: account entry and other private
        // overlays are drawn afterward and never enter the broadcast.
        if (streaming) streaming->frame(w, h, false);
        if (d_->serverSelect) d_->renderServerSelect(w, h);
        if (d_->settingsMenu_) d_->renderSettingsMenu(w, h);
        if (d_->replayMenu_) d_->renderReplayMenu(w, h);
        if (d_->benchMenu_) d_->renderBenchMenu(w, h, settings);
        if (d_->options_) d_->options_->render(w, h);
        if (d_->hotkeys_) d_->hotkeys_->render(w, h);   // above Options
        if (d_->campaign_) d_->campaign_->render(w, h);
        d_->renderNotice(w, h);
        if (streaming) streaming->draw(w, h);
        // Draw the cursor last so it sits above the overlays. With the
        // hardware-cursor option the OS tracks the pointer (smooth under load); otherwise
        // hide the OS arrow and draw our own into the frame.
        if (d_->cursors_.ok()) {
            int sc = settings ? settings->cursorScale : 1;
            if (settings && settings->hardwareCursor &&
                d_->cursors_.applyHardware(CursorId::Normal, sc)) {
                SDL_ShowCursor(SDL_ENABLE);
            } else {
                SDL_ShowCursor(SDL_DISABLE);
                int mx = 0, my = 0; SDL_GetMouseState(&mx, &my);
                float lmx, lmy; SDL_RenderWindowToLogical(d_->ren, mx, my, &lmx, &lmy);
                d_->cursors_.draw(d_->ren, CursorId::Normal, int(lmx), int(lmy), sc);
            }
        }
        SDL_RenderPresent(d_->ren);
        streamPacer.pace(SDL_RenderGetWindow(d_->ren), settings && settings->vsync);   // see main.cpp
        SDL_Delay(1);
    }
}

const std::string& MainMenu::chosenMission() const { return d_->chosenMission_; }
const std::string& MainMenu::chosenAccount() const { return d_->loginUser; }
MainMenu::Connect MainMenu::chosenConnect() const { return d_->chosenConnect_; }
const std::string& MainMenu::chosenPassword() const { return d_->loginPass; }
void MainMenu::clearPassword() { ta::crypto::wipe(d_->loginPass); }

int MainMenu::chosenBenchmarkLevel() const { return d_->chosenBenchmark_; }
const std::string& MainMenu::chosenCampaign() const { return d_->chosenCampaign_; }
const std::string& MainMenu::chosenReplay() const { return d_->chosenReplay_; }

// <install>/Data/<name> (TA's Smacker movies, 1.zrb..5.zrb), matched case-insensitively.
std::string MainMenu::findMovie(const std::string& install, const char* nameLower) {
    std::error_code ec;
    const fs::path moviesDir = ciResolve(fs::path(install), {"Data"});
    if (moviesDir.empty()) return {};
    for (auto& e : fs::directory_iterator(moviesDir, ec)) {
        if (!e.is_regular_file()) continue;
        std::string low = e.path().filename().string();
        std::transform(low.begin(), low.end(), low.begin(),
                       [](unsigned char c) { return char(std::tolower(c)); });
        if (low == nameLower) return e.path().string();
    }
    return {};
}

void MainMenu::playIntro(SDL_Renderer* ren, const std::string& install, const char* nameLower) {
    if (!video::BinkVideo::available() || install.empty() || !ren) return;
    // Headless / dummy video: no display to play to (and no input to skip it), so a
    // movie would just block for its full length. Skip it.
    if (const char* drv = SDL_GetCurrentVideoDriver(); drv && !std::strcmp(drv, "dummy")) return;
    const std::string path = findMovie(install, nameLower);
    if (path.empty()) return;
    std::ifstream f(path, std::ios::binary);
    if (!f) return;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                               std::istreambuf_iterator<char>());
    // A Smacker movie's Y mode, header flags (+0x14) & 6: 2 Y-interlaced, 4 Y-doubled.
    // TotalA.exe opens its movies with no Y override (SmackOpen flags 0xfe100,
    // 0x47be2a), so the file's own mode holds: smackw32's SmackOpen (0x4059f5..
    // 0x405a25) doubles the reported height, and SmackToBuffer (0x403b4c..0x403b72)
    // writes an interlaced movie's rows at twice the pitch -- picture rows on the even
    // lines, the odd lines never written and left black. TA's 1..4.zrb are interlaced.
    const bool smacker = bytes.size() >= 0x18 && std::memcmp(bytes.data(), "SMK", 3) == 0;
    const bool scanlines = smacker && (bytes[0x14] & 6) == 2;
    video::BinkVideo vid;
    if (!vid.open(std::move(bytes))) return;
    const int vw = vid.width(), vh = vid.height();
    if (vw <= 0 || vh <= 0) return;
    const int th = scanlines ? vh * 2 : vh;   // the texture: the interlaced frame at full height
    SDL_Texture* tex = gpuvram::create(ren, SDL_PIXELFORMAT_ABGR8888,
                                         SDL_TEXTUREACCESS_STREAMING, vw, th);
    if (!tex) return;
    // Smooth when scaled to the window -- but nearest for scanlines, which a linear
    // filter would smear into grey bands.
    SDL_SetTextureScaleMode(tex, scanlines ? SDL_ScaleModeNearest : SDL_ScaleModeLinear);
    std::vector<uint8_t> lined(scanlines ? size_t(vw) * size_t(th) * 4 : 0, 0);   // odd rows stay black
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
    // Play the clip's soundtrack (if it has one) on a queue-driven device -- the video
    // decode buffers its audio, and we keep it fed each frame. The video is paced by
    // wall clock (below), and the audio is decoded to the same timestamps, so they
    // stay in sync without an explicit audio clock.
    SDL_AudioDeviceID adev = 0;
    if (vid.audioChannels() > 0 && vid.audioRate() > 0) {
        SDL_InitSubSystem(SDL_INIT_AUDIO);
        SDL_AudioSpec want{}, have{};
        want.freq = vid.audioRate();
        want.format = AUDIO_S16SYS;
        want.channels = uint8_t(vid.audioChannels());
        want.samples = 1024;
        want.callback = nullptr;   // queue-driven
        adev = ta::openAudioDevice(0, &want, &have, 0);
        if (adev) SDL_PauseAudioDevice(adev, 0);
    }
    const double fps = vid.fps() > 1.0 ? vid.fps() : 30.0;
    const double aBytesPerSec = adev ? double(vid.audioRate()) * vid.audioChannels() * 2.0 : 0.0;
    std::vector<uint8_t> rgba, apcm;
    // Hide the OS arrow for the fullscreen movie (restored below; the menu then hides
    // it again for its own cursor). Only around real playback -- the early returns above
    // for "no video" never touch the cursor state.
    SDL_ShowCursor(SDL_DISABLE);
    const Uint64 start = SDL_GetTicks64();
    long queuedTotal = 0;   // total audio bytes ever queued (for the audio clock)
    // No black-frame trim: TA's movies end with their streams. (A trim written for
    // Kingdoms' logo.bik ended 2.zrb at once -- it opens on 2 s of black -- and would
    // have stopped the credits, 5.zrb, at their 4 s and 7 s black gaps.)
    int frame = 0;
    bool skip = false;
    for (;;) {
        if (ta::termRequested()) break;   // SIGTERM/SIGINT -> abandon the intro
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (ta::toggleFullscreenKeySaved(e)) continue;   // F11 is not "any key"
            if (e.type == SDL_KEYDOWN || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_QUIT)
                skip = true;   // any key / click / close skips straight to the menu
        }
        if (skip) break;
        // Pace the video off the AUDIO clock when there's sound (how much has actually
        // played), else off the wall clock. Bink front-loads audio packets, so the
        // decoded audio runs ahead of the video -- following the playback position
        // keeps them in sync. Decode up to that frame (dropping frames if behind).
        double t;
        if (adev && aBytesPerSec > 0.0)
            t = double(queuedTotal - long(SDL_GetQueuedAudioSize(adev))) / aBytesPerSec;
        else
            t = double(SDL_GetTicks64() - start) / 1000.0;
        const int want = int(t * fps);
        bool ended = false;
        bool decoded = false;   // did THIS iteration produce a new frame?
        while (frame <= want) {
            if (!vid.nextFrame(rgba)) { ended = true; break; }
            ++frame;
            decoded = true;
        }
        // Keep the audio device fed with whatever this iteration decoded.
        apcm.clear();
        vid.drainAudio(apcm);
        if (adev && !apcm.empty()) { SDL_QueueAudio(adev, apcm.data(), Uint32(apcm.size()));
                                     queuedTotal += long(apcm.size()); }
        if (ended || rgba.empty()) break;
        // ONLY a newly decoded frame. The clip runs at ~15 fps while this loop runs at
        // display rate, so most iterations decode nothing and `rgba` is the frame already
        // on screen -- filtering it again each time would smooth the same pixels over and
        // over, and by an amount that depended on the machine's frame rate.
        // TA's movies are Smacker: 4x4 blocks, on the stored frame (the interlaced
        // field, before the line doubling below).
        if (decoded && ta::video::g_deblock) ta::video::deblock(rgba, vw, vh, 3, 4);
        if (scanlines) {
            for (int y = 0; y < vh && size_t(y + 1) * size_t(vw) * 4 <= rgba.size(); ++y)
                std::memcpy(&lined[size_t(2 * y) * size_t(vw) * 4], &rgba[size_t(y) * size_t(vw) * 4], size_t(vw) * 4);
            SDL_UpdateTexture(tex, nullptr, lined.data(), vw * 4);
        } else {
            SDL_UpdateTexture(tex, nullptr, rgba.data(), vw * 4);
        }
        int ww = 0, wh = 0;
        SDL_GetRendererOutputSize(ren, &ww, &wh);
        // Fit + letterbox at the movie's DISPLAY size: its pixels need not be square
        // (a Y-doubled movie is 1:2 -- BinkVideo::pixelAspect; an interlaced one is
        // already full height in its texture).
        const float dw = scanlines ? float(vw) : float(vw) * float(vid.pixelAspect());
        const float dh = float(th);
        float sc = std::min(float(ww) / dw, float(wh) / dh);
        // Scanlines at a whole-number scale, so every line is the same thickness (at
        // 2.25x some would be 2 px and some 3); the rest of the window is border.
        // Below 1x (a window under 640x480) the plain fit.
        if (scanlines && sc >= 1.0f) sc = std::floor(sc);
        SDL_FRect dst{(ww - dw * sc) * 0.5f, (wh - dh * sc) * 0.5f, dw * sc, dh * sc};
        if (scanlines) { dst.x = std::floor(dst.x); dst.y = std::floor(dst.y); }   // on whole pixels
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        SDL_RenderCopyF(ren, tex, nullptr, &dst);
        SDL_RenderPresent(ren);
        SDL_Delay(4);
    }
    if (adev) SDL_CloseAudioDevice(adev);
    gpuvram::destroy(tex);
    // Leave the OS arrow hidden -- the menu that follows keeps its cursor hidden and draws
    // the custom one, so restoring here would only flash the arrow before the menu appears.
    // Drop the skip key/click so it doesn't leak as a phantom press into the menu.
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_KEYDOWN, SDL_MOUSEBUTTONUP);
}

}  // namespace ta
