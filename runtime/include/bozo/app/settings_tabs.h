// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// Tabs a port adds to the settings window (F2, bozo/app/panel.h) beside Controls and Video: a name and a callback
// drawing ImGui widgets, called on the window's thread each frame the tab is open (inside the section's scrolling
// area; the rows below give it the window's look). Register from the port's install (any thread, before or after the
// window opens). Moved from the team's ps2_debug_ui (phase 4, milestone M4). In bozo_ui (ImGui's core, no SDL3): a headless program keeps the tabs and never
// draws them; code that includes imgui.h guards it with BOZO_SETTINGS_UI (defined by linking bozo_ui).
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace bozo::app::ui
{
    struct Tab
    {
        std::string name;
        std::function<void()> draw;
    };

    // A second registration under the same name replaces the first.
    void registerTab(const std::string &name, std::function<void()> draw);
    // A copy, in registration order.
    std::vector<Tab> tabs();

    // Options a port adds to the Video tab, drawn after the engine's picture options and the texture pack's (ImGui widgets or the rows below,
    // the window's thread). A second registration replaces the first; none: nothing drawn.
    void registerVideoOptions(std::function<void()> draw);
    std::function<void()> videoOptions();

    // A port whose texture pack has every texture in HD: the textures' upscaling off and greyed out in the Video tab
    // while a texture pack is on (it would only make slow copies of what the pack lacks). Off by default.
    void setUpscaleOffWithTexturePack(bool on);
    bool upscaleOffWithTexturePack();

    // ---- The settings window's look, for a tab's own settings (call from its draw callback) ----
    // A tab's settings as rows: the label (and a line saying what it does) on the left, its control on the right, on a
    // rounded card that is outlined while a gamepad or the keyboard is on it. Each returns true when the value changed.
    // The ids are the labels (ImGui::PushID around repeated labels). `description` may be null.

    // A small heading above a group of rows.
    void heading(const char *text);
    // An on / off switch.
    bool toggleRow(const char *label, const char *description, bool *value);
    // One of a few choices: side by side buttons when they fit the row, else the choice between two arrows.
    bool choiceRow(const char *label, const char *description, int *index, const char *const *names, int count);
    // A number dragged between two bounds (`format`: printf's, "%d%%" ...).
    bool sliderRow(const char *label, const char *description, int *value, int min, int max, const char *format);
    bool sliderRow(const char *label, const char *description, float *value, float min, float max, const char *format);
    // A row with any control: beginRow draws the left side and leaves the cursor on the right side (rowWidth() wide);
    // endRow closes the card. `focused` outlines the card (ImGui::IsItemFocused() of the control, for one widget).
    void beginRow(const char *label, const char *description);
    float rowWidth();
    void endRow(bool focused = false);
    // The look's widgets alone (inside beginRow / endRow, or anywhere).
    bool toggle(const char *id, bool *value);
    // ImGui::Checkbox's stand-in: a switch with its label at its right (the text before "##" shown).
    bool checkbox(const char *label, bool *value);
    bool choice(const char *id, int *index, const char *const *names, int count, float width);
    // A key, button or mouse input drawn as a key cap; true when clicked. `accent`: the highlighted cap (waiting).
    bool keyCap(const char *text, bool accent = false);
    // A row of buttons at the right of the line: the primary one filled with the accent colour.
    bool button(const char *label, bool primary = false);

    // The look's colours (packed ImU32 / IM_COL32, alpha in the high byte) and its ImGui style (the panel sets it up).
    struct Palette
    {
        uint32_t panel, nav, card, cardHover, border, text, dim, accent, accentHover, accentSoft, focus, good, warning;
    };
    const Palette &palette();
    // ImGui's colours and sizes set to the look, at a monitor's scale (1: 100 %).
    void applyStyle(float scale);
}
