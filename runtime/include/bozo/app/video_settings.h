// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// The window as the player sets it: its size, windowed / fullscreen / borderless, and the render scale. Moved from the
// team's ps2_video_settings (phase 4, milestone M4), raylib's window and monitor calls replaced by SDL3's. Loaded from
// video.ini in the user folder (bozo/app/app.h; PS2X_VIDEO_CONFIG names another file) before the window opens, edited
// in the Video tab of the settings window (F2) and saved back there; the environment still overrides the file
// (PS2X_WINDOW_SIZE, PS2X_WINDOW_MODE, PS2X_RENDER_SCALE, PS2X_FRAME_RATE, PS2X_TEXTURE_UPSCALE, PS2X_TEXTURE_FILTER). F11 or Alt+Enter switch between the
// window and the last full-screen mode. Whatever the window's shape, the picture keeps its 4:3 and is centred with
// bars (the present loop).
//
// The file is the fork's, line for line: a video.ini the fork wrote reads the same, and the fork reads ours.
// - gs_scale (the fork's GS renderer's internal scale) is kept and written back as read: BozoEngine has no GS.
// - frame_rate (game, monitor or a number): the window's frame rate, live (Renderer::setFrameRate: above the game's
//   60, the frames between the game's drawn interpolated; the window's loop presents at the monitor's refresh with
//   vsync, or that many a second without).
// - texture_upscale (off, 2x or 4x) and texture_filter (edge or smooth): the texture assets drawn from scaled copies
//   (Renderer::setTextureUpscale, live); off by default. Not the render scale: that one is the 3D's resolution.
//
// Everything here runs on the window's thread, except shared() and post() (any thread: a game's own menu).
#pragma once

#include "bozo/render/texture_upscale.h"

#include <string>
#include <utility>
#include <vector>

struct SDL_Window;
union SDL_Event;

namespace bozo::app::video
{
    enum class WindowMode : int
    {
        Windowed,
        Fullscreen, // exclusive: the monitor switches to the chosen size
        Borderless, // a window without borders over the whole monitor, at the monitor's own size
    };

    // The vsync setting's default: off on Linux (native, or under Wine/Proton, found by ntdll's wine_get_version), on
    // elsewhere. Measured on Linux (a port under Proton, its own latency measure from a press to its picture): 34.4 ms
    // on average without the game's vsync, 37.7 with it, and steadier (the picture's wait for the screen 6.8 ms
    // against 11.9).
    bool defaultVsync();

    struct Settings
    {
        int width = 0, height = 0; // the window's client area (the full-screen video mode's size)
        WindowMode mode = WindowMode::Windowed;
        float renderScale = 1.0f; // the renderer's 3D against the window's size (live)
        int gsScale = 1;          // the fork's GS renderer's scale: kept for the file, unused
        // The window's frame rate (live): 0 the game's 60 (the default), -1 the monitor's refresh with vsync, n that many
        // a second without vsync; above the game's, the renderer draws frames between the game's.
        int frameRate = 0;
        render::TextureUpscale textureUpscale; // texture assets drawn from copies 2 or 4 times as large (live); off by default
        // Texture smoothing (Renderer::setTextureSmoothing, live): 0 off (the default: as the console samples), 1 trilinear
        // levels made from the textures, 2..16 the same with that much anisotropic filtering.
        int textureSmoothing = 0;
        // Sharp pixels (Renderer::setSharpPixels, live): the draws the game samples point by point (Material::nearest: a
        // HUD, menus, fonts) magnified evenly, each texel as wide as the next with a blend one screen pixel wide at its
        // edges, instead of the window's pixels each taking the nearest texel (some texels a pixel wider than others at
        // a scale that is not whole). Off by default (sampled as the console does).
        bool sharpPixels = false;
        // Anti-aliasing (Renderer::setAntiAliasing, live): 0 off (the default), 2, 4 or 8 samples a pixel (MSAA).
        int antiAliasing = 0;
        // Texture replacements (bozo/render/texture_replace.h): a folder of <identity>.png files; "" the user folder's
        // texture_pack when it exists, "off" none.
        std::string texturePack;
        // The game held while the window is in the background (another window has the focus, or it is minimised):
        // FramePacer::backgroundHold, set by the window's loop. Off by default (the game runs on, as before).
        bool pauseInBackground = false;
        // Fast forward (FramePacer::speedPercent while a FastForward binding is held, ` by default): the game's speed in
        // percent, 200 to 1000, or 0 as fast as the PC goes (live). 300 by default.
        int fastForward = 300;
        // Widescreen: the port shows a 16:9 picture where its game can show more at the sides (its own views widened;
        // bozo::app::setPictureAspect while it does). Off by default; offered in the Video tab once the port calls
        // offerWidescreen. A port without it ignores it.
        bool widescreen = false;
        // The game's own vsync (live): on, each picture waits for the monitor's refresh; off, the desktop's compositor
        // alone syncs it (Linux: KWin, Mutter, Muffin, Wayland's), one wait fewer, a picture sooner; without a compositor
        // (or one that lets a full-screen game present directly) the picture may tear. --no-vsync turns it off whatever
        // this says; the monitor's frame rate (frame_rate = monitor) always syncs. By default off on Linux (a native build,
        // or a Windows one under Wine or Proton: the compositor syncs already), on elsewhere (defaultVsync).
        bool vsync = defaultVsync();
    };

    // The texture replacements' folder a texture_pack setting names ("" when off or when there is none).
    std::string texturePackFolder(const std::string &setting);

    // texture_smoothing / PS2X_TEXTURE_SMOOTHING: "off", "trilinear", "2x" .. "16x" (false for anything else).
    bool parseTextureSmoothing(const std::string &text, int &level);
    std::string textureSmoothingName(int level);

    // anti_aliasing / PS2X_ANTI_ALIASING: "off", "2x", "4x" or "8x" (false for anything else).
    bool parseAntiAliasing(const std::string &text, int &samples);
    std::string antiAliasingName(int samples);

    // frame_rate / PS2X_FRAME_RATE: "game", "monitor" or a number (false for anything else).
    bool parseFrameRate(const char *text, int &rate);

    // fast_forward / PS2X_FAST_FORWARD: "2x" .. "10x", a percent (200 .. 1000) or "unlimited" (false for anything else).
    bool parseFastForward(const std::string &text, int &percent);
    std::string fastForwardName(int percent);
    std::string frameRateName(int rate);

    // A port that implements Settings::widescreen says so (any thread, before the window opens): the Video tab offers it.
    void offerWidescreen(bool offered);
    bool widescreenOffered();

    // Before the window opens: the file then the environment over the defaults (the port's window size). The port may
    // then change edited() (its command line) before the window opens.
    void loadAtStartup(int defaultWidth, int defaultHeight);
    // Once the window is open (windowed, at edited()'s size): the mode and render scale loaded.
    void applyAtStartup(SDL_Window *window);
    // Each event (window thread): F11 / Alt+Enter, a windowed resize kept as the size.
    void handleEvent(const SDL_Event &event);
    // Once a frame, before drawing it: requestApply()'s change, PS2X_VIDEO_SCRIPT's steps.
    void frameUpdate();
    // The window is going away.
    void detach();

    // What is applied now, and the settings window's copy of it until Apply.
    const Settings &current();
    Settings &edited();
    // Applies `edited()` to the window at once; requestApply() at the next frameUpdate (from inside a frame: the
    // settings window).
    void apply();
    void requestApply();
    bool save();
    std::string configPath();

    const char *modeName(WindowMode mode);
    // Any thread (a port's in-game menu, on the game's thread): what is applied now, with the sizes and refresh to
    // offer, copied by the window's thread each time it changes; `open` false until the window is open.
    struct Shared
    {
        Settings applied;
        std::vector<std::pair<int, int>> resolutions;
        std::pair<int, int> monitor{0, 0};
        int monitorRefresh = 0;
        bool open = false;
    };
    Shared shared();
    // Any thread: `settings` applied at the next frameUpdate as the Video tab's Apply (it becomes edited() too), and
    // written to video.ini when `save`. A later post before that frame replaces it.
    void post(const Settings &settings, bool save);

    // Sizes to offer: common 4:3 and 16:9 ones that fit the monitor, the monitor's own, and the current one.
    std::vector<std::pair<int, int>> resolutions();
    std::pair<int, int> monitorSize();
    int monitorRefresh(); // Hz, 0 unknown
    // The window's client area now (pixels).
    std::pair<int, int> windowSize();
}
