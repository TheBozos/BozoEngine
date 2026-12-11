// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// The settings window's port tabs (bozo/app/settings_tabs.h), moved from the team's ps2_debug_ui.cpp; and the window's
// look, written fresh: the colours, ImGui's style, and the rows, switches, choices and key caps its tabs are drawn with.
#include "bozo/app/settings_tabs.h"

#include "imgui.h"
#include "imgui_internal.h" // ImGui::RenderArrow

#include <algorithm>
#include <cmath>
#include <mutex>

namespace bozo::app::ui
{
    namespace
    {
        std::mutex g_mutex;
        std::vector<Tab> g_tabs;
    }

    void registerTab(const std::string &name, std::function<void()> draw)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (Tab &tab : g_tabs)
            if (tab.name == name)
            {
                tab.draw = std::move(draw);
                return;
            }
        g_tabs.push_back(Tab{name, std::move(draw)});
    }

    std::vector<Tab> tabs()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return g_tabs;
    }

    namespace
    {
        std::function<void()> g_videoOptions;
        bool g_upscaleOffWithPack = false;
    }

    void registerVideoOptions(std::function<void()> draw)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_videoOptions = std::move(draw);
    }

    std::function<void()> videoOptions()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return g_videoOptions;
    }

    void setUpscaleOffWithTexturePack(bool on)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_upscaleOffWithPack = on;
    }

    bool upscaleOffWithTexturePack()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return g_upscaleOffWithPack;
    }

    // ---- The look ----

    const Palette &palette()
    {
        // Dark slate cards on a darker panel, one blue accent.
        static const Palette p{
            IM_COL32(0x16, 0x1b, 0x24, 0xff), // panel
            IM_COL32(0x11, 0x15, 0x1d, 0xff), // nav
            IM_COL32(0x1b, 0x21, 0x2c, 0xff), // card
            IM_COL32(0x21, 0x28, 0x35, 0xff), // cardHover
            IM_COL32(0x2a, 0x32, 0x42, 0xff), // border
            IM_COL32(0xe8, 0xeb, 0xf1, 0xff), // text
            IM_COL32(0x87, 0x92, 0xa6, 0xff), // dim
            IM_COL32(0x2d, 0x79, 0xc7, 0xff), // accent
            IM_COL32(0x3a, 0x8a, 0xd8, 0xff), // accentHover
            IM_COL32(0x1f, 0x35, 0x50, 0xff), // accentSoft
            IM_COL32(0x4d, 0x9c, 0xf0, 0xff), // focus
            IM_COL32(0x7f, 0xd1, 0xa8, 0xff), // good
            IM_COL32(0xe8, 0xb8, 0x5c, 0xff), // warning
        };
        return p;
    }

    void applyStyle(float scale)
    {
        const Palette &p = palette();
        ImGuiStyle &style = ImGui::GetStyle();
        const float fontSize = style.FontSizeBase;
        style = ImGuiStyle();
        style.FontSizeBase = fontSize;
        style.WindowPadding = ImVec2(16, 16);
        style.FramePadding = ImVec2(10, 6);
        style.ItemSpacing = ImVec2(10, 8);
        style.ItemInnerSpacing = ImVec2(8, 6);
        style.ScrollbarSize = 10;
        style.GrabMinSize = 12;
        style.WindowRounding = 14;
        style.ChildRounding = 10;
        style.FrameRounding = 8;
        style.PopupRounding = 10;
        style.ScrollbarRounding = 8;
        style.GrabRounding = 8;
        style.TabRounding = 8;
        style.WindowBorderSize = 1;
        style.ChildBorderSize = 0;
        style.PopupBorderSize = 1;
        style.FrameBorderSize = 0;
        style.WindowTitleAlign = ImVec2(0.5f, 0.5f);
        style.ScaleAllSizes(scale);
        style.FontScaleDpi = scale;

        const auto c = [](uint32_t packed, float alpha = 1.0f)
        {
            ImVec4 v = ImGui::ColorConvertU32ToFloat4(packed);
            v.w *= alpha;
            return v;
        };
        ImVec4 *col = style.Colors;
        col[ImGuiCol_Text] = c(p.text);
        col[ImGuiCol_TextDisabled] = c(p.dim);
        col[ImGuiCol_WindowBg] = c(p.panel);
        col[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
        col[ImGuiCol_PopupBg] = c(p.panel);
        col[ImGuiCol_Border] = c(p.border);
        col[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
        // Plain ImGui widgets (a port's tab without the rows): a check box, a combo, an input lighter than the panel.
        col[ImGuiCol_FrameBg] = c(p.border);
        col[ImGuiCol_FrameBgHovered] = ImVec4(0.23f, 0.27f, 0.35f, 1.0f);
        col[ImGuiCol_FrameBgActive] = c(p.accentSoft);
        col[ImGuiCol_TitleBg] = c(p.nav);
        col[ImGuiCol_TitleBgActive] = c(p.nav);
        col[ImGuiCol_TitleBgCollapsed] = c(p.nav);
        col[ImGuiCol_MenuBarBg] = c(p.nav);
        col[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
        col[ImGuiCol_ScrollbarGrab] = c(p.border);
        col[ImGuiCol_ScrollbarGrabHovered] = c(p.dim, 0.6f);
        col[ImGuiCol_ScrollbarGrabActive] = c(p.dim);
        col[ImGuiCol_CheckMark] = c(p.focus);
        col[ImGuiCol_SliderGrab] = c(p.accent);
        col[ImGuiCol_SliderGrabActive] = c(p.accentHover);
        col[ImGuiCol_Button] = c(p.border);
        col[ImGuiCol_ButtonHovered] = c(p.dim, 0.45f);
        col[ImGuiCol_ButtonActive] = c(p.accentSoft);
        col[ImGuiCol_Header] = c(p.accentSoft);
        col[ImGuiCol_HeaderHovered] = c(p.cardHover);
        col[ImGuiCol_HeaderActive] = c(p.accentSoft);
        col[ImGuiCol_Separator] = c(p.border);
        col[ImGuiCol_SeparatorHovered] = c(p.focus);
        col[ImGuiCol_SeparatorActive] = c(p.focus);
        col[ImGuiCol_ResizeGrip] = ImVec4(0, 0, 0, 0);
        col[ImGuiCol_ResizeGripHovered] = c(p.focus, 0.6f);
        col[ImGuiCol_ResizeGripActive] = c(p.focus);
        col[ImGuiCol_Tab] = c(p.nav);
        col[ImGuiCol_TabHovered] = c(p.cardHover);
        col[ImGuiCol_TabSelected] = c(p.accentSoft);
        col[ImGuiCol_TabSelectedOverline] = c(p.accent);
        col[ImGuiCol_TabDimmed] = c(p.nav);
        col[ImGuiCol_TabDimmedSelected] = c(p.accentSoft);
        col[ImGuiCol_TableHeaderBg] = c(p.nav);
        col[ImGuiCol_TableBorderStrong] = c(p.border);
        col[ImGuiCol_TableBorderLight] = c(p.border, 0.6f);
        col[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
        col[ImGuiCol_TableRowBgAlt] = c(p.card, 0.6f);
        col[ImGuiCol_TextSelectedBg] = c(p.accent, 0.45f);
        col[ImGuiCol_NavCursor] = c(p.focus);
        col[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.55f);
    }

    namespace
    {
        float unit() { return ImGui::GetStyle().FontScaleDpi; }

        // The open row (beginRow / endRow): rows do not nest. `focused`: one of its widgets has the gamepad's or the
        // keyboard's focus (the look's widgets note it).
        struct Row
        {
            ImVec2 start;
            float width = 0.0f;
            float leftBottom = 0.0f;
            bool open = false;
            bool focused = false;
        } g_row;

        constexpr float kPad = 14.0f;      // inside a card
        constexpr float kGap = 6.0f;       // between cards
        constexpr float kLeftShare = 0.5f; // the label's side of the row

        void noteFocus()
        {
            if (g_row.open && ImGui::IsItemFocused())
                g_row.focused = true;
        }
    }

    void heading(const char *text)
    {
        ImGui::Dummy(ImVec2(0.0f, 6.0f * unit()));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(palette().dim));
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.85f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 4.0f * unit());
        ImGui::TextUnformatted(text);
        ImGui::PopFont();
        ImGui::PopStyleColor();
    }

    void beginRow(const char *label, const char *description)
    {
        const float u = unit();
        ImDrawList *draw = ImGui::GetWindowDrawList();
        draw->ChannelsSplit(2);
        draw->ChannelsSetCurrent(1);
        ImGui::PushID(label);
        g_row = Row{};
        g_row.open = true;
        g_row.start = ImGui::GetCursorScreenPos();
        g_row.width = ImGui::GetContentRegionAvail().x;
        const float pad = kPad * u;
        const float top = g_row.start.y + pad * 0.75f;
        const bool described = description && *description;
        // The left side: the label, the description under it in the dim colour, wrapped to the left half; a label alone
        // centred on a one-line control.
        ImGui::SetCursorScreenPos(
            ImVec2(g_row.start.x + pad, top + (described ? 0.0f : (ImGui::GetFrameHeight() - ImGui::GetTextLineHeight()) * 0.5f)));
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + g_row.width * kLeftShare - pad);
        ImGui::TextUnformatted(label);
        if (described)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(palette().dim));
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.86f);
            ImGui::TextWrapped("%s", description);
            ImGui::PopFont();
            ImGui::PopStyleColor();
        }
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        g_row.leftBottom = ImGui::GetItemRectMax().y;
        // The right side: a one-line control centred on the left's height.
        const float leftHeight = std::max(g_row.leftBottom - top, ImGui::GetFrameHeight());
        const float controlY = top + std::max(0.0f, (leftHeight - ImGui::GetFrameHeight()) * 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(g_row.start.x + g_row.width * kLeftShare + pad, controlY));
    }

    float rowWidth()
    {
        return g_row.width * (1.0f - kLeftShare) - 2.0f * kPad * unit();
    }

    void endRow(bool focused)
    {
        if (!g_row.open)
            return;
        const float u = unit();
        const float pad = kPad * u;
        const float bottom = std::max(g_row.leftBottom, ImGui::GetItemRectMax().y) + pad * 0.75f;
        const ImVec2 min = g_row.start, max(g_row.start.x + g_row.width, bottom);
        ImDrawList *draw = ImGui::GetWindowDrawList();
        draw->ChannelsSetCurrent(0);
        const Palette &p = palette();
        const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseHoveringRect(min, max);
        draw->AddRectFilled(min, max, hovered ? p.cardHover : p.card, 10.0f * u);
        if ((focused || g_row.focused) && ImGui::GetIO().NavVisible)
            draw->AddRect(min, max, p.focus, 10.0f * u, 0, 2.0f * u);
        draw->ChannelsMerge();
        ImGui::PopID();
        g_row.open = false;
        ImGui::SetCursorScreenPos(ImVec2(min.x, max.y));
        ImGui::Dummy(ImVec2(g_row.width, std::max(0.0f, kGap * u - ImGui::GetStyle().ItemSpacing.y)));
    }

    bool toggle(const char *id, bool *value)
    {
        const float u = unit();
        const Palette &p = palette();
        const ImVec2 size(40.0f * u, 22.0f * u);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton(id, size);
        noteFocus();
        if (pressed)
            *value = !*value;
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const bool hovered = ImGui::IsItemHovered();
        const uint32_t track = *value ? (hovered ? p.accentHover : p.accent) : (hovered ? p.dim : p.border);
        draw->AddRectFilled(at, ImVec2(at.x + size.x, at.y + size.y), track, size.y * 0.5f);
        const float x = *value ? at.x + size.x - size.y * 0.5f : at.x + size.y * 0.5f;
        draw->AddCircleFilled(ImVec2(x, at.y + size.y * 0.5f), size.y * 0.5f - 3.0f * u, *value ? IM_COL32_WHITE : p.text);
        return pressed;
    }

    bool checkbox(const char *label, bool *value)
    {
        const float u = unit();
        ImGui::PushID(label);
        ImGui::BeginGroup();
        const float lift = (ImGui::GetFrameHeight() - 22.0f * u) * 0.5f;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + lift));
        bool changed = toggle("##switch", value);
        const char *end = ImGui::FindRenderedTextEnd(label);
        if (end != label)
        {
            // The label clicks the switch too.
            ImGui::SameLine(0.0f, 8.0f * u);
            ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, at.y));
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(label, end);
            if (ImGui::IsItemClicked())
            {
                *value = !*value;
                changed = true;
            }
        }
        ImGui::EndGroup();
        ImGui::PopID();
        return changed;
    }

    namespace
    {
        constexpr float kChoicePad = 20.0f; // around a choice's name
        constexpr float kChoiceGap = 2.0f;

        float choicesWidth(const char *const *names, int count)
        {
            const float u = unit();
            float width = 4.0f * u;
            for (int i = 0; i < count; ++i)
                width += ImGui::CalcTextSize(names[i]).x + kChoicePad * u + kChoiceGap * u;
            return width;
        }

        // Side by side buttons on a dark track, the selected one filled with the accent.
        bool choiceButtons(int *index, const char *const *names, int count)
        {
            const float u = unit();
            const Palette &p = palette();
            const float height = ImGui::GetFrameHeight();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImDrawList *draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(at, ImVec2(at.x + choicesWidth(names, count), at.y + height), p.nav, 8.0f * u);
            bool changed = false;
            float x = at.x + 3.0f * u;
            for (int i = 0; i < count; ++i)
            {
                ImGui::PushID(i);
                const ImVec2 text = ImGui::CalcTextSize(names[i]);
                const float w = text.x + kChoicePad * u;
                const ImVec2 min(x, at.y + 3.0f * u), max(x + w, at.y + height - 3.0f * u);
                ImGui::SetCursorScreenPos(min);
                if (ImGui::InvisibleButton("##choice", ImVec2(max.x - min.x, max.y - min.y)) && *index != i)
                {
                    *index = i;
                    changed = true;
                }
                noteFocus();
                const bool selected = *index == i;
                const bool hovered = ImGui::IsItemHovered();
                if (selected)
                    draw->AddRectFilled(min, max, hovered ? p.accentHover : p.accent, 6.0f * u);
                else if (hovered)
                    draw->AddRectFilled(min, max, p.cardHover, 6.0f * u);
                draw->AddText(ImVec2(x + (w - text.x) * 0.5f, at.y + (height - text.y) * 0.5f), selected ? IM_COL32_WHITE : p.dim,
                              names[i]);
                x += w + kChoiceGap * u;
                ImGui::PopID();
            }
            ImGui::SetCursorScreenPos(at);
            ImGui::Dummy(ImVec2(x - at.x, height));
            return changed;
        }

        // The choice between two arrows (a long list, or a narrow row): the arrows step, wrapping round.
        bool choiceArrows(int *index, const char *const *names, int count, float width)
        {
            const float u = unit();
            const Palette &p = palette();
            const float height = ImGui::GetFrameHeight();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImDrawList *draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(at, ImVec2(at.x + width, at.y + height), p.nav, 8.0f * u);
            bool changed = false;
            const float arrow = height;
            const auto step = [&](const char *id, float x, int delta, ImGuiDir dir)
            {
                ImGui::SetCursorScreenPos(ImVec2(x, at.y));
                if (ImGui::InvisibleButton(id, ImVec2(arrow, height)) && count > 0)
                {
                    *index = ((*index + delta) % count + count) % count;
                    changed = true;
                }
                noteFocus();
                const bool hovered = ImGui::IsItemHovered();
                if (hovered)
                    draw->AddRectFilled(ImVec2(x + 2.0f * u, at.y + 2.0f * u), ImVec2(x + arrow - 2.0f * u, at.y + height - 2.0f * u),
                                        p.cardHover, 6.0f * u);
                const float s = ImGui::GetFontSize() * 0.55f;
                ImGui::RenderArrow(draw, ImVec2(x + (arrow - s) * 0.5f, at.y + (height - s) * 0.5f), hovered ? p.text : p.dim, dir, 0.55f);
            };
            step("##previous", at.x, -1, ImGuiDir_Left);
            step("##next", at.x + width - arrow, 1, ImGuiDir_Right);
            const char *name = *index >= 0 && *index < count ? names[*index] : "";
            const ImVec2 text = ImGui::CalcTextSize(name);
            draw->PushClipRect(ImVec2(at.x + arrow, at.y), ImVec2(at.x + width - arrow, at.y + height), true);
            draw->AddText(ImVec2(at.x + (width - text.x) * 0.5f, at.y + (height - text.y) * 0.5f), p.text, name);
            draw->PopClipRect();
            ImGui::SetCursorScreenPos(at);
            ImGui::Dummy(ImVec2(width, height));
            return changed;
        }
    }

    bool choice(const char *id, int *index, const char *const *names, int count, float width)
    {
        ImGui::PushID(id);
        bool changed;
        const float fits = choicesWidth(names, count);
        if (fits <= width)
        {
            // Right-aligned in the width given.
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(ImVec2(at.x + width - fits, at.y));
            changed = choiceButtons(index, names, count);
        }
        else
            changed = choiceArrows(index, names, count, width);
        ImGui::PopID();
        return changed;
    }

    bool keyCap(const char *text, bool accent)
    {
        const float u = unit();
        const Palette &p = palette();
        const ImVec2 size = ImGui::CalcTextSize(text);
        const ImVec2 box(std::max(size.x + 16.0f * u, 26.0f * u), ImGui::GetFrameHeight() - 2.0f * u);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton(text, box);
        noteFocus();
        const bool hovered = ImGui::IsItemHovered();
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const uint32_t fill = accent ? (hovered ? p.accentHover : p.accent) : hovered ? IM_COL32(0x3a, 0x44, 0x58, 0xff) : p.border;
        draw->AddRectFilled(at, ImVec2(at.x + box.x, at.y + box.y), fill, 6.0f * u);
        // A darker lower edge: a key cap.
        draw->AddRectFilled(ImVec2(at.x, at.y + box.y - 3.0f * u), ImVec2(at.x + box.x, at.y + box.y), IM_COL32(0, 0, 0, 80), 6.0f * u,
                            ImDrawFlags_RoundCornersBottom);
        draw->AddText(ImVec2(at.x + (box.x - size.x) * 0.5f, at.y + (box.y - size.y) * 0.5f - 1.0f * u), accent ? IM_COL32_WHITE : p.text, text);
        return pressed;
    }

    bool button(const char *label, bool primary)
    {
        const Palette &p = palette();
        if (primary)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::ColorConvertU32ToFloat4(p.accent));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::ColorConvertU32ToFloat4(p.accentHover));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::ColorConvertU32ToFloat4(p.accentSoft));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
        }
        const bool pressed = ImGui::Button(label);
        noteFocus();
        if (primary)
            ImGui::PopStyleColor(4);
        return pressed;
    }

    bool toggleRow(const char *label, const char *description, bool *value)
    {
        beginRow(label, description);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(at.x + rowWidth() - 40.0f * unit(), at.y + (ImGui::GetFrameHeight() - 22.0f * unit()) * 0.5f));
        const bool changed = toggle("##toggle", value);
        endRow();
        return changed;
    }

    bool choiceRow(const char *label, const char *description, int *index, const char *const *names, int count)
    {
        beginRow(label, description);
        const bool changed = choice("##choice", index, names, count, rowWidth());
        endRow();
        return changed;
    }

    bool sliderRow(const char *label, const char *description, int *value, int min, int max, const char *format)
    {
        beginRow(label, description);
        ImGui::SetNextItemWidth(rowWidth());
        const bool changed = ImGui::SliderInt("##slider", value, min, max, format, ImGuiSliderFlags_AlwaysClamp);
        endRow(ImGui::IsItemFocused());
        return changed;
    }

    bool sliderRow(const char *label, const char *description, float *value, float min, float max, const char *format)
    {
        beginRow(label, description);
        ImGui::SetNextItemWidth(rowWidth());
        const bool changed = ImGui::SliderFloat("##slider", value, min, max, format, ImGuiSliderFlags_AlwaysClamp);
        endRow(ImGui::IsItemFocused());
        return changed;
    }
}
