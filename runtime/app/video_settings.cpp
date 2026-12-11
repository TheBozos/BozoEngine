// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// video.ini and the window's modes (bozo/app/video_settings.h). Moved from the team's ps2_video_settings.cpp (phase
// 4, milestone M4): the file's format, the environment, the sizes offered and the F11 switch are the fork's; the
// window and monitor calls are SDL3's (SDL_SetWindowFullscreenMode with a display mode for exclusive full screen, with
// none for the borderless one, which SDL3 calls desktop full screen); the GS scale and the frame rate are kept for the
// file only (no GS); the frame rate goes to the renderer (frames between the game's, phase 4 M4b).
#include "bozo/app/video_settings.h"

#include "bozo/app/app.h"
#include "bozo/app/recomp_launcher.h"
#include "bozo/render/renderer.h"
#include "bozo/render/texture_replace.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string_view>
#include <chrono>
#include <thread>

namespace bozo::app::video
{
    namespace
    {
        Settings g_current;
        Settings g_edited;
        SDL_Window *g_window = nullptr;
        WindowMode g_lastFull = WindowMode::Borderless; // where F11 / Alt+Enter go from the window
        bool g_applyPending = false;                    // requestApply(): at the next frameUpdate, between two frames
        bool g_bigPictureBorderless = false;            // RecompLauncher's Big Picture made a windowed game borderless
        // shared() and post(): the only state another thread touches, under this lock.
        std::mutex g_sharedLock;
        Shared g_shared;
        std::optional<std::pair<Settings, bool>> g_posted;

        // The window's thread, each time g_current or the window changes: shared()'s copy.
        void publish()
        {
            Shared copy;
            copy.applied = g_current;
            copy.open = g_window != nullptr;
            if (copy.open)
            {
                copy.resolutions = resolutions();
                copy.monitor = monitorSize();
                copy.monitorRefresh = monitorRefresh();
            }
            const std::lock_guard lock(g_sharedLock);
            g_shared = std::move(copy);
        }

        std::string trim(const std::string &text)
        {
            const size_t first = text.find_first_not_of(" \t\r");
            if (first == std::string::npos)
                return {};
            return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
        }

        bool parseMode(std::string_view text, WindowMode &mode)
        {
            if (text == "windowed")
                mode = WindowMode::Windowed;
            else if (text == "fullscreen")
                mode = WindowMode::Fullscreen;
            else if (text == "borderless")
                mode = WindowMode::Borderless;
            else
                return false;
            return true;
        }

        // on / off (also 1 / 0, true / false, yes / no); false for anything else.
        bool parseSwitch(std::string_view text, bool &on)
        {
            if (text == "on" || text == "1" || text == "true" || text == "yes")
                on = true;
            else if (text == "off" || text == "0" || text == "false" || text == "no")
                on = false;
            else
                return false;
            return true;
        }

        bool parseSize(const char *text, int &width, int &height)
        {
            int w = 0, h = 0;
            if (std::sscanf(text, "%dx%d", &w, &h) != 2 || w < 160 || h < 120)
                return false;
            width = w;
            height = h;
            return true;
        }

        void sanitize(Settings &settings)
        {
            if (settings.frameRate > 0)
                settings.frameRate = std::clamp(settings.frameRate, 30, 1000);
            else if (settings.frameRate < 0)
                settings.frameRate = -1;
            settings.renderScale = std::clamp(settings.renderScale, 0.25f, 4.0f);
            settings.gsScale = std::clamp(settings.gsScale, 1, 4);
            if (settings.textureUpscale.factor != 2u && settings.textureUpscale.factor != 4u)
                settings.textureUpscale.factor = 1u;
            if (settings.textureUpscale.filter != render::UpscaleFilter::Smooth)
                settings.textureUpscale.filter = render::UpscaleFilter::Edge;
            int smoothing = 0; // 0, 1, or a power of two up to 16
            for (int level : {16, 8, 4, 2, 1})
                if (settings.textureSmoothing >= level)
                {
                    smoothing = level;
                    break;
                }
            settings.textureSmoothing = smoothing;
            settings.antiAliasing = settings.antiAliasing >= 8 ? 8 : settings.antiAliasing >= 4 ? 4 : settings.antiAliasing >= 2 ? 2 : 0;
            if (settings.fastForward != 0)
                settings.fastForward = std::clamp(settings.fastForward, 200, 1000);
        }

        void load(Settings &settings)
        {
            std::ifstream file(configPath());
            if (!file)
                return;
            std::string line;
            while (std::getline(file, line))
            {
                line = trim(line.substr(0, line.find('#')));
                const size_t equal = line.find('=');
                if (line.empty() || line.front() == '[' || equal == std::string::npos)
                    continue;
                const std::string name = trim(line.substr(0, equal)), value = trim(line.substr(equal + 1));
                if (name == "size")
                    parseSize(value.c_str(), settings.width, settings.height);
                else if (name == "mode")
                    parseMode(value, settings.mode);
                else if (name == "render_scale")
                    settings.renderScale = static_cast<float>(std::atof(value.c_str()));
                else if (name == "gs_scale")
                    settings.gsScale = std::atoi(value.c_str());
                else if (name == "frame_rate")
                    parseFrameRate(value.c_str(), settings.frameRate);
                else if (name == "texture_upscale")
                    render::parseUpscaleFactor(value, settings.textureUpscale.factor);
                else if (name == "texture_filter")
                    render::parseUpscaleFilter(value, settings.textureUpscale.filter);
                else if (name == "texture_smoothing")
                    parseTextureSmoothing(value, settings.textureSmoothing);
                else if (name == "anti_aliasing")
                    parseAntiAliasing(value, settings.antiAliasing);
                else if (name == "sharp_pixels")
                    parseSwitch(value, settings.sharpPixels);
                else if (name == "texture_pack")
                    settings.texturePack = value;
                else if (name == "pause_in_background")
                    parseSwitch(value, settings.pauseInBackground);
                else if (name == "widescreen")
                    parseSwitch(value, settings.widescreen);
                else if (name == "fast_forward")
                    parseFastForward(value, settings.fastForward);
                else if (name == "vsync")
                    parseSwitch(value, settings.vsync);
            }
        }

        // The replacements' folder from the setting ("" the user folder's texture_pack if it exists, "off" none), and with
        // PS2X_TEXTURE_PACK_RELOAD=1 a thread that lists it again every 2 s (changed files drawn again: development).
        void applyTexturePack(const std::string &setting)
        {
            const std::string folder = texturePackFolder(setting);
            render::TextureReplacements::instance().setFolder(folder);
            const char *reload = std::getenv("PS2X_TEXTURE_PACK_RELOAD");
            static bool s_watching = false;
            if (!folder.empty() && reload && *reload == '1' && !s_watching)
            {
                s_watching = true;
                std::thread([]
                            {
                                for (;;)
                                {
                                    std::this_thread::sleep_for(std::chrono::seconds(2));
                                    if (render::TextureReplacements::instance().rescan())
                                        std::fprintf(stderr, "[render] texture replacements changed: drawn again\n");
                                }
                            })
                    .detach();
            }
        }

        SDL_DisplayID display()
        {
            const SDL_DisplayID id = g_window ? SDL_GetDisplayForWindow(g_window) : 0;
            return id ? id : SDL_GetPrimaryDisplay();
        }

        void applyWindow(const Settings &from, const Settings &to)
        {
            if (!g_window)
                return;
            // Back to a plain window first (SDL restores the size and place it had).
            if (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN)
            {
                SDL_SetWindowFullscreen(g_window, false);
                SDL_SyncWindow(g_window);
            }
            switch (to.mode)
            {
            case WindowMode::Windowed:
            {
                int w = 0, h = 0;
                SDL_GetWindowSize(g_window, &w, &h);
                if (w != to.width || h != to.height)
                {
                    SDL_SetWindowSize(g_window, to.width, to.height);
                    if (from.mode == WindowMode::Windowed || from.width != to.width || from.height != to.height)
                        SDL_SetWindowPosition(g_window, SDL_WINDOWPOS_CENTERED_DISPLAY(display()), SDL_WINDOWPOS_CENTERED_DISPLAY(display()));
                }
                break;
            }
            case WindowMode::Fullscreen:
            {
                // The monitor's mode nearest the chosen size (its refresh as the desktop's when it has one).
                SDL_DisplayMode mode{};
                const SDL_DisplayMode *desktop = SDL_GetDesktopDisplayMode(display());
                if (SDL_GetClosestFullscreenDisplayMode(display(), to.width, to.height, desktop ? desktop->refresh_rate : 0.0f, true, &mode))
                    SDL_SetWindowFullscreenMode(g_window, &mode);
                else
                    SDL_SetWindowFullscreenMode(g_window, nullptr);
                SDL_SetWindowFullscreen(g_window, true);
                break;
            }
            case WindowMode::Borderless:
                SDL_SetWindowFullscreenMode(g_window, nullptr); // desktop full screen: the monitor as it is
                SDL_SetWindowFullscreen(g_window, true);
                break;
            }
            SDL_SyncWindow(g_window);
            if (to.mode != WindowMode::Windowed)
                g_lastFull = to.mode;
        }
    }

    bool parseFrameRate(const char *text, int &rate)
    {
        const std::string_view value(text);
        if (value == "game" || value == "60" || value == "0")
            rate = 0;
        else if (value == "monitor")
            rate = -1;
        else if (const int n = std::atoi(text); n > 0)
            rate = n;
        else
            return false;
        return true;
    }

    std::string frameRateName(int rate) { return rate == 0 ? "game" : rate < 0 ? "monitor" : std::to_string(rate); }

    bool parseFastForward(const std::string &text, int &percent)
    {
        if (text == "unlimited" || text == "0")
        {
            percent = 0;
            return true;
        }
        const int n = std::atoi(text.c_str()); // "3x" (atoi stops at the x) or a percent
        if (!text.empty() && (text.back() == 'x' || text.back() == 'X') && n >= 2 && n <= 10)
            percent = n * 100;
        else if (n >= 200 && n <= 1000)
            percent = n;
        else
            return false;
        return true;
    }

    std::string fastForwardName(int percent)
    {
        if (percent == 0)
            return "unlimited";
        return percent % 100 == 0 ? std::to_string(percent / 100) + "x" : std::to_string(percent);
    }

    bool parseTextureSmoothing(const std::string &text, int &level)
    {
        if (text == "off" || text == "0")
            level = 0;
        else if (text == "trilinear" || text == "1")
            level = 1;
        else if (const int n = std::atoi(text.c_str()); n >= 2 && n <= 16 && (n & (n - 1)) == 0)
            level = n; // "2x" .. "16x" (atoi stops at the x)
        else
            return false;
        return true;
    }

    std::string textureSmoothingName(int level)
    {
        return level <= 0 ? "off" : level == 1 ? "trilinear" : std::to_string(level) + "x";
    }

    bool parseAntiAliasing(const std::string &text, int &samples)
    {
        if (text == "off" || text == "0" || text == "1")
            samples = 0;
        else if (const int n = std::atoi(text.c_str()); n == 2 || n == 4 || n == 8)
            samples = n; // "2x" .. "8x" (atoi stops at the x)
        else
            return false;
        return true;
    }

    std::string antiAliasingName(int samples)
    {
        return samples < 2 ? "off" : std::to_string(samples) + "x";
    }

    const char *modeName(WindowMode mode)
    {
        switch (mode)
        {
        case WindowMode::Fullscreen:
            return "fullscreen";
        case WindowMode::Borderless:
            return "borderless";
        default:
            return "windowed";
        }
    }

    std::string configPath()
    {
        if (const char *path = std::getenv("PS2X_VIDEO_CONFIG"); path && *path)
            return path;
        const std::filesystem::path &dir = userDirectory();
        return (dir.empty() ? std::filesystem::path("video.ini") : dir / "video.ini").string();
    }

    bool defaultVsync()
    {
#if defined(_WIN32)
        static const bool wine = [] {
            SDL_SharedObject *ntdll = SDL_LoadObject("ntdll.dll");
            const bool found = ntdll && SDL_LoadFunction(ntdll, "wine_get_version") != nullptr;
            if (ntdll)
                SDL_UnloadObject(ntdll);
            return found;
        }();
        return !wine;
#elif defined(__linux__)
        return false;
#else
        return true;
#endif
    }

    void loadAtStartup(int defaultWidth, int defaultHeight)
    {
        Settings settings;
        settings.width = defaultWidth;
        settings.height = defaultHeight;
        load(settings);
        // The environment over the file.
        if (const char *size = std::getenv("PS2X_WINDOW_SIZE"); size && *size)
            parseSize(size, settings.width, settings.height);
        if (const char *mode = std::getenv("PS2X_WINDOW_MODE"); mode && *mode)
            parseMode(mode, settings.mode);
        else if (recompLauncher().bigPicture && settings.mode == WindowMode::Windowed)
        {
            settings.mode = WindowMode::Borderless;
            g_bigPictureBorderless = true;
        }
        if (const char *scale = std::getenv("PS2X_RENDER_SCALE"); scale && *scale)
            settings.renderScale = static_cast<float>(std::atof(scale));
        if (const char *rate = std::getenv("PS2X_FRAME_RATE"); rate && *rate)
            parseFrameRate(rate, settings.frameRate);
        if (const char *upscale = std::getenv("PS2X_TEXTURE_UPSCALE"); upscale && *upscale)
            render::parseUpscaleFactor(upscale, settings.textureUpscale.factor);
        if (const char *filter = std::getenv("PS2X_TEXTURE_FILTER"); filter && *filter)
            render::parseUpscaleFilter(filter, settings.textureUpscale.filter);
        if (const char *pack = std::getenv("PS2X_TEXTURE_PACK"); pack && *pack)
            settings.texturePack = pack;
        if (const char *smoothing = std::getenv("PS2X_TEXTURE_SMOOTHING"); smoothing && *smoothing)
            parseTextureSmoothing(smoothing, settings.textureSmoothing);
        if (const char *aa = std::getenv("PS2X_ANTI_ALIASING"); aa && *aa)
            parseAntiAliasing(aa, settings.antiAliasing);
        if (const char *sharp = std::getenv("PS2X_SHARP_PIXELS"); sharp && *sharp)
            parseSwitch(sharp, settings.sharpPixels);
        if (const char *pause = std::getenv("PS2X_PAUSE_IN_BACKGROUND"); pause && *pause)
            parseSwitch(pause, settings.pauseInBackground);
        if (const char *wide = std::getenv("PS2X_WIDESCREEN"); wide && *wide)
            parseSwitch(wide, settings.widescreen);
        if (const char *fast = std::getenv("PS2X_FAST_FORWARD"); fast && *fast)
            parseFastForward(fast, settings.fastForward);
        if (const char *vsync = std::getenv("PS2X_VSYNC"); vsync && *vsync)
            parseSwitch(vsync, settings.vsync);
        sanitize(settings);
        g_current = settings;
        g_current.mode = WindowMode::Windowed; // the window opens as a window; applyAtStartup goes on from there
        g_edited = settings;
    }

    void applyAtStartup(SDL_Window *window)
    {
        g_window = window;
        sanitize(g_edited);
        Settings target = g_edited;
        if (target.mode != WindowMode::Windowed)
            applyWindow(g_current, target);
        render::Renderer::instance().setRenderScale(target.renderScale);
        render::Renderer::instance().setFrameRate(target.frameRate);
        render::Renderer::instance().setTextureUpscale(target.textureUpscale);
        render::Renderer::instance().setTextureSmoothing(target.textureSmoothing);
        render::Renderer::instance().setAntiAliasing(target.antiAliasing);
        render::Renderer::instance().setSharpPixels(target.sharpPixels);
        applyTexturePack(target.texturePack);
        g_current = target;
        publish();
        std::fprintf(stderr, "[video] %dx%d %s, render scale %.2f, frame rate %s, texture upscale %s%s%s (%s)\n", g_current.width,
                     g_current.height, modeName(g_current.mode), g_current.renderScale, frameRateName(g_current.frameRate).c_str(),
                     render::upscaleFactorName(g_current.textureUpscale.factor), g_current.textureUpscale.on() ? " " : "",
                     g_current.textureUpscale.on() ? render::upscaleFilterName(g_current.textureUpscale.filter) : "", configPath().c_str());
    }

    void detach()
    {
        g_window = nullptr;
        publish();
    }

    void handleEvent(const SDL_Event &event)
    {
        if (!g_window)
            return;
        // A windowed resize by hand is the window's size from then on (saved with the rest).
        if (event.type == SDL_EVENT_WINDOW_RESIZED && g_current.mode == WindowMode::Windowed &&
            !(SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN))
        {
            g_current.width = g_edited.width = event.window.data1;
            g_current.height = g_edited.height = event.window.data2;
            publish();
        }
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
            (event.key.scancode == SDL_SCANCODE_F11 || (event.key.scancode == SDL_SCANCODE_RETURN && (event.key.mod & SDL_KMOD_ALT))))
        {
            g_edited = g_current;
            g_edited.mode = g_current.mode == WindowMode::Windowed ? g_lastFull : WindowMode::Windowed;
            g_applyPending = true;
        }
    }

    void frameUpdate()
    {
        // PS2X_VIDEO_SCRIPT=<s>:<w>x<h>:<mode>[:<render scale>],...: changes applied at those seconds from the first
        // frame, as the Video tab would (unattended checks of the mode switches).
        static std::vector<std::pair<double, Settings>> s_script = []
        {
            std::vector<std::pair<double, Settings>> steps;
            const char *text = std::getenv("PS2X_VIDEO_SCRIPT");
            for (std::string rest = text ? text : ""; !rest.empty();)
            {
                const size_t comma = rest.find(',');
                const std::string step = rest.substr(0, comma);
                rest = comma == std::string::npos ? std::string() : rest.substr(comma + 1);
                double at = 0.0;
                int w = 0, h = 0;
                char mode[16] = {};
                float scale = 0.0f;
                if (std::sscanf(step.c_str(), "%lf:%dx%d:%15[a-z]:%f", &at, &w, &h, mode, &scale) < 4)
                    continue;
                Settings settings;
                settings.width = w;
                settings.height = h;
                settings.renderScale = scale;
                if (parseMode(mode, settings.mode))
                    steps.emplace_back(at, settings);
            }
            return steps;
        }();
        static const uint64_t s_start = SDL_GetTicks();
        while (!s_script.empty() && static_cast<double>(SDL_GetTicks() - s_start) / 1000.0 >= s_script.front().first)
        {
            const Settings &step = s_script.front().second;
            g_edited = g_current;
            g_edited.width = step.width;
            g_edited.height = step.height;
            g_edited.mode = step.mode;
            if (step.renderScale > 0.0f)
                g_edited.renderScale = step.renderScale;
            s_script.erase(s_script.begin());
            g_applyPending = true;
        }
        std::optional<std::pair<Settings, bool>> posted;
        {
            const std::lock_guard lock(g_sharedLock);
            posted.swap(g_posted);
        }
        if (posted)
        {
            g_edited = posted->first;
            g_applyPending = true;
        }
        if (g_applyPending)
        {
            g_applyPending = false;
            apply();
        }
        if (posted && posted->second && !save())
            std::fprintf(stderr, "[video] could not write %s\n", configPath().c_str());
    }

    Shared shared()
    {
        const std::lock_guard lock(g_sharedLock);
        return g_shared;
    }

    void post(const Settings &settings, bool save)
    {
        const std::lock_guard lock(g_sharedLock);
        g_posted.emplace(settings, save);
    }

    void requestApply() { g_applyPending = true; }

    namespace
    {
        std::atomic<bool> g_widescreenOffered{false};
    }
    void offerWidescreen(bool offered) { g_widescreenOffered.store(offered, std::memory_order_relaxed); }
    bool widescreenOffered() { return g_widescreenOffered.load(std::memory_order_relaxed); }

    std::string texturePackFolder(const std::string &setting)
    {
        if (setting == "off" || setting == "0")
            return std::string();
        if (!setting.empty())
            return setting;
        std::error_code ec;
        const std::filesystem::path &user = userDirectory();
        return !user.empty() && std::filesystem::is_directory(user / "texture_pack", ec) ? (user / "texture_pack").string() : std::string();
    }

    const Settings &current() { return g_current; }
    Settings &edited() { return g_edited; }

    void apply()
    {
        sanitize(g_edited);
        if (g_edited.mode != g_current.mode || g_edited.width != g_current.width || g_edited.height != g_current.height)
            applyWindow(g_current, g_edited);
        render::Renderer::instance().setRenderScale(g_edited.renderScale);
        render::Renderer::instance().setFrameRate(g_edited.frameRate);
        render::Renderer::instance().setTextureUpscale(g_edited.textureUpscale);
        render::Renderer::instance().setTextureSmoothing(g_edited.textureSmoothing);
        render::Renderer::instance().setAntiAliasing(g_edited.antiAliasing);
        render::Renderer::instance().setSharpPixels(g_edited.sharpPixels);
        if (g_edited.texturePack != g_current.texturePack)
            applyTexturePack(g_edited.texturePack);
        g_current = g_edited;
        publish();
        const auto [w, h] = windowSize();
        std::fprintf(stderr, "[video] applied %dx%d %s, render scale %.2f, frame rate %s, texture upscale %s%s%s (window %dx%d)\n",
                     g_current.width, g_current.height, modeName(g_current.mode), g_current.renderScale,
                     frameRateName(g_current.frameRate).c_str(), render::upscaleFactorName(g_current.textureUpscale.factor),
                     g_current.textureUpscale.on() ? " " : "",
                     g_current.textureUpscale.on() ? render::upscaleFilterName(g_current.textureUpscale.filter) : "", w, h);
    }

    bool save()
    {
        std::ofstream file(configPath(), std::ios::trunc);
        if (!file)
            return false;
        Settings s = g_edited;
        if (g_bigPictureBorderless && s.mode == WindowMode::Borderless)
            s.mode = WindowMode::Windowed;
        char scale[32];
        std::snprintf(scale, sizeof(scale), "%g", s.renderScale);
        file << "# The window (the Video tab of the settings window, F2, writes this file; PS2X_WINDOW_SIZE, PS2X_WINDOW_MODE,\n"
                "# PS2X_RENDER_SCALE and PS2X_FRAME_RATE override it). size: the window's, or the full-screen video mode's.\n"
                "# mode: windowed, fullscreen (exclusive) or borderless (the monitor's size). render_scale: the 3D drawn at\n"
                "# that many times the window's size each way (0.25 to 4). gs_scale: the PS2Recomp build's GS renderer scale\n"
                "# (1 to 4; BozoEngine has no GS and keeps it as it is). frame_rate: game (60, each game frame shown once),\n"
                "# monitor (the monitor's refresh with vsync, the frames between the game's drawn interpolated, one game frame\n"
                "# later) or a number (that many a second, interpolated, without vsync). texture_upscale: the game's textures\n"
                "# drawn from copies made 2x or 4x as large (off, 2x or 4x; PS2X_TEXTURE_UPSCALE), texture_filter: how they are\n"
                "# made (edge: sharp edges kept, smooth: bicubic; PS2X_TEXTURE_FILTER). texture_pack: a folder of texture\n"
                "# replacements, <identity>.png files the player made (off: none; unset: texture_pack in this folder when it\n"
                "# exists; PS2X_TEXTURE_PACK, PS2X_TEXTURE_PACK_RELOAD=1 to read changed files again while playing).\n"
                "# texture_smoothing: off (textures sampled as the console does), trilinear (levels made from them: distant\n"
                "# textures stop shimmering) or 2x .. 16x (trilinear with that much anisotropic filtering;\n"
                "# PS2X_TEXTURE_SMOOTHING). anti_aliasing: off, 2x, 4x or 8x (the 3D's edges smoothed with that many samples\n"
                "# a pixel, MSAA; PS2X_ANTI_ALIASING). sharp_pixels: on (the pictures the game samples point by point, a HUD\n"
                "# and menus, magnified evenly with sharp edges; PS2X_SHARP_PIXELS) or off (as the console). pause_in_background: on (the game held while another window has the focus or\n"
                "# this one is minimised) or off (it runs on; PS2X_PAUSE_IN_BACKGROUND). fast_forward: the game's speed while\n"
                "# fast forward is held (input.ini fast_forward; ` by default): 2x .. 10x or unlimited (as fast as the PC goes; PS2X_FAST_FORWARD).\n"
                "# widescreen: on (a 16:9 picture where the game can show more at the sides; PS2X_WIDESCREEN) or off.\n"
                "# vsync: on (each picture waits for the monitor's refresh) or off (the desktop's compositor alone syncs it: on\n"
                "# Linux a wait fewer, a picture sooner; may tear without a compositor; PS2X_VSYNC). Unset: off on Linux\n"
                "# (native, or under Wine/Proton), on elsewhere.\n"
                "\n[video]\n"
             << "size = " << s.width << "x" << s.height << "\n"
             << "mode = " << modeName(s.mode) << "\n"
             << "render_scale = " << scale << "\n"
             << "gs_scale = " << s.gsScale << "\n"
             << "frame_rate = " << frameRateName(s.frameRate) << "\n"
             << "texture_upscale = " << render::upscaleFactorName(s.textureUpscale.factor) << "\n"
             << "texture_filter = " << render::upscaleFilterName(s.textureUpscale.filter) << "\n"
             << "texture_smoothing = " << textureSmoothingName(s.textureSmoothing) << "\n"
             << "anti_aliasing = " << antiAliasingName(s.antiAliasing) << "\n"
             << "sharp_pixels = " << (s.sharpPixels ? "on" : "off") << "\n"
             << "pause_in_background = " << (s.pauseInBackground ? "on" : "off") << "\n"
             << "fast_forward = " << fastForwardName(s.fastForward) << "\n"
             << "widescreen = " << (s.widescreen ? "on" : "off") << "\n";
        if (s.vsync != defaultVsync()) // written only when it differs from the system's default (unset: that default)
            file << "vsync = " << (s.vsync ? "on" : "off") << "\n";
        if (!s.texturePack.empty())
            file << "texture_pack = " << s.texturePack << "\n";
        return static_cast<bool>(file);
    }

    std::pair<int, int> monitorSize()
    {
        const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(display());
        return mode ? std::pair<int, int>{mode->w, mode->h} : std::pair<int, int>{0, 0};
    }

    int monitorRefresh()
    {
        const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(display());
        return mode ? static_cast<int>(std::lround(mode->refresh_rate)) : 0;
    }

    std::pair<int, int> windowSize()
    {
        int w = 0, h = 0;
        if (g_window)
            SDL_GetWindowSizeInPixels(g_window, &w, &h);
        return {w, h};
    }

    std::vector<std::pair<int, int>> resolutions()
    {
        static const std::pair<int, int> kCommon[] = {
            {640, 480}, {800, 600}, {1024, 768}, {1280, 960}, {1440, 1080}, {1600, 1200}, {1920, 1440}, {2880, 2160}, // 4:3
            {1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3200, 1800}, {3840, 2160},           // 16:9
        };
        const auto [monitorWidth, monitorHeight] = monitorSize();
        std::vector<std::pair<int, int>> sizes;
        for (const auto &size : kCommon)
            if (monitorWidth <= 0 || (size.first <= monitorWidth && size.second <= monitorHeight))
                sizes.push_back(size);
        if (monitorWidth > 0)
            sizes.emplace_back(monitorWidth, monitorHeight);
        sizes.emplace_back(g_current.width, g_current.height);
        sizes.emplace_back(g_edited.width, g_edited.height);
        std::sort(sizes.begin(), sizes.end());
        sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
        return sizes;
    }
}
