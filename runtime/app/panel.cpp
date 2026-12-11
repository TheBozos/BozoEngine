// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// The settings window (F2) and the frame rate counter (F3) (bozo/app/panel.h). The window's look (2026-12: sections on
// the left, settings as rows, Controls split between the controller and the keyboard and mouse) is
// bozo/app/settings_tabs.h's.
// - The host (ImGui's context and backends, the keys, the tab bar, the counter) is written fresh for BozoEngine: the
//   fork's panel host lived in a file that cannot move (phase4-inventory.md section 2.2).
// - The Settings window's Video and Controls tabs are moved from the team's lines of the fork's ps2_debug_panel.cpp
//   (2230-2519, phase4-inventory.md section 2.1): raylib's key reads replaced by SDL3 events
//   (input::bindingFromEvent), four players instead of two, no GS scale (kept in video.ini, not applied).
#include "bozo/app/panel.h"

#include "bozo/app/app.h"
#include "bozo/app/frame_pacer.h"
#include "bozo/app/input_bindings.h"
#include "bozo/app/settings_tabs.h"
#include "bozo/app/video_settings.h"
#include "bozo/app/window.h"
#include "bozo/render/gl.h"
#include "bozo/render/renderer.h"

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <numeric>
#include <string>
#include <tuple>
#include <vector>

namespace bozo::app
{
    namespace
    {
        void drawNotice();

        // While a capture burst runs (showCaptureBurst): at the top right, with the pictures written so far.
        std::atomic<bool> s_burst{false};
        std::atomic<uint64_t> s_burstPictures{0};
        void drawCaptureBurst()
        {
            if (!s_burst.load(std::memory_order_relaxed))
                return;
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float pad = 10.0f * ImGui::GetStyle().FontScaleDpi;
            ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - pad, viewport->WorkPos.y + pad),
                                    ImGuiCond_Always, ImVec2(1.0f, 0.0f));
            ImGui::SetNextWindowBgAlpha(0.55f);
            const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                           ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
            if (ImGui::Begin("##capture-burst", nullptr, flags))
                ImGui::Text("Capturing: %llu pictures (F9 stops)",
                            static_cast<unsigned long long>(s_burstPictures.load(std::memory_order_relaxed)));
            ImGui::End();
        }

        // While the game is fast-forwarded (FramePacer::speedPercent, set by the window): its speed at the top left.
        void drawFastForward()
        {
            const uint32_t speed = FramePacer::speedPercent().load(std::memory_order_relaxed);
            if (speed == 100u)
                return;
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float pad = 10.0f * ImGui::GetStyle().FontScaleDpi;
            ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + pad, viewport->WorkPos.y + pad), ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.45f);
            const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                           ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
            if (ImGui::Begin("##fast-forward", nullptr, flags))
            {
                if (speed == 0u)
                    ImGui::TextUnformatted(">> unlimited");
                else if (speed % 100u == 0u)
                    ImGui::Text(">> %ux", speed / 100u);
                else
                    ImGui::Text(">> %u%%", speed);
            }
            ImGui::End();
        }
    }

    namespace
    {
        bool isPadBinding(const input::Binding &binding)
        {
            return binding.source == input::Source::GamepadButton || binding.source == input::Source::GamepadAxis;
        }

        // The system's interface font (Segoe UI on Windows; Noto Sans, DejaVu Sans, Liberation Sans or Cantarell on
        // Linux), else ImGui's own; PS2X_UI_FONT=<.ttf / .otf> picks one, PS2X_UI_FONT=default ImGui's.
        void loadFont()
        {
            ImGuiIO &io = ImGui::GetIO();
            constexpr float kSize = 17.0f;
            std::vector<std::string> candidates;
            const char *chosen = std::getenv("PS2X_UI_FONT");
            if (chosen && std::string(chosen) == "default")
            {
                io.Fonts->AddFontDefault();
                return;
            }
            if (chosen && *chosen)
                candidates.emplace_back(chosen);
#ifdef _WIN32
            const char *root = std::getenv("SystemRoot");
            candidates.push_back(std::string(root && *root ? root : "C:\\Windows") + "\\Fonts\\segoeui.ttf");
#else
            for (const char *path : {"/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "/usr/share/fonts/noto/NotoSans-Regular.ttf",
                                     "/usr/share/fonts/google-noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                                     "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/dejavu/DejaVuSans.ttf",
                                     "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
                                     "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
                                     "/usr/share/fonts/cantarell/Cantarell-VF.otf"})
                candidates.emplace_back(path);
#endif
            for (const std::string &path : candidates)
            {
                std::error_code ec;
                if (std::filesystem::is_regular_file(path, ec) && io.Fonts->AddFontFromFileTTF(path.c_str(), kSize))
                {
                    ImGui::GetStyle().FontSizeBase = kSize;
                    return;
                }
            }
            io.Fonts->AddFontDefault();
        }

        // A binding as the player reads it: "Space", "A", "Mouse left", "Left stick right" (bindingLabel without its
        // "key:" / "pad:" part, the words in sentence case).
        std::string bindingText(const input::Binding &binding, PadStyle style)
        {
            using input::Source;
            switch (binding.source)
            {
            case Source::MouseWheel:
                return binding.direction > 0 ? "Wheel up" : "Wheel down";
            case Source::MouseMove:
                return binding.code == 0 ? (binding.direction > 0 ? "Mouse right" : "Mouse left")
                                         : (binding.direction > 0 ? "Mouse down" : "Mouse up");
            case Source::GamepadAxis:
            {
                static const char *kAxes[][2] = {{"Left stick left", "Left stick right"}, {"Left stick up", "Left stick down"},
                                                 {"Right stick left", "Right stick right"}, {"Right stick up", "Right stick down"},
                                                 {"Left trigger", "Left trigger"}, {"Right trigger", "Right trigger"}};
                if (binding.code >= 0 && binding.code < 6)
                    return kAxes[binding.code][binding.direction > 0 ? 1 : 0];
                break;
            }
            case Source::GamepadButton:
                switch (binding.code)
                {
                case SDL_GAMEPAD_BUTTON_DPAD_UP:
                    return "D-pad up";
                case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
                    return "D-pad down";
                case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
                    return "D-pad left";
                case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
                    return "D-pad right";
                case SDL_GAMEPAD_BUTTON_BACK:
                    return style == PadStyle::PlayStation ? "Share" : "View";
                case SDL_GAMEPAD_BUTTON_START:
                    return style == PadStyle::PlayStation ? "Options" : "Menu";
                case SDL_GAMEPAD_BUTTON_GUIDE:
                    return "Guide";
                case SDL_GAMEPAD_BUTTON_TOUCHPAD:
                    return "Touchpad";
                default:
                    break;
                }
                break;
            default:
                break;
            }
            std::string text = input::bindingLabel(binding, style == PadStyle::Unknown ? PadStyle::Xbox : style);
            if (const size_t colon = text.find(':'); colon != std::string::npos)
                text.erase(0, colon + 1);
            if (binding.source == Source::MouseButton)
                text = "Mouse " + text;
            // A gamepad's names, a letter and F1-F24 stay as they are ("A", "LB", "F5"); the others in sentence case
            // ("LEFT_SHIFT": "Left shift"), the keypad's as Numpad ("KP_0": "Numpad 0").
            if (text.rfind("KP_", 0) == 0)
                text.replace(0, 3, "NUMPAD_");
            const bool keep = binding.source == Source::GamepadButton || text.size() == 1 ||
                              (text.size() <= 3 && text[0] == 'F' && std::isdigit(static_cast<unsigned char>(text[1])));
            if (!keep)
            {
                for (size_t i = 1; i < text.size(); ++i)
                    text[i] = text[i] == '_' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(text[i])));
                if (!text.empty())
                    text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
            }
            return text;
        }

        // A hint in the footer: its key drawn as a cap (not a button: the gamepad's focus skips it), then what it does;
        // left out when it would reach `limit` (the section's buttons).
        void hint(const char *key, const char *what, float limit)
        {
            const ui::Palette &p = ui::palette();
            const float u = ImGui::GetStyle().FontScaleDpi;
            ImDrawList *draw = ImGui::GetWindowDrawList();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const ImVec2 size = ImGui::CalcTextSize(key);
            const float height = ImGui::GetTextLineHeight() + 4.0f * u;
            const float width = std::max(size.x + 12.0f * u, height);
            if (at.x + width + 6.0f * u + ImGui::CalcTextSize(what).x + 16.0f * u > limit)
                return;
            draw->AddRectFilled(at, ImVec2(at.x + width, at.y + height), p.border, 5.0f * u);
            draw->AddText(ImVec2(at.x + (width - size.x) * 0.5f, at.y + (height - size.y) * 0.5f), p.text, key);
            ImGui::Dummy(ImVec2(width, height));
            ImGui::SameLine(0.0f, 6.0f * u);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f * u);
            ImGui::TextDisabled("%s", what);
            ImGui::SameLine(0.0f, 16.0f * u);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 2.0f * u);
        }
    }

    struct Panel::Impl
    {
        SDL_Window *window = nullptr;
        bool ready = false;
        bool settings = false; // F2
        bool focusSettings = false; // just opened: the settings window takes the focus (gamepad navigation)
        bool overlay = false;  // F3
        std::string openTab;   // PS2X_SETTINGS_OPEN's tab, selected once
        std::string iniPath;   // imgui.ini (ImGui keeps the pointer)
        std::string section;   // the settings window's section shown ("Video", "Controls", a port's tab)
        int controlsPlayer = 0;
        bool controlsKeyboard = false; // Controls shows the keyboard and mouse (else the controller)
        bool controlsPicked = false;   // controlsKeyboard chosen (else: the keyboard when no controller is plugged in)
        int bindingAction = -1; // the action an Add waits an input for (-1: none), on controlsKeyboard's device
        double gameFps = 0.0, presentFps = 0.0, frameMs = 0.0;

        void drawSettings();
        void drawVideoTab();
        void drawVideoFooter();
        void drawControlsTab();
        void drawControlsFooter();
        void drawOverlay();
    };

    Panel::Panel() : impl_(new Impl) {}
    Panel::~Panel()
    {
        shutdown();
        delete impl_;
    }

    bool Panel::init(SDL_Window *window, void *glContext)
    {
        Impl &m = *impl_;
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        const std::filesystem::path &user = userDirectory();
        m.iniPath = (user.empty() ? std::filesystem::path("imgui.ini") : user / "imgui.ini").string();
        io.IniFilename = m.iniPath.c_str();
        // The monitor's scale (a 4K screen at 150 %: the panel at 150 %), the system's interface font, the look's style.
        const float scale = std::clamp(SDL_GetWindowDisplayScale(window), 1.0f, 4.0f);
        loadFont();
        ui::applyStyle(scale);
        if (!ImGui_ImplSDL3_InitForOpenGL(window, glContext) || !ImGui_ImplOpenGL3_Init("#version 330"))
        {
            std::fprintf(stderr, "[panel] ImGui's SDL3 / OpenGL 3 backends could not start: no settings window\n");
            ImGui::DestroyContext();
            return false;
        }
        // Every gamepad steers the settings window (any player's), not only the first plugged in.
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoAll);
        m.window = window;
        m.ready = true;
        if (const char *show = std::getenv("PS2X_SHOW_FPS"); show && *show == '1')
            m.overlay = true;
        if (const char *open = std::getenv("PS2X_SETTINGS_OPEN"); open && *open)
        {
            m.settings = true;
            m.focusSettings = true;
            m.openTab = open;
        }
        return true;
    }

    void Panel::shutdown()
    {
        Impl &m = *impl_;
        if (!m.ready)
            return;
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        m.ready = false;
    }

    void Panel::handleEvent(const SDL_Event &event)
    {
        Impl &m = *impl_;
        if (!m.ready)
            return;
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
        {
            if (event.key.scancode == SDL_SCANCODE_F2)
            {
                toggleSettings();
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_F3)
            {
                m.overlay = !m.overlay;
                return;
            }
        }
        ImGui_ImplSDL3_ProcessEvent(&event);
        // Controls: the first input since Add was clicked (mouse input only over the game, not over the panel).
        if (m.settings && m.bindingAction >= 0)
        {
            input::Binding binding;
            // Only the device the Controls section shows: a key pressed on the controller's page (or a button on the
            // keyboard's) is not bound, the wait goes on.
            if (input::bindingFromEvent(event, binding) && isPadBinding(binding) != m.controlsKeyboard)
            {
                const bool mouse = binding.source == input::Source::MouseButton || binding.source == input::Source::MouseWheel ||
                                   binding.source == input::Source::MouseMove;
                if (!(mouse && ImGui::GetIO().WantCaptureMouse))
                {
                    // config() takes the same (non-recursive) mutex: fetched before the lock, as the other callers do.
                    // Under the lock it threw "resource deadlock would occur" at the first input after Add.
                    input::Config &config = input::config();
                    std::lock_guard<std::mutex> lock(input::configMutex());
                    std::vector<input::Binding> &list = config.players[m.controlsPlayer].actions[m.bindingAction];
                    if (std::find(list.begin(), list.end(), binding) == list.end())
                        list.push_back(binding);
                    m.bindingAction = -1;
                }
            }
        }
    }

    void Panel::setRates(double gameFramesPerSecond, double presentsPerSecond, double frameMs)
    {
        impl_->gameFps = gameFramesPerSecond;
        impl_->presentFps = presentsPerSecond;
        impl_->frameMs = frameMs;
    }

    bool Panel::settingsOpen() const { return impl_->ready && impl_->settings; }
    void Panel::toggleSettings()
    {
        Impl &m = *impl_;
        if (!m.ready)
            return;
        m.settings = !m.settings;
        m.focusSettings = m.settings;
        if (!m.settings)
            m.bindingAction = -1;
    }
    bool Panel::holdsGamepads() const { return impl_->ready && impl_->settings; }
    bool Panel::overlayShown() const { return impl_->ready && impl_->overlay; }
    bool Panel::holdsKeyboard() const
    {
        return impl_->ready && impl_->settings && (impl_->bindingAction >= 0 || ImGui::GetIO().WantTextInput);
    }
    bool Panel::holdsMouse() const { return impl_->ready && impl_->settings; }
    void Panel::setCursorHidden(bool hidden)
    {
        if (!impl_->ready)
            return;
        ImGuiIO &io = ImGui::GetIO();
        if (hidden)
            io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        else
            io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
    }

    void Panel::draw()
    {
        Impl &m = *impl_;
        if (!m.ready)
            return;
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if (m.settings)
            m.drawSettings();
        if (m.overlay)
            m.drawOverlay();
        drawNotice();
        drawFastForward();
        drawCaptureBurst();
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }

    // ---- Notices (notify): a save state's result, bottom left for a few seconds ----

    namespace
    {
        std::mutex s_noticeMutex;
        std::string s_notice;
        std::chrono::steady_clock::time_point s_noticeAt;

        void drawNotice()
        {
            std::string text;
            {
                std::lock_guard lock(s_noticeMutex);
                if (s_notice.empty() || std::chrono::steady_clock::now() - s_noticeAt > std::chrono::seconds(4))
                    return;
                text = s_notice;
            }
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float pad = 10.0f * ImGui::GetStyle().FontScaleDpi;
            ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + pad, viewport->WorkPos.y + viewport->WorkSize.y - pad),
                                    ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            ImGui::SetNextWindowBgAlpha(0.55f);
            const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                           ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
            if (ImGui::Begin("##notice", nullptr, flags))
                ImGui::TextUnformatted(text.c_str());
            ImGui::End();
        }
    }

    void showCaptureBurst(bool on, uint64_t pictures)
    {
        s_burstPictures.store(pictures, std::memory_order_relaxed);
        s_burst.store(on, std::memory_order_relaxed);
    }

    void notify(const std::string &text)
    {
        std::lock_guard lock(s_noticeMutex);
        s_notice = text;
        s_noticeAt = std::chrono::steady_clock::now();
    }

    std::string stateSlotPath(int slot)
    {
        std::filesystem::path dir = userDirectory().empty() ? std::filesystem::path("states") : userDirectory() / "states";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return (dir / ("slot" + std::to_string(slot) + ".state")).string();
    }

    std::string stateSlotPicturePath(int slot)
    {
        return std::filesystem::path(stateSlotPath(slot)).replace_extension(".png").string();
    }

    std::string stateSlotSummary(int slot)
    {
        const std::filesystem::path path = stateSlotPath(slot);
        std::error_code ec;
        const auto written = std::filesystem::last_write_time(path, ec);
        if (ec)
            return "Slot " + std::to_string(slot) + ": empty";
        const auto system = std::chrono::clock_cast<std::chrono::system_clock>(written);
        const std::time_t t = std::chrono::system_clock::to_time_t(system);
        char when[32] = "";
        if (const std::tm *local = std::localtime(&t))
            std::strftime(when, sizeof when, "%Y-%m-%d %H:%M", local);
        return "Slot " + std::to_string(slot) + ": saved " + when;
    }

    namespace
    {
        std::atomic<int> s_stateSlot{0};

        // The Save states tab's thumbnails: each slot's picture as a texture, loaded again when its file changes (the
        // window's thread, which owns the GL context; a file still being written fails to load and is tried again).
        struct Thumbnail
        {
            render::gl::GLuint texture = 0;
            std::filesystem::file_time_type loaded{};
            int width = 0, height = 0;
        };
        std::array<Thumbnail, kStateSlots> s_thumbnails;

        const Thumbnail &thumbnail(int slot)
        {
            Thumbnail &t = s_thumbnails[static_cast<size_t>(slot)];
            const std::string path = stateSlotPicturePath(slot);
            std::error_code ec;
            const auto written = std::filesystem::last_write_time(path, ec);
            const render::gl::Api &g = render::gl::api();
            if (ec)
            {
                if (t.texture)
                    g.DeleteTextures(1, &t.texture);
                t = Thumbnail{};
                return t;
            }
            if (t.texture && written == t.loaded)
                return t;
            SDL_Surface *file = SDL_LoadPNG(path.c_str());
            SDL_Surface *rgba = file ? SDL_ConvertSurface(file, SDL_PIXELFORMAT_RGBA32) : nullptr;
            if (rgba)
            {
                if (!t.texture)
                    g.GenTextures(1, &t.texture);
                g.BindTexture(render::gl::kTexture2D, t.texture);
                g.TexParameteri(render::gl::kTexture2D, render::gl::kTextureMinFilter, static_cast<render::gl::GLint>(render::gl::kLinear));
                g.TexParameteri(render::gl::kTexture2D, render::gl::kTextureMagFilter, static_cast<render::gl::GLint>(render::gl::kLinear));
                g.TexParameteri(render::gl::kTexture2D, render::gl::kTextureWrapS, static_cast<render::gl::GLint>(render::gl::kClampToEdge));
                g.TexParameteri(render::gl::kTexture2D, render::gl::kTextureWrapT, static_cast<render::gl::GLint>(render::gl::kClampToEdge));
                g.PixelStorei(render::gl::kUnpackAlignment, 4);
                g.TexImage2D(render::gl::kTexture2D, 0, static_cast<render::gl::GLint>(render::gl::kRgba8), rgba->w, rgba->h, 0,
                             render::gl::kRgba, render::gl::kUnsignedByte, rgba->pixels);
                g.BindTexture(render::gl::kTexture2D, 0);
                t.loaded = written;
                t.width = rgba->w;
                t.height = rgba->h;
                SDL_DestroySurface(rgba);
            }
            if (file)
                SDL_DestroySurface(file);
            return t;
        }
    }
    int stateSlot() { return s_stateSlot.load(std::memory_order_relaxed); }
    void setStateSlot(int slot) { s_stateSlot.store(((slot % kStateSlots) + kStateSlots) % kStateSlots); }

    void registerStateTab(std::function<void(int)> save, std::function<void(int)> load)
    {
        ui::registerTab("Save states", [save, load] {
            ImGui::TextDisabled("F5 saves the selected slot, F7 loads it, F6 / Shift+F6 selects the next / previous.");
            ImGui::Separator();
            const float unit = ImGui::GetStyle().FontScaleDpi;
            const ImVec2 picture(96.0f * unit, 72.0f * unit);
            for (int slot = 0; slot < kStateSlots; ++slot)
            {
                ImGui::PushID(slot);
                const std::string summary = stateSlotSummary(slot);
                const float buttons = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - 120.0f * unit;
                // The picture taken when it was saved (a blank box without one), larger under the pointer.
                const Thumbnail &t = thumbnail(slot);
                const bool hasPicture = t.texture && !summary.ends_with(": empty");
                if (hasPicture)
                {
                    const ImTextureID id = static_cast<ImTextureID>(t.texture);
                    ImGui::Image(id, picture);
                    if (ImGui::BeginItemTooltip())
                    {
                        ImGui::Image(id, ImVec2(static_cast<float>(t.width) * unit, static_cast<float>(t.height) * unit));
                        ImGui::EndTooltip();
                    }
                }
                else
                    ImGui::Dummy(ImVec2(picture.x, ImGui::GetFrameHeight())); // an empty slot's row stays one line
                ImGui::SameLine();
                // The slot's line, centred on its picture (a group: SameLine stays on its line).
                const float groupX = ImGui::GetCursorPosX();
                ImGui::BeginGroup();
                if (hasPicture)
                    ImGui::Dummy(ImVec2(0.0f, (picture.y - ImGui::GetFrameHeight()) * 0.5f - ImGui::GetStyle().ItemSpacing.y));
                if (ImGui::RadioButton(summary.c_str(), stateSlot() == slot))
                    setStateSlot(slot);
                ImGui::SameLine(buttons - groupX);
                if (ImGui::Button("Save"))
                {
                    setStateSlot(slot);
                    save(slot);
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(summary.ends_with(": empty"));
                if (ImGui::Button("Load"))
                {
                    setStateSlot(slot);
                    load(slot);
                }
                ImGui::EndDisabled();
                ImGui::EndGroup();
                ImGui::PopID();
            }
            ImGui::Separator();
            ImGui::TextDisabled("Files: %s", std::filesystem::path(stateSlotPath(0)).parent_path().string().c_str());
        });
    }

    // ---- F3: the frame rate counter ----

    void Panel::Impl::drawOverlay()
    {
        const ImGuiViewport *viewport = ImGui::GetMainViewport();
        const float pad = 10.0f * ImGui::GetStyle().FontScaleDpi;
        ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - pad, viewport->WorkPos.y + pad), ImGuiCond_Always,
                                ImVec2(1.0f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.45f);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
        if (ImGui::Begin("##fps", nullptr, flags))
        {
            // The game's frames a second: what the player gets (the presents can only show those).
            const ImVec4 colour = gameFps >= 59.0 ? ImVec4(0.55f, 1.0f, 0.55f, 1.0f)
                                  : gameFps >= 50.0 ? ImVec4(1.0f, 0.85f, 0.35f, 1.0f)
                                                    : ImVec4(1.0f, 0.45f, 0.4f, 1.0f);
            ImGui::TextColored(colour, "%.1f FPS", gameFps);
            ImGui::TextDisabled("%.1f ms a frame, %.0f presents/s", frameMs, presentFps);
        }
        ImGui::End();
    }

    // ---- F2: the settings window ----
    //
    // The game dimmed behind a panel in the middle: the sections listed on the left (Video, Controls, the port's own
    // tabs, Quit game at the bottom), the section's settings on the right as rows (bozo/app/settings_tabs.h's look), a
    // footer with the gamepad's or the keyboard's hints and the section's buttons. LB / RB step through the sections.

    namespace
    {
        // The section's footer buttons (drawVideoFooter's, drawControlsFooter's): their labels, the primary one last.
        std::vector<const char *> footerLabels(const std::string &section)
        {
            if (section == "Video")
                return {"Revert", "Apply", "Apply and save"};
            if (section == "Controls")
                return {"Reset to defaults", "Save"};
            return {};
        }

        float footerButtonsWidth(const std::string &section)
        {
            const ImGuiStyle &style = ImGui::GetStyle();
            float width = 0.0f;
            for (const char *label : footerLabels(section))
                width += ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
            return width;
        }
    }

    void Panel::Impl::drawSettings()
    {
        const float u = ImGui::GetStyle().FontScaleDpi;
        const ui::Palette &p = ui::palette();
        const ImGuiViewport *viewport = ImGui::GetMainViewport();
        ImGui::GetBackgroundDrawList(const_cast<ImGuiViewport *>(viewport))
            ->AddRectFilled(viewport->Pos, ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y),
                            IM_COL32(4, 6, 10, 165));
        const ImVec2 size(std::min(1000.0f * u, viewport->WorkSize.x * 0.94f), std::min(700.0f * u, viewport->WorkSize.y * 0.92f));
        ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f, viewport->WorkPos.y + viewport->WorkSize.y * 0.5f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(size, ImGuiCond_Always);
        if (focusSettings)
        {
            ImGui::SetNextWindowFocus();
            focusSettings = false;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                                       ImGuiWindowFlags_NoScrollWithMouse;
        const bool shown = ImGui::Begin("Settings##bozo", &settings, flags);
        ImGui::PopStyleVar();
        if (!shown)
        {
            ImGui::End();
            return;
        }

        // The sections: the window's own, then the port's (bozo::app::ui::registerTab).
        const std::vector<ui::Tab> portTabs = ui::tabs();
        std::vector<std::string> sections = {"Video", "Controls"};
        for (const ui::Tab &tab : portTabs)
            sections.push_back(tab.name);
        // PS2X_SETTINGS_OPEN's section, once ("Controls/Keyboard" or "Controls/Controller": that page of Controls).
        if (!openTab.empty())
        {
            std::string name = openTab;
            if (const size_t slash = name.find('/'); slash != std::string::npos)
            {
                controlsKeyboard = name.compare(slash + 1, std::string::npos, "Keyboard") == 0;
                controlsPicked = true;
                name.resize(slash);
            }
            if (std::find(sections.begin(), sections.end(), name) != sections.end())
                section = name;
            openTab.clear();
        }
        if (std::find(sections.begin(), sections.end(), section) == sections.end())
            section = sections.front();
        const auto select = [&](const std::string &name)
        {
            if (name != section)
                bindingAction = -1;
            section = name;
        };
        // LB / RB: the previous / next section (not while a control is held or a popup is open).
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsAnyItemActive() &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && bindingAction < 0)
        {
            const auto at = std::find(sections.begin(), sections.end(), section) - sections.begin();
            const auto count = static_cast<long>(sections.size());
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false))
                select(sections[static_cast<size_t>((at + count - 1) % count)]);
            else if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false))
                select(sections[static_cast<size_t>((at + 1) % count)]);
        }
        if (!settings)
            bindingAction = -1;

        const ImVec2 origin = ImGui::GetWindowPos();
        ImDrawList *windowDraw = ImGui::GetWindowDrawList();
        const float navWidth = 200.0f * u;
        const float rounding = ImGui::GetStyle().WindowRounding;
        // Inside the window's border (its line stays whole, the corners follow it).
        const float border = ImGui::GetStyle().WindowBorderSize;
        windowDraw->AddRectFilled(ImVec2(origin.x + border, origin.y + border), ImVec2(origin.x + navWidth, origin.y + size.y - border), p.nav,
                                  rounding - border, ImDrawFlags_RoundCornersLeft);
        windowDraw->AddLine(ImVec2(origin.x + navWidth, origin.y), ImVec2(origin.x + navWidth, origin.y + size.y), p.border);

        // ---- The sections' list ----
        bool askQuit = false;
        ImGui::SetCursorPos(ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##sections", ImVec2(navWidth, size.y), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
        {
            ImDrawList *draw = ImGui::GetWindowDrawList();
            const auto item = [&](const char *name, bool selected, uint32_t colour)
            {
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const ImVec2 box(navWidth - 20.0f * u, ImGui::GetFrameHeight() + 8.0f * u);
                const bool pressed = ImGui::InvisibleButton(name, box);
                const bool hovered = ImGui::IsItemHovered();
                // The selected one: its whole left edge in the accent, following its rounded corners (the accent's item,
                // then the soft fill over all of it but that edge).
                if (selected)
                {
                    draw->AddRectFilled(at, ImVec2(at.x + box.x, at.y + box.y), p.accent, 8.0f * u);
                    draw->AddRectFilled(ImVec2(at.x + 3.0f * u, at.y), ImVec2(at.x + box.x, at.y + box.y), p.accentSoft, 8.0f * u,
                                        ImDrawFlags_RoundCornersRight);
                }
                else if (hovered)
                    draw->AddRectFilled(at, ImVec2(at.x + box.x, at.y + box.y), p.cardHover, 8.0f * u);
                const ImVec2 text = ImGui::CalcTextSize(name);
                draw->AddText(ImVec2(at.x + 14.0f * u, at.y + (box.y - text.y) * 0.5f), selected ? p.text : colour, name);
                return pressed;
            };
            ImGui::SetCursorPos(ImVec2(18.0f * u, 20.0f * u));
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.25f);
            ImGui::TextUnformatted("Settings");
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(0.0f, 6.0f * u));
            for (const std::string &name : sections)
            {
                ImGui::SetCursorPosX(10.0f * u);
                if (item(name.c_str(), name == section, p.dim))
                    select(name);
            }
            ImGui::SetCursorPos(ImVec2(10.0f * u, size.y - ImGui::GetFrameHeight() - 26.0f * u));
            if (item("Quit game", false, IM_COL32(0xe0, 0x7a, 0x6e, 0xff)))
                askQuit = true;
        }
        ImGui::EndChild();

        // ---- The section ----
        const float footerHeight = ImGui::GetFrameHeight() + 26.0f * u;
        const float contentX = navWidth + 24.0f * u;
        const float contentWidth = size.x - contentX - 16.0f * u;
        ImGui::SetCursorPos(ImVec2(contentX, 20.0f * u));
        ImGui::BeginGroup();
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.35f);
        ImGui::TextUnformatted(section.c_str());
        ImGui::PopFont();
        if (section == "Video")
        {
            const video::Settings &current = video::current();
            ImGui::TextDisabled("Now %d x %d, %s, render scale %d%%, frame rate %s", current.width, current.height,
                                video::modeName(current.mode), static_cast<int>(std::lround(current.renderScale * 100.0f)),
                                video::frameRateName(current.frameRate).c_str());
        }
        else if (section == "Controls")
        {
            // The player, at the title's right.
            static const char *kPlayers[] = {"Player 1", "Player 2", "Player 3", "Player 4"};
            const float width = 360.0f * u;
            const float close = ImGui::GetFrameHeight() + 22.0f * u;
            ImGui::SetCursorScreenPos(ImVec2(origin.x + size.x - close - width, origin.y + 22.0f * u));
            int player = controlsPlayer;
            if (ui::choice("##player", &player, kPlayers, input::kPlayers, width))
            {
                controlsPlayer = player;
                bindingAction = -1;
            }
        }
        ImGui::EndGroup();
        const float bodyTop0 = ImGui::GetCursorPosY();
        // Close, at the top right (F2, or the gamepad's settings button, too).
        {
            const float side = ImGui::GetFrameHeight();
            ImGui::SetCursorPos(ImVec2(size.x - side - 14.0f * u, 14.0f * u));
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##close", ImVec2(side, side)))
                settings = false;
            ImGui::SetItemTooltip("Close (F2)");
            const bool hovered = ImGui::IsItemHovered();
            if (hovered)
                windowDraw->AddRectFilled(at, ImVec2(at.x + side, at.y + side), p.cardHover, 8.0f * u);
            const float r = side * 0.22f;
            const ImVec2 c(at.x + side * 0.5f, at.y + side * 0.5f);
            const uint32_t colour = hovered ? p.text : p.dim;
            windowDraw->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), colour, 1.6f * u);
            windowDraw->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), colour, 1.6f * u);
        }
        const float bodyTop = bodyTop0 + 8.0f * u;
        ImGui::SetCursorPos(ImVec2(contentX, bodyTop));
        ImGui::BeginChild("##body", ImVec2(contentWidth, size.y - bodyTop - footerHeight - 4.0f * u), ImGuiChildFlags_NavFlattened);
        ImGui::PushItemWidth(-FLT_MIN);
        if (section == "Video")
            drawVideoTab();
        else if (section == "Controls")
            drawControlsTab();
        else
            for (const ui::Tab &tab : portTabs)
                if (tab.name == section && tab.draw)
                    tab.draw();
        ImGui::PopItemWidth();
        ImGui::Dummy(ImVec2(0.0f, 8.0f * u));
        ImGui::EndChild();

        // ---- The footer: the hints, the section's buttons ----
        const ImVec2 footer(origin.x + navWidth + 1.0f, origin.y + size.y - footerHeight);
        windowDraw->AddRectFilled(footer, ImVec2(origin.x + size.x - border, origin.y + size.y - border), IM_COL32(0x13, 0x18, 0x21, 0xff),
                                  rounding - border, ImDrawFlags_RoundCornersBottomRight);
        windowDraw->AddLine(footer, ImVec2(origin.x + size.x, footer.y), p.border);
        ImGui::SetCursorScreenPos(ImVec2(footer.x + 22.0f * u, footer.y + (footerHeight - ImGui::GetTextLineHeight() - 4.0f * u) * 0.5f));
        const float buttons = footerButtonsWidth(section);
        const float limit = origin.x + size.x - 18.0f * u - buttons - 12.0f * u;
        if (SDL_HasGamepad())
        {
            hint("LB / RB", "Section", limit);
            hint("A", "Select", limit);
            hint("Guide", "Close", limit);
        }
        else
            hint("F2", "Close", limit);
        ImGui::NewLine();
        ImGui::SetCursorScreenPos(ImVec2(footer.x, footer.y + (footerHeight - ImGui::GetFrameHeight()) * 0.5f));
        if (section == "Video")
            drawVideoFooter();
        else if (section == "Controls")
            drawControlsFooter();

        if (askQuit)
            ImGui::OpenPopup("Quit the game?");
        ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f, viewport->WorkPos.y + viewport->WorkSize.y * 0.5f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22.0f * u, 20.0f * u));
        if (ImGui::BeginPopupModal("Quit the game?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar))
        {
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.2f);
            ImGui::TextUnformatted("Quit the game?");
            ImGui::PopFont();
            ImGui::TextDisabled("Progress since the last save is lost.");
            ImGui::Dummy(ImVec2(0.0f, 6.0f * u));
            if (ui::button("Keep playing"))
                ImGui::CloseCurrentPopup();
            ImGui::SetItemDefaultFocus();
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.25f, 0.22f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.80f, 0.30f, 0.26f, 1.0f));
            if (ImGui::Button("Quit"))
            {
                SDL_Event quit{};
                quit.type = SDL_EVENT_QUIT;
                SDL_PushEvent(&quit);
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor(2);
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
        ImGui::End();
    }

    namespace
    {
        // The section's buttons, right-aligned on the footer's line (the cursor at its left end).
        void footerButtons(std::initializer_list<std::pair<const char *, bool>> buttons, int &pressed)
        {
            const ImGuiStyle &style = ImGui::GetStyle();
            float width = 0.0f;
            for (const auto &[label, primary] : buttons)
                width += ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
            const float right = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x - 18.0f * style.FontScaleDpi;
            ImGui::SetCursorScreenPos(ImVec2(right - width + style.ItemSpacing.x, ImGui::GetCursorScreenPos().y));
            int index = 0;
            pressed = -1;
            for (const auto &[label, primary] : buttons)
            {
                if (index)
                    ImGui::SameLine();
                if (ui::button(label, primary))
                    pressed = index;
                ++index;
            }
        }

        // What an environment variable set at launch says about a setting (it wins over video.ini at the next launch).
        std::string withEnv(std::string text, const char *name)
        {
            if (const char *value = std::getenv(name); value && *value)
                text += std::string(text.empty() ? "" : " ") + "(" + name + "=" + value + " at launch)";
            return text;
        }

        // A choice among values: the names shown, the value's index (-1 when it is none of them).
        template <typename T, size_t N>
        int indexOf(const T (&values)[N], T value)
        {
            for (size_t i = 0; i < N; ++i)
                if (values[i] == value)
                    return static_cast<int>(i);
            return -1;
        }
    }

    void Panel::Impl::drawVideoTab()
    {
        video::Settings &edited = video::edited();

        ui::heading("Display");
        {
            static const char *kModes[] = {"Window", "Fullscreen", "Borderless"};
            int mode = static_cast<int>(edited.mode);
            if (ui::choiceRow("Mode", withEnv("F11 or Alt+Enter also switches.", "PS2X_WINDOW_MODE").c_str(), &mode, kModes, 3))
                edited.mode = static_cast<video::WindowMode>(mode);
        }
        {
            const std::vector<std::pair<int, int>> sizes = video::resolutions();
            const auto [monitorWidth, monitorHeight] = video::monitorSize();
            std::vector<std::pair<int, int>> list = sizes;
            if (std::find(list.begin(), list.end(), std::make_pair(edited.width, edited.height)) == list.end())
                list.insert(list.begin(), {edited.width, edited.height});
            std::vector<std::string> names;
            std::vector<const char *> pointers;
            int index = 0;
            for (size_t i = 0; i < list.size(); ++i)
            {
                const auto [width, height] = list[i];
                const int divisor = std::gcd(width, height);
                int ratioW = divisor ? width / divisor : 0, ratioH = divisor ? height / divisor : 0;
                if (ratioW == 8 && ratioH == 5)
                    ratioW = 16, ratioH = 10;
                std::string text = std::to_string(width) + " x " + std::to_string(height);
                if (ratioW != 0 && ratioW <= 21 && ratioH <= 10)
                    text += "  " + std::to_string(ratioW) + ":" + std::to_string(ratioH);
                else if (std::abs(width * 9 - height * 16) < width / 50)
                    text += "  16:9";
                names.push_back(text);
                if (width == edited.width && height == edited.height)
                    index = static_cast<int>(i);
            }
            for (const std::string &name : names)
                pointers.push_back(name.c_str());
            const bool borderless = edited.mode == video::WindowMode::Borderless;
            std::string note = borderless ? "Borderless covers the monitor (" + std::to_string(monitorWidth) + " x " +
                                                std::to_string(monitorHeight) + "); this is the window's size when it leaves."
                               : edited.mode == video::WindowMode::Fullscreen ? "The monitor is set to this resolution."
                                                                              : "The window can also be resized with the mouse.";
            ImGui::BeginDisabled(borderless);
            if (ui::choiceRow("Resolution", withEnv(note, "PS2X_WINDOW_SIZE").c_str(), &index, pointers.data(), static_cast<int>(pointers.size())))
                std::tie(edited.width, edited.height) = list[static_cast<size_t>(index)];
            ImGui::EndDisabled();
        }
        {
            // The game's rate (as it publishes: 60, or 30 for a game that waits two fields a frame), or the monitor's
            // with the frames between the game's interpolated (a set rate, from video.ini or PS2X_FRAME_RATE, offered too).
            const video::Settings &current = video::current();
            const int refresh = video::monitorRefresh();
            const double measured = render::Renderer::instance().gameFrameRate();
            const int gameRate = measured > 0.0 ? static_cast<int>(std::lround(measured)) : 0;
            std::vector<std::pair<int, std::string>> rates = {
                {0, gameRate > 0 ? "Game's (" + std::to_string(gameRate) + ")" : std::string("Game's")},
                {-1, refresh > 0 ? "Monitor's (" + std::to_string(refresh) + ")" : std::string("Monitor's")}};
            for (const int set : {current.frameRate, edited.frameRate})
                if (set > 0 && std::none_of(rates.begin(), rates.end(), [&](const auto &r) { return r.first == set; }))
                    rates.emplace_back(set, std::to_string(set));
            std::vector<const char *> names;
            int index = 0;
            for (size_t i = 0; i < rates.size(); ++i)
            {
                names.push_back(rates[i].second.c_str());
                if (rates[i].first == edited.frameRate)
                    index = static_cast<int>(i);
            }
            const std::string note = "Above the game's rate, the frames between its own are drawn: smoother on a fast monitor, one "
                                     "frame (" + std::to_string(gameRate > 0 ? static_cast<int>(std::lround(1000.0 / gameRate)) : 17) +
                                     " ms) more input lag. Experimental.";
            if (ui::choiceRow("Frame rate", withEnv(note, "PS2X_FRAME_RATE").c_str(), &index, names.data(), static_cast<int>(names.size())))
                edited.frameRate = rates[static_cast<size_t>(index)].first;
        }
        ui::toggleRow("Pause in the background", withEnv("The game holds while another window has the focus.", "PS2X_PAUSE_IN_BACKGROUND").c_str(),
                      &edited.pauseInBackground);

        ui::heading("Rendering");
        {
            static const float kScales[] = {0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
            static const char *kNames[] = {"50%", "75%", "100%", "150%", "200%"};
            int index = 2;
            for (int i = 0; i < IM_ARRAYSIZE(kScales); ++i)
                if (std::fabs(edited.renderScale - kScales[i]) < 0.01f)
                    index = i;
            if (ui::choiceRow("Render scale", withEnv("The 3D's resolution against the window's; 200% supersamples.", "PS2X_RENDER_SCALE").c_str(),
                              &index, kNames, IM_ARRAYSIZE(kNames)))
                edited.renderScale = kScales[index];
        }
        {
            static const int kSamples[] = {0, 2, 4, 8};
            static const char *kNames[] = {"Off", "2x", "4x", "8x"};
            int index = std::max(0, indexOf(kSamples, edited.antiAliasing));
            if (ui::choiceRow("Anti-aliasing", withEnv("Smooths the 3D's jagged edges (MSAA).", "PS2X_ANTI_ALIASING").c_str(), &index, kNames,
                              IM_ARRAYSIZE(kNames)))
                edited.antiAliasing = kSamples[index];
        }
        {
            static const int kLevels[] = {0, 1, 2, 4, 8, 16};
            static const char *kNames[] = {"Off (as the console)", "Trilinear", "Anisotropic 2x", "Anisotropic 4x", "Anisotropic 8x",
                                           "Anisotropic 16x"};
            int index = std::max(0, indexOf(kLevels, edited.textureSmoothing));
            if (ui::choiceRow("Texture smoothing", withEnv("Distant textures without the shimmer.", "PS2X_TEXTURE_SMOOTHING").c_str(), &index,
                              kNames, IM_ARRAYSIZE(kNames)))
                edited.textureSmoothing = kLevels[index];
        }
        {
            static const uint8_t kFactors[] = {1, 2, 4};
            static const char *kNames[] = {"Off", "2x", "4x"};
            // The port's texture pack has every texture in HD (ui::setUpscaleOffWithTexturePack): off and greyed out while a
            // pack is on.
            const bool locked = ui::upscaleOffWithTexturePack() && !video::texturePackFolder(edited.texturePack).empty();
            if (locked)
            {
                if (edited.textureUpscale.on())
                    edited.textureUpscale.factor = 1;
                if (video::current().textureUpscale.on())
                    video::requestApply();
            }
            int index = std::max(0, indexOf(kFactors, edited.textureUpscale.factor));
            ImGui::BeginDisabled(locked);
            if (ui::choiceRow("Texture upscaling",
                              withEnv(locked ? "Off while the texture pack is on: it has the textures in HD."
                                             : "The game's textures redrawn larger, in the background.",
                                      "PS2X_TEXTURE_UPSCALE")
                                  .c_str(),
                              &index, kNames, IM_ARRAYSIZE(kNames)))
                edited.textureUpscale.factor = kFactors[index];
            ImGui::EndDisabled();
            static const char *kFilters[] = {"Sharp edges", "Smooth"};
            int filter = edited.textureUpscale.filter == render::UpscaleFilter::Smooth ? 1 : 0;
            ImGui::BeginDisabled(!edited.textureUpscale.on());
            if (ui::choiceRow("Upscaling filter", withEnv("", "PS2X_TEXTURE_FILTER").c_str(), &filter, kFilters, 2))
                edited.textureUpscale.filter = filter == 1 ? render::UpscaleFilter::Smooth : render::UpscaleFilter::Edge;
            ImGui::EndDisabled();
        }
        ui::toggleRow("Sharp pixels", withEnv("The HUD's and menus' pixels all one size, their edges sharp.", "PS2X_SHARP_PIXELS").c_str(),
                      &edited.sharpPixels);
        if (video::widescreenOffered())
            ui::toggleRow("Widescreen", withEnv("16:9: more of the scene at the sides where the game can show it.", "PS2X_WIDESCREEN").c_str(),
                          &edited.widescreen);
        // The player's texture pack (docs/texture-replace.md), when there is one: on or off (texture_pack = off).
        {
            static std::string s_lastOn; // a set folder (video.ini, PS2X_TEXTURE_PACK) given back when turned on again
            const bool on = edited.texturePack != "off" && edited.texturePack != "0";
            if (on && !edited.texturePack.empty())
                s_lastOn = edited.texturePack;
            const std::string folder = video::texturePackFolder(on ? edited.texturePack : s_lastOn);
            if (!folder.empty())
            {
                bool use = on;
                if (ui::toggleRow("Texture pack", withEnv("Your replacement textures, from " + folder + ".", "PS2X_TEXTURE_PACK").c_str(), &use))
                    edited.texturePack = use ? s_lastOn : "off";
            }
        }
        // The port's own options for the picture (bozo::app::ui::registerVideoOptions), after the texture pack's.
        if (const std::function<void()> portOptions = ui::videoOptions())
            portOptions();

        ui::heading("Game speed");
        {
            std::vector<int> speeds = {200, 300, 400, 0};
            std::vector<std::string> names = {"2x", "3x", "4x", "Unlimited"};
            if (std::find(speeds.begin(), speeds.end(), edited.fastForward) == speeds.end())
            {
                speeds.push_back(edited.fastForward);
                names.push_back(video::fastForwardName(edited.fastForward));
            }
            std::vector<const char *> pointers;
            for (const std::string &name : names)
                pointers.push_back(name.c_str());
            int index = static_cast<int>(std::find(speeds.begin(), speeds.end(), edited.fastForward) - speeds.begin());
            if (ui::choiceRow("Fast forward", withEnv("The game's speed while Fast forward is held (` by default).", "PS2X_FAST_FORWARD").c_str(),
                              &index, pointers.data(), static_cast<int>(pointers.size())))
                edited.fastForward = speeds[static_cast<size_t>(index)];
        }
    }

    void Panel::Impl::drawVideoFooter()
    {
        int pressed = -1;
        footerButtons({{"Revert", false}, {"Apply", false}, {"Apply and save", true}}, pressed);
        if (pressed == 0)
        {
            video::edited() = video::current();
            notify("Video settings reverted");
        }
        else if (pressed == 1)
        {
            video::requestApply();
            notify("Video settings applied (not saved)");
        }
        else if (pressed == 2)
        {
            video::requestApply();
            notify(video::save() ? "Video settings saved to " + video::configPath() : "Could not write " + video::configPath());
        }
    }

    void Panel::Impl::drawControlsTab()
    {
        input::Config &config = input::config();
        std::mutex &mutex = input::configMutex();
        const float u = ImGui::GetStyle().FontScaleDpi;
        const ui::Palette &p = ui::palette();
        input::Profile &profile = config.players[controlsPlayer];

        // The player's controller, if one is plugged in (its place among them: input.ini's choice, else the player's).
        int gamepad = -1;
        PadStyle style = PadStyle::Unknown;
        {
            std::lock_guard<std::mutex> lock(mutex);
            gamepad = profile.gamepad;
            style = input::padStyle(controlsPlayer, profile.gamepad);
        }
        std::string padName;
        {
            int count = 0;
            SDL_JoystickID *ids = SDL_GetGamepads(&count);
            const int place = gamepad >= 0 ? gamepad : controlsPlayer;
            if (ids && place < count)
                if (const char *name = SDL_GetGamepadNameForID(ids[place]))
                    padName = name;
            SDL_free(ids);
        }
        if (!controlsPicked)
        {
            controlsKeyboard = padName.empty();
            controlsPicked = true;
        }

        // The device: two halves, the shown one filled.
        {
            const float width = ImGui::GetContentRegionAvail().x;
            const float height = ImGui::GetFrameHeight() + 12.0f * u;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImDrawList *draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(at, ImVec2(at.x + width, at.y + height), p.nav, 10.0f * u);
            const char *names[] = {"Controller", "Keyboard and mouse"};
            for (int i = 0; i < 2; ++i)
            {
                const ImVec2 min(at.x + 4.0f * u + i * (width * 0.5f), at.y + 4.0f * u);
                const ImVec2 max(at.x + (i + 1) * (width * 0.5f) - (i ? 4.0f * u : 2.0f * u), at.y + height - 4.0f * u);
                ImGui::SetCursorScreenPos(min);
                ImGui::PushID(i);
                if (ImGui::InvisibleButton("##device", ImVec2(max.x - min.x, max.y - min.y)) && controlsKeyboard != (i == 1))
                {
                    controlsKeyboard = i == 1;
                    bindingAction = -1;
                }
                ImGui::PopID();
                const bool selected = controlsKeyboard == (i == 1);
                const bool hovered = ImGui::IsItemHovered();
                if (selected || hovered)
                    draw->AddRectFilled(min, max, selected ? (hovered ? p.accentHover : p.accent) : p.cardHover, 8.0f * u);
                const ImVec2 text = ImGui::CalcTextSize(names[i]);
                draw->AddText(ImVec2((min.x + max.x - text.x) * 0.5f, (min.y + max.y - text.y) * 0.5f), selected ? IM_COL32_WHITE : p.dim, names[i]);
            }
            ImGui::SetCursorScreenPos(at);
            ImGui::Dummy(ImVec2(width, height));
        }

        if (!controlsKeyboard)
        {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 4.0f * u);
            if (padName.empty())
                ImGui::TextDisabled("No controller plugged in for player %d.", controlsPlayer + 1);
            else
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(p.good), "%s", padName.c_str());

            ui::heading("Controller");
            {
                static const char *kPads[] = {"Automatic", "1", "2", "3", "4"};
                int index = gamepad + 1;
                if (ui::choiceRow("Controller used", "Automatic: player n's is the nth plugged in.", &index, kPads, IM_ARRAYSIZE(kPads)))
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    profile.gamepad = std::clamp(index - 1, -1, 3);
                }
            }
            {
                ui::beginRow("Rumble", "How strongly it vibrates when the game asks.");
                const float test = ImGui::CalcTextSize("Test").x + ImGui::GetStyle().FramePadding.x * 2.0f;
                ImGui::SetNextItemWidth(ui::rowWidth() - test - ImGui::GetStyle().ItemSpacing.x);
                bool focused;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    ImGui::SliderInt("##rumble", &profile.rumble, 0, 100, profile.rumble ? "%d%%" : "Off", ImGuiSliderFlags_AlwaysClamp);
                    focused = ImGui::IsItemFocused();
                }
                ImGui::SameLine();
                if (ui::button("Test"))
                    input::testRumble(controlsPlayer);
                ui::endRow(focused);
            }
        }
        else
        {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 4.0f * u);
            ImGui::TextDisabled("For a mouse binding, click, roll the wheel or move the mouse outside this panel.");
        }

        // The bindings of the device shown: each action's as key caps (one clicked is removed), + waits for a new one.
        const auto group = [&](const char *title, int first, int end)
        {
            ui::heading(title);
            for (int action = first; action < end; ++action)
            {
                ImGui::PushID(action);
                ui::beginRow(input::actionLabel(action), nullptr);
                const float left = ImGui::GetCursorScreenPos().x;
                const float right = left + ui::rowWidth();
                bool focused = false;
                const auto place = [&](const std::string &text)
                {
                    // On the same line while it fits, else on the next.
                    const float width = std::max(ImGui::CalcTextSize(text.c_str()).x + 16.0f * u, 26.0f * u);
                    if (ImGui::GetCursorScreenPos().x > left && ImGui::GetCursorScreenPos().x + width > right)
                        ImGui::SetCursorScreenPos(ImVec2(left, ImGui::GetCursorScreenPos().y + ImGui::GetFrameHeight() + 2.0f * u));
                };
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    std::vector<input::Binding> &list = profile.actions[action];
                    for (size_t i = 0; i < list.size(); ++i)
                    {
                        if (isPadBinding(list[i]) == controlsKeyboard)
                            continue;
                        const std::string text = bindingText(list[i], style);
                        place(text);
                        ImGui::PushID(static_cast<int>(i));
                        const ImVec2 at = ImGui::GetCursorScreenPos();
                        const bool removed = ui::keyCap(text.c_str());
                        focused |= ImGui::IsItemFocused();
                        ImGui::SetItemTooltip("Remove");
                        ImGui::PopID();
                        if (removed)
                        {
                            list.erase(list.begin() + static_cast<long>(i));
                            break;
                        }
                        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetItemRectMax().x + 6.0f * u, at.y));
                    }
                }
                const char *add = bindingAction == action ? (controlsKeyboard ? "Press a key..." : "Press a button...") : "+";
                place(add);
                if (ui::keyCap(add, bindingAction == action))
                    bindingAction = bindingAction == action ? -1 : action; // the next input event (Panel::handleEvent)
                focused |= ImGui::IsItemFocused();
                ImGui::SetItemTooltip(bindingAction == action ? "Cancel" : "Add a binding");
                ui::endRow(focused);
                ImGui::PopID();
            }
        };
        group("Buttons", input::Up, input::LeftStickLeft);
        group("Sticks", input::LeftStickLeft, input::kFirstWindowAction);
        group("Window", input::kFirstWindowAction, input::ActionCount);

        if (controlsKeyboard)
        {
            ui::heading("Mouse");
            std::lock_guard<std::mutex> lock(mutex);
            ui::sliderRow("Sensitivity", "How far the mouse's speed pushes a stick it is bound to.", &config.mouse.sensitivity, 0.1f, 5.0f, "%.2f");
            ui::toggleRow("Invert Y", nullptr, &config.mouse.invertY);
            ui::toggleRow("Capture the cursor while playing", "Hidden and held in the window; F2 gives it back.", &config.mouse.capture);
        }
    }

    void Panel::Impl::drawControlsFooter()
    {
        int pressed = -1;
        footerButtons({{"Reset to defaults", false}, {"Save", true}}, pressed);
        if (pressed == 0)
        {
            input::resetToDefaults();
            notify("Controls reset to the defaults (not saved)");
        }
        else if (pressed == 1)
            notify(input::save() ? "Controls saved to " + input::configPath() : "Could not write " + input::configPath());
    }
}
