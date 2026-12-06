/*
 * This file is part of vimix - video live mixer
 *
 * **Copyright** (C) 2019-2023 Bruno Herbelin <bruno.herbelin@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
**/

#include "imgui.h"
#include <map>
#include <algorithm>
#include <string>
#include <regex>
#include <cctype>

#ifdef _WIN32
#  include <windows.h>
#  include <shellapi.h>
#endif

#define MILISECOND 1000000UL
#define SECOND 1000000000UL
#define MINUTE 60000000000UL

#include <glad/glad.h>

#include "defines.h"
#include "Resource.h"
#include "GstToolkit.h"
#include "BaseToolkit.h"
#include "SystemToolkit.h"
#include "IconsVimixImage.h"

#include "ImGuiToolkit.h"
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnontrivial-memcall"
#endif
#include "imgui_internal.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

bool tooltips_enabled = true;
unsigned int textureicons = 0;
std::map <ImGuiToolkit::font_style, ImFont*>fontmap;


void ImGuiToolkit::ButtonOpenUrl( const char* label, const char* url, const ImVec2& size_arg )
{
    char _label[512];
    snprintf( _label, 512, "%s  %s", ICON_FA_EXTERNAL_LINK_ALT, label );

    if ( ImGui::Button(_label, size_arg) )
        SystemToolkit::open(url);
}


bool ImGuiToolkit::ButtonToggle( const char* label, bool* toggle, const char *tooltip)
{
    const ImVec4* colors = ImGui::GetStyle().Colors;
    const auto active = *toggle;
    if( active ) {
        ImGui::PushStyleColor( ImGuiCol_Button, colors[ImGuiCol_TabActive] );
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, colors[ImGuiCol_TabHovered] );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, colors[ImGuiCol_Tab] );
    }
    bool action = ImGui::Button( label );
    if (tooltip != nullptr && ImGui::IsItemHovered())
        ImGuiToolkit::ToolTip(tooltip);
    if( action ) *toggle = !*toggle;
    if( active ) ImGui::PopStyleColor( 3 );
    return action;
}

void ImGuiToolkit::ButtonDisabled(const char* label, const ImVec2 &size_arg)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return;

    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(label);
    const ImVec2 label_size = ImGui::CalcTextSize(label, NULL, true);

    ImVec2 pos = window->DC.CursorPos;
    ImVec2 size = ImGui::CalcItemSize(size_arg, label_size.x + style.FramePadding.x * 2.0f, label_size.y + style.FramePadding.y * 2.0f);

    const ImRect bb(pos, pos + size);
    ImGui::ItemSize(size, style.FramePadding.y);
    if (!ImGui::ItemAdd(bb, id))
        return;

    // Render
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_FrameBg);
    ImGui::RenderFrame(bb.Min, bb.Max, col, true, style.FrameRounding);

    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetColorU32(ImGuiCol_TextDisabled));
    ImGui::RenderTextClipped(bb.Min + style.FramePadding, bb.Max - style.FramePadding, label, NULL, &label_size, style.ButtonTextAlign, &bb);
    ImGui::PopStyleColor(1);
}

void ImGuiToolkit::PushDisabled(bool on)
{
    if (on) {
        ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.5f);
    }
}

void ImGuiToolkit::PopDisabled(bool on)
{
    if (on) {
        ImGui::PopStyleVar();
        ImGui::PopItemFlag();
    }
}

void ImGuiToolkit::KeepWindowOnTop()
{
    // not when a popup or menu is open, so it never covers them
    if (GImGui->OpenPopupStack.empty())
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
}

int ImGuiToolkit::BeginWindowGroup()
{
    // windows are numbered in order of Begin within the frame
    return GImGui->WindowsActiveCount;
}

void ImGuiToolkit::EndWindowGroup(int group)
{
    ImGuiContext& g = *GImGui;

    // normal windows (not child, popup or tooltip) shown in this or previous frame
    auto is_normal = [&](ImGuiWindow *w) {
        return !(w->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip))
               && (w->Active || w->WasActive);
    };
    // members of the group: normal windows begun this frame since BeginWindowGroup
    auto in_group = [&](ImGuiWindow *w) {
        return is_normal(w) && w->LastFrameActive == g.FrameCount
               && w->BeginOrderWithinContext >= group && w->BeginOrderWithinContext < g.WindowsActiveCount;
    };

    // only if the focused window is in the group
    ImGuiWindow *focus = g.NavWindow ? g.NavWindow->RootWindow : nullptr;
    if (focus == nullptr || !in_group(focus))
        return;

    // is there another window in display order between the lowest window of the group and the focused one?
    bool covered = false;
    bool group_found = false;
    for (int i = 0; i < g.Windows.Size && g.Windows[i] != focus; ++i) {
        if (in_group(g.Windows[i]))
            group_found = true;
        else if (group_found && is_normal(g.Windows[i]))
            covered = true;
    }

    // bring all windows of the group to front, keeping their relative order
    if (covered) {
        ImVector<ImGuiWindow*> members;
        for (int i = 0; i < g.Windows.Size; ++i)
            if (in_group(g.Windows[i]))
                members.push_back(g.Windows[i]);
        for (int i = 0; i < members.Size; ++i)
            ImGui::BringWindowToDisplayFront(members[i]);
    }
}

bool ImGuiToolkit::ButtonSwitch(const char* label, bool* toggle, const char* tooltip, bool enabled)
{
    bool ret = false;

    // utility style
    const ImVec4* colors = ImGui::GetStyle().Colors;
    ImDrawList* draw_list = ImGui::GetWindowDrawList();

    // draw position when entering
    ImVec2 draw_pos = ImGui::GetCursorScreenPos();

    // layout
    float height = ImGui::GetFrameHeight() * 0.75f;
    float width = height * 1.6f;
    float radius = height * 0.50f;
    float alignment = 3.5f * ImGui::GetTextLineHeightWithSpacing();
    float frame_height = ImGui::GetFrameHeight();
    float frame_width = MAX(ImGui::GetContentRegionAvail().x - alignment + width, 20);

    // toggle action : operate on the whole area
    ImGui::InvisibleButton(label, ImVec2(frame_width, frame_height));
    if (ImGui::IsItemClicked() && enabled) {
        *toggle = !*toggle;
        ret = true;
    }
    float t = *toggle ? 1.0f : 0.0f;

    // animation
    ImGuiContext& g = *GImGui;
    const float ANIM_SPEED = 0.1f;
    if (g.LastActiveId == g.CurrentWindow->GetID(label))// && g.LastActiveIdTimer < ANIM_SPEED)
    {
        float t_anim = ImSaturate(g.LastActiveIdTimer / ANIM_SPEED);
        t = *toggle ? (t_anim) : (1.0f - t_anim);
    }

    // hover
    ImU32 col_bg;
    if (!enabled)
        col_bg = ImGui::GetColorU32(colors[ImGuiCol_TextDisabled]);
    else if (ImGui::IsItemHovered())
        col_bg = ImGui::GetColorU32(ImLerp(colors[ImGuiCol_FrameBgHovered], colors[ImGuiCol_TabHovered], t));
    else
        col_bg = ImGui::GetColorU32(ImLerp(colors[ImGuiCol_FrameBg], colors[ImGuiCol_TabActive], t));

    // draw help text if present
    if (tooltip != nullptr && ImGui::IsItemHovered() && enabled)
        ImGuiToolkit::ToolTip(tooltip);


    // draw the label right aligned
    const ImVec2 label_size = ImGui::CalcTextSize(label, NULL, true);
    ImVec2 text_pos = draw_pos + ImVec2(frame_width - width - g.Style.ItemSpacing.x -label_size.x, 0.f);
    if (!enabled) ImGui::PushStyleColor(ImGuiCol_Text, colors[ImGuiCol_TextDisabled]);
    ImGui::RenderText(text_pos, label);
    if (!enabled) ImGui::PopStyleColor(1);

    // draw switch after the text
    ImVec2 p = draw_pos + ImVec2(frame_width - width, 0.f);
    draw_list->AddRectFilled(p, ImVec2(p.x + width, p.y + height), col_bg, height * 0.5f);
    draw_list->AddCircleFilled(ImVec2(p.x + radius + t * (width - radius * 2.0f), p.y + radius), radius - 1.5f, IM_COL32(255, 255, 255, 250));

    return ret;
}

/// used icons
/// 0 2, 1 7, 1 13, 1 16, 2 1, 2 13, 3 1, 3 13, 4 2, 4 12, 4 16, 5 2, 5 8, 5 16,
/// 6 2, 6 4, 6 6, 6 9, 6 13, 6 16, 7 0, 7 9, 7 14, 7 16, 8 1, 8 9, 8 12, 8 13, 8 16,
/// 9 2, 9 3, 9 12, 9 13, 9 16, 10 15, 11 3, 11 5, 11 16, 12 4, 12 5, 12 7, 12 14,
/// 13 4, 13 5, 14 16, 15 1, 15 6, 15 12, 15 16, 16 1, 16 5, 16 7, 16 10, 16 16, 17 6,
/// 18 1, 18 5, 18 12, 18 13, 18 15, 19 6, 19 12,



// draw icon (i, j) of the image of icons in the given screen rectangle, with given color
static void _drawIconRect(const ImRect &bb, int i, int j, const ImVec4 &tint_color, ImGuiWindow* window = nullptr)
{
    // icons.dds is a 20 x 20 grid of icons
    if (textureicons == 0)
        textureicons = Resource::getTextureDDS("images/icons.dds");

    if (window == nullptr)
        window = ImGui::GetCurrentWindow();

    ImVec2 uv0( static_cast<float>(i) * 0.05, static_cast<float>(j) * 0.05 );
    ImVec2 uv1( uv0.x + 0.05, uv0.y + 0.05 );

    window->DrawList->AddImage((void*)(intptr_t)textureicons, bb.Min, bb.Max, uv0, uv1, ImGui::GetColorU32(tint_color) );
}

// draw icon (i, j) of the image of icons at given screen position, with given color
static void _drawIconColor(ImVec2 screenpos, int i, int j, const ImVec4 &tint_color, ImGuiWindow* window = nullptr)
{
    const float size = ImGui::GetTextLineHeightWithSpacing();
    _drawIconRect(ImRect(screenpos, screenpos + ImVec2(size, size)), i, j, tint_color, window);
}

void _drawIcon(ImVec2 screenpos, int i, int j, bool enabled,  ImGuiWindow* window )
{
    _drawIconColor(screenpos, i, j, ImGui::GetStyle().Colors[enabled ? ImGuiCol_Text : ImGuiCol_TextDisabled], window);
}

// Layout of icons, as for text and buttons in ImGui:
// - an icon alone is laid out like text (ImGui::Text): it is drawn at the text baseline
//   offset of the line, e.g. after ImGui::AlignTextToFramePadding() or after a framed
//   widget on the same line (ImGui::SameLine)
// - an icon button is laid out like a framed button (ImGui::Button): the icon is drawn
//   inside a frame (invisible) with padding, and text or icons following on the same
//   line are aligned on that padding
//
// Invisible frame of an icon button at the cursor position: adds the item, and its button
// behavior (pressed on release, hovered). Returns false if the item is clipped.
static bool _iconFrame(const char *str_id, ImRect *bb, bool *hovered, bool *pressed)
{
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImGuiID id = window->GetID(str_id);

    const float h = ImGui::GetFrameHeight();
    *bb = ImRect(window->DC.CursorPos, window->DC.CursorPos + ImVec2(h, h));
    ImGui::ItemSize(bb->GetSize(), g.Style.FramePadding.y);
    if (!ImGui::ItemAdd(*bb, id))
        return false;

    // (as ImGui::InvisibleButton, with ImGuiButtonFlags_Repeat if ImGui::PushButtonRepeat)
    ImGuiButtonFlags flags = 0;
    if (window->DC.ItemFlags & ImGuiItemFlags_ButtonRepeat)
        flags |= ImGuiButtonFlags_Repeat;
    bool held;
    *pressed = ImGui::ButtonBehavior(*bb, id, hovered, &held, flags);
    return true;
}

// vertical offset of an image icon from the top of the text line, to be centered on it
// (the image is larger than the font, see _drawIconColor; whole pixels for a sharp image)
static inline float _iconTextOffset()
{
    return IM_FLOOR( 0.5f * (ImGui::GetFontSize() - ImGui::GetTextLineHeightWithSpacing()) );
}

// position where to draw text in the frame of an icon button (inside the padding)
static inline ImVec2 _iconFrameTextPos(const ImRect &bb)
{
    return bb.Min + ImVec2(0.f, ImGui::GetStyle().FramePadding.y);
}

// position where to draw an image icon in the frame of an icon button (centered on the text)
static inline ImVec2 _iconFramePos(const ImRect &bb)
{
    return _iconFrameTextPos(bb) + ImVec2(0.f, _iconTextOffset());
}

void ImGuiToolkit::Icon(int i, int j, bool enabled)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return;

    // laid out like text (see ImGui::TextEx): at the text baseline offset of the line
    const float s = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 pos(window->DC.CursorPos.x, window->DC.CursorPos.y + window->DC.CurrLineTextBaseOffset);
    const ImRect bb(pos, pos + ImVec2(s, s));
    ImGui::ItemSize(bb.GetSize(), 0.0f);
    if (!ImGui::ItemAdd(bb, 0))
        return;

    // (image centered on the text line)
    _drawIconColor(pos + ImVec2(0.f, _iconTextOffset()), i, j,
                   enabled ? ImGui::GetStyle().Colors[ImGuiCol_Text] : ImVec4(0.6f, 0.6f, 0.6f, 0.8f), window);
}

bool ImGuiToolkit::ButtonIcon(int i, int j, const char *tooltip, bool enabled, bool expanded)
{
    ImGuiContext& g = *GImGui;
    bool ret = false;

    if (expanded) {
        // make some space
        char space_buf[] = "                                                ";
        const ImVec2 space_size = ImGui::CalcTextSize(" ", NULL);
        const int space_num = static_cast<int>( ceil(g.FontSize / space_size.x) );
        space_buf[space_num]='\0';

        char text_buf[512];
        ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s %s", space_buf, tooltip);

        ImVec2 draw_pos = ImGui::GetCursorScreenPos() + g.Style.FramePadding * 0.5;
        ret = ImGui::Button(text_buf);

        // overlay of icon on top of first item
        _drawIcon(draw_pos, i, j);
    }
    else {
        // icons.dds is a 20 x 20 grid of icons
        if (textureicons == 0)
            textureicons = Resource::getTextureDDS("images/icons.dds");

        ImVec2 uv0( static_cast<float>(i) * 0.05, static_cast<float>(j) * 0.05 );
        ImVec2 uv1( uv0.x + 0.05, uv0.y + 0.05 );

        char text_buf[512];
        ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "ButtonIcon %d %d %s", i, j, tooltip);
        ImGui::PushID( text_buf );
        if (enabled)
            ret = ImGui::ImageButton((void*)(intptr_t)textureicons,
                                     ImVec2(g.FontSize, g.FontSize),
                                     uv0, uv1, g.Style.FramePadding.y,
                                    ImVec4(0.f, 0.f, 0.f, 0.f),
                                    g.Style.Colors[ImGuiCol_Text]);
        else
            ImGui::ImageButton((void*)(intptr_t)textureicons,
                               ImVec2(g.FontSize, g.FontSize),
                               uv0, uv1, g.Style.FramePadding.y,
                               ImVec4(0.f, 0.f, 0.f, 0.f),
                               ImVec4(0.6f, 0.6f, 0.6f, 0.8f));
        ImGui::PopID();

        if (tooltip != nullptr && ImGui::IsItemHovered())
            ImGuiToolkit::ToolTip(tooltip);
    }

    return ret;
}

bool ImGuiToolkit::ButtonIconToggle(int i, int j, bool* toggle, const char *tooltip)
{
    bool ret = false;
    ImGui::PushID( i * 20 + j);

    const ImVec4* colors = ImGui::GetStyle().Colors;
    const auto active = *toggle;
    if( active ) {
        ImGui::PushStyleColor( ImGuiCol_Button, colors[ImGuiCol_TabActive] );
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, colors[ImGuiCol_TabHovered] );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, colors[ImGuiCol_Tab] );

        if ( ButtonIcon(i, j)) {
            *toggle = false;
            ret = true;
        }
        ImGui::PopStyleColor( 3 );
    }
    else {
        if ( ButtonIcon(i, j)) {
            *toggle = true;
            ret = true;
        }
    }

    if (tooltip != nullptr && ImGui::IsItemHovered())
        ImGuiToolkit::ToolTip(tooltip);

    ImGui::PopID();
    return ret;
}


bool ImGuiToolkit::IconButton(int i, int j, const char *tooltip, const char* shortcut)
{
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;

    char text_buf[512];
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "IconButton %d %d %s", i, j, tooltip);
    ImGui::PushID( text_buf );

    // invisible frame (pressed on release, repeat if ImGui::PushButtonRepeat)
    ImRect bb;
    bool hovered = false, pressed = false;
    if (!_iconFrame("##iconijbutton", &bb, &hovered, &pressed)) {
        ImGui::PopID();
        return false;
    }

    if (tooltip != nullptr && hovered)
        ImGuiToolkit::ToolTip(tooltip, shortcut);

    // draw icon with hovered color
    const ImVec4* colors = g.Style.Colors;
    _drawIconColor(_iconFramePos(bb), i, j, pressed ? colors[ImGuiCol_TextDisabled]
                                            : hovered ? colors[ImGuiCol_NavHighlight] : colors[ImGuiCol_Text], window);

    ImGui::PopID();
    return pressed;
}


bool ImGuiToolkit::IconButton(const char* icon, const char *tooltip, const char* shortcut)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;

    char text_buf[512];
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "IconButton %s %s", icon, tooltip);
    ImGui::PushID( text_buf );

    // invisible frame (action on click)
    ImRect bb;
    bool hovered = false, pressed = false;
    if (!_iconFrame("##iconcharbutton", &bb, &hovered, &pressed)) {
        ImGui::PopID();
        return false;
    }
    // (acting on click: hovered also on top of another item, as ImGui::IsItemClicked)
    hovered = ImGui::IsItemHovered();
    const bool ret = ImGui::IsItemClicked();
    if (tooltip != nullptr && hovered)
        ImGuiToolkit::ToolTip(tooltip, shortcut);

    // draw with hovered color
    const ImVec4* colors = ImGui::GetStyle().Colors;
    window->DrawList->AddText(_iconFrameTextPos(bb), ImGui::GetColorU32(hovered ? colors[ImGuiCol_NavHighlight] : colors[ImGuiCol_Text]), icon);

    ImGui::PopID();
    return ret;
}

bool ImGuiToolkit::TextButton(const char* text, const char *tooltip, const char* shortcut)
{
    bool ret = false;

    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return ret;

    // identifyer
    ImGui::PushID( text );

    // button size
    ImVec2 button_size = ImGui::CalcTextSize( text );
    button_size.x += g.Style.FramePadding.x;
    button_size.y += g.Style.FramePadding.y * 2.0f;

    // remember position where button starts
    ImVec2 draw_pos = window->DC.CursorPos;

    // invisible button
    ImGui::InvisibleButton("##hiddenTextbutton", button_size);
    // remember position where button ends
    ImVec2 end_pos = window->DC.CursorPos;

    if (ImGui::IsItemClicked())
        ret = true;
    if (tooltip != nullptr && ImGui::IsItemHovered())
        ImGuiToolkit::ToolTip(tooltip, shortcut);

    // draw text at button start (centered verticaly)
    // with highlight color on button hovered
    window->DC.CurrLineTextBaseOffset = g.Style.FramePadding.y;
    window->DC.CursorPos = draw_pos;
    ImGui::PushStyleColor( ImGuiCol_Text, ImGui::IsItemHovered() ? g.Style.Colors[ImGuiCol_NavHighlight] : g.Style.Colors[ImGuiCol_Text] );
    ImGui::Text("%s", text);
    ImGui::PopStyleColor();

    // back position to end of button
    window->DC.CursorPos = end_pos;
    window->DC.CurrLineTextBaseOffset = window->DC.PrevLineTextBaseOffset;

    ImGui::PopID();

    // return if button pressed
    return ret;
}


bool ImGuiToolkit::IconToggle(int i, int j, int i_toggle, int j_toggle, bool* toggle, const char *tooltips[])
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;

    bool ret = false;
    char text_buf[512];
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "IconToggle %d %d %d %d ", i, j, i_toggle, j_toggle);
    ImGui::PushID( text_buf );

    // toggle action : operate on the whole area (on click)
    ImRect bb;
    bool hovered = false, pressed = false;
    if (!_iconFrame("##icontoggle", &bb, &hovered, &pressed)) {
        ImGui::PopID();
        return false;
    }
    // (acting on click: hovered also on top of another item, as ImGui::IsItemClicked)
    hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) {
        *toggle = !*toggle;
        ret = true;
    }

    // draw with hovered color (disabled color when clicked)
    const ImVec4* colors = ImGui::GetStyle().Colors;
    const ImVec4 col = ret ? ImVec4(0.6f, 0.6f, 0.6f, 0.8f) : hovered ? colors[ImGuiCol_NavHighlight] : colors[ImGuiCol_Text];
    if (*toggle)
        _drawIconColor(_iconFramePos(bb), i_toggle, j_toggle, col, window);
    else
        _drawIconColor(_iconFramePos(bb), i, j, col, window);

    int tooltipid = *toggle ? 1 : 0;
    if (tooltips != nullptr && tooltips[tooltipid] != nullptr && hovered)
        ImGuiToolkit::ToolTip(tooltips[tooltipid]);

    ImGui::PopID();
    return ret;
}


bool ImGuiToolkit::IconToggle(int i, int j, bool* toggle, const char *tooltip, const char* shortcut)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;

    ImGui::PushID( i * 20 + j  + ( tooltip ? window->GetID(tooltip) : 0) );

    // toggle action : operate on the whole area (on click)
    bool ret = false;
    ImRect bb;
    bool hovered = false, pressed = false;
    if (!_iconFrame("##iconijtogglebutton", &bb, &hovered, &pressed)) {
        ImGui::PopID();
        return false;
    }
    // (acting on click: hovered also on top of another item, as ImGui::IsItemClicked)
    hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) {
        *toggle = !*toggle;
        ret = true;
    }
    if (tooltip != nullptr && hovered)
        ImGuiToolkit::ToolTip(tooltip, shortcut);

    // draw with toggled or hovered color (disabled color when clicked)
    const ImVec4* colors = ImGui::GetStyle().Colors;
    const ImVec4 col = ret ? ImVec4(0.6f, 0.6f, 0.6f, 0.8f) : hovered ? colors[ImGuiCol_NavHighlight]
                                                       : *toggle ? colors[ImGuiCol_DragDropTarget] : colors[ImGuiCol_Text];
    _drawIconColor(_iconFramePos(bb), i, j, col, window);

    ImGui::PopID();
    return ret;
}

bool ImGuiToolkit::IconToggle(const char* icon, bool* toggle, const char *tooltip, const char* shortcut)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;

    bool ret = false;
    ImGui::PushID( icon );

    // toggle action : operate on the whole area (on click)
    ImRect bb;
    bool hovered = false, pressed = false;
    if (!_iconFrame("##icontogglebutton", &bb, &hovered, &pressed)) {
        ImGui::PopID();
        return false;
    }
    // (acting on click: hovered also on top of another item, as ImGui::IsItemClicked)
    hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) {
        *toggle = !*toggle;
        ret = true;
    }
    if (tooltip != nullptr && hovered)
        ImGuiToolkit::ToolTip(tooltip, shortcut);

    // draw with toggled or hovered color
    const ImVec4* colors = ImGui::GetStyle().Colors;
    const ImVec4 col = hovered ? colors[ImGuiCol_NavHighlight] : *toggle ? colors[ImGuiCol_DragDropTarget] : colors[ImGuiCol_Text];
    window->DrawList->AddText(_iconFrameTextPos(bb), ImGui::GetColorU32(col), icon);

    ImGui::PopID();
    return ret;
}

struct Sum
{
    void operator()(std::pair<int, int> n) { sum += n.first * 20 + n.second; }
    int sum{0};
};


bool ImGuiToolkit::IconMultistate (std::vector<std::pair<int, int> > icons, int* state, std::vector<std::string> tooltips)
{
    bool ret = false;
    Sum id = std::for_each(icons.begin(), icons.end(), Sum());
    ImGui::PushID( id.sum );

    int num_button = static_cast<int>(icons.size()) -1;
    int s = CLAMP(*state, 0, num_button);
    int num_tooltips = static_cast<int>(tooltips.size()) -1;
    int t = CLAMP(*state, 0, num_tooltips);
    if ( IconButton( icons[s].first, icons[s].second, tooltips[t].c_str() ) ){
        ++s;
        if (s > num_button)
            *state = 0;
        else
            *state = s;
        ret = true;
    }

    ImGui::PopID();
    return ret;
}

bool ImGuiToolkit::ButtonIconMultistate(std::vector<std::pair<int, int> > icons, int* state, std::vector<std::string> tooltips)
{
    bool ret = false;
    Sum id = std::for_each(icons.begin(), icons.end(), Sum());
    ImGui::PushID( id.sum );

    int num_button = static_cast<int>(icons.size()) -1;
    int s = CLAMP(*state, 0, num_button);
    int num_tooltips = static_cast<int>(tooltips.size()) -1;
    int t = CLAMP(*state, 0, num_tooltips);
    if ( ButtonIcon( icons[s].first, icons[s].second, tooltips[t].c_str() ) ){
        ++s;
        if (s > num_button)
            *state = 0;
        else
            *state = s;
        ret = true;
    }

    ImGui::PopID();
    return ret;
}

bool ImGuiToolkit::ComboIcon (const char* label, int* current_item,
                              std::vector< std::tuple<int, int, std::string> > items, std::vector<std::string> tooltips)
{
    bool ret = false;
    ImGuiContext& g = *GImGui;
    ImVec2 draw_pos = ImGui::GetCursorScreenPos() + g.Style.FramePadding * 0.5;

    *current_item = CLAMP( *current_item, 0, (int) items.size() - 1);

    char text_buf[256];
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "      %s", std::get<2>( items.at(*current_item) ).c_str());
    if ( ImGui::BeginCombo( label, text_buf, ImGuiComboFlags_None) ) {
        for (auto item = items.cbegin(); item != items.cend(); ++item) {
            int index = item - items.cbegin();
            ImGui::PushID((void*)(intptr_t)index);
            if (ImGuiToolkit::SelectableIcon(std::get<0>(*item),
                                             std::get<1>(*item ),
                                             std::get<2>(*item).c_str(),
                                             index == *current_item) ) {
                *current_item = index;
                ret = true;
            }

            if (ImGui::IsItemHovered() && index < (int) tooltips.size() )
                ImGuiToolkit::ToolTip( tooltips.at(index).c_str() );
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }

    // overlay of icon on top of first item
    _drawIcon(draw_pos, std::get<0>( items.at(*current_item) ), std::get<1>( items.at(*current_item) ));

    return ret;
}

bool ImGuiToolkit::SelectableIcon(int i, int j, const char* label, bool selected, const ImVec2 &size_arg, ImGuiDir dir)
{
    ImGuiContext& g = *GImGui;
    ImVec2 draw_pos = ImGui::GetCursorScreenPos() - g.Style.FramePadding * 0.5;
    const ImVec2 space_size = ImGui::CalcTextSize(" ", NULL);

    char text_buf[256];
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "      %s", label);

    char id_buf[512];
    ImFormatString(id_buf, IM_ARRAYSIZE(id_buf), "SelectableIcon %d %d %s", i, j, label);
    ImGui::PushID( id_buf );

    // draw menu item
    bool ret = ImGui::Selectable(text_buf, selected, ImGuiSelectableFlags_None, size_arg);

    // center icon vertically
    draw_pos.y += size_arg.y > 0 ? (size_arg.y - space_size.y) * 0.5 : 0.0;
    draw_pos.x += size_arg.x > 0 ? (size_arg.x - g.FontSize) * 0.5 : 0.0;

    // overlay of icon on top of first item
    _drawIcon(draw_pos, i, j);

    // draw arrow
    if (dir != ImGuiDir_None) {
        draw_pos += size_arg - ImVec2( g.FontSize - g.Style.ItemInnerSpacing.x, g.FontSize - g.Style.ItemInnerSpacing.y);
        ImGui::RenderArrow(ImGui::GetCurrentWindow()->DrawList, draw_pos,
            ImGui::GetColorU32(ImGuiCol_Text), dir, 0.6f);
    }

    ImGui::PopID();

    return ret;
}

// icon representing the type of a file (from its extension)
static std::pair<int, int> _fileTypeIcon(const std::string &filename)
{
    static const std::vector<std::string> audio_patterns = AUDIO_FILES_PATTERN;
    static const std::vector<std::string> media_patterns = MEDIA_FILES_PATTERN;
    // test extension of filename against patterns of type "*.ext"
    auto match = [&filename](const std::vector<std::string> &patterns) {
        return std::any_of(patterns.begin(), patterns.end(), [&filename](const std::string &p) {
            return SystemToolkit::has_extension(filename, p.substr(2));
        });
    };

    if (SystemToolkit::has_extension(filename, VIMIX_FILE_EXT))
        return { ICON_VI_SOURCE_SESSION };
    if (SystemToolkit::is_image_file(filename))
        return { ICON_VI_SOURCE_IMAGE };
    if (match(audio_patterns))
        return { ICON_VI_SOURCE_AUDIO };
    if (match(media_patterns))
        return { ICON_VI_SOURCE_VIDEO };

    return { ICON_VI_SOURCE };
}

bool ImGuiToolkit::FileSelector(const char *id, const std::list<std::string> &files, std::string *selected,
                                const ImVec2 &size, FileSelectorMode mode, FilePreviewCallback preview,
                                bool *activated)
{
    bool ret = false;
    if (activated)
        *activated = false;

    ImGuiContext& g = *GImGui;
    const ImGuiStyle &style = g.Style;
    const bool list = mode == FILESELECTOR_LIST;

    // random access to the list of files
    std::vector<const std::string *> items;
    items.reserve(files.size());
    for (const std::string &f : files)
        items.push_back(&f);

    // layout in rows of items:
    // - grid modes: 3 or 2 columns of tiles with an image (4:3)
    // - list mode: one column of items with an image (4:3) on the left of the filename
    const float frame_width = size.x > 0.f ? size.x : ImGui::GetContentRegionAvail().x + size.x;
    int columns = 1;
    int rows = 0;
    ImVec2 tile;
    auto layout = [&](float inner_width) {
        if (list) {
            columns = 1;
            tile.x = inner_width;
            tile.y = IM_FLOOR( 1.5f * ImGui::GetTextLineHeightWithSpacing() );
        }
        else {
            columns = mode == FILESELECTOR_GRID_LARGE ? 2 : 3;
            tile.x = IM_FLOOR( (inner_width - (columns - 1) * style.ItemSpacing.x) / columns );
            tile.y = IM_FLOOR( tile.x * 0.75f );
        }
        rows = ((int) items.size() + columns - 1) / columns;
    };
    // (the clipper ends the content after the spacing of the last row)
    auto content_height = [&]() {
        return rows * (tile.y + style.ItemSpacing.y) + 2.f * style.FramePadding.y;
    };
    const float inner_width = frame_width - 2.f * style.FramePadding.x;
    layout(inner_width);
    // leave room for the scrollbar if content is higher than the maximum height
    if (content_height() > size.y)
        layout(inner_width - style.ScrollbarSize);
    const float row_height = tile.y + style.ItemSpacing.y;
    // frame fits its content, between one row and maximum height
    const float min_height = row_height + 2.f * style.FramePadding.y;
    const float frame_height = CLAMP(content_height(), min_height, MAXI(size.y, min_height));

    // (different frame for each mode, each with its scrolling)
    ImGui::PushID(mode);
    ImGui::BeginChildFrame(ImGui::GetID(id), ImVec2(frame_width, frame_height));

    // scroll to the selected file if it was changed from outside
    ImGuiStorage *storage = ImGui::GetStateStorage();
    const ImGuiID selected_key = ImGui::GetID("##FileSelectorSelected");
    const int selected_hash = (int) ImHashStr(selected->c_str());
    if (storage->GetInt(selected_key, 0) != selected_hash) {
        storage->SetInt(selected_key, selected_hash);
        auto it = std::find_if(items.begin(), items.end(), [selected](const std::string *f) { return *f == *selected; });
        if (it != items.end()) {
            const float y = (float) ((it - items.begin()) / columns) * row_height;
            if (y < ImGui::GetScrollY() || y + tile.y > ImGui::GetScrollY() + ImGui::GetWindowHeight() - 2.f * style.FramePadding.y)
                ImGui::SetScrollY(y);
        }
    }

    ImDrawList *draw_list = ImGui::GetWindowDrawList();
    const float pad = IM_FLOOR(style.FramePadding.x * 0.5f);

    // only visible rows
    ImGuiListClipper clipper(rows, row_height);
    while (clipper.Step()) {
        for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
            for (int c = 0; c < columns; ++c) {
                const size_t index = r * columns + c;
                if (index >= items.size())
                    break;
                const std::string &file = *items[index];
                if (c > 0)
                    ImGui::SameLine(0, style.ItemSpacing.x);

                // tile item
                ImGui::PushID(file.c_str());
                const ImVec2 pos = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##FileSelectorTile", selected->compare(file) == 0,
                                      ImGuiSelectableFlags_AllowDoubleClick, tile)) {
                    *selected = file;
                    storage->SetInt(selected_key, (int) ImHashStr(selected->c_str()));
                    ret = true;
                    if (activated && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                        *activated = true;
                }
                // tooltip with full filename after a while
                if (ImGui::IsItemHovered() && g.HoveredIdTimer > 0.5f)
                    ImGuiToolkit::ToolTip(BaseToolkit::transliterate(file).c_str());
                ImGui::PopID();

                // area of preview image (4:3, on the left in list mode)
                const float image_height = tile.y - 2.f * pad;
                const float image_width = list ? IM_FLOOR(image_height * 4.f / 3.f) : tile.x - 2.f * pad;
                const ImRect image(pos + ImVec2(pad, pad), pos + ImVec2(pad + image_width, pad + image_height));
                unsigned int texture = 0;
                ImVec2 uv0, uv1;
                float aspect = 1.f;
                // preview image fitting in area, centered
                if (preview && preview(file, &texture, &uv0, &uv1, &aspect) && aspect > 0.f) {
                    ImVec2 fit(image_width, image_width / aspect);
                    if (fit.y > image_height)
                        fit = ImVec2(image_height * aspect, image_height);
                    const ImVec2 fit_pos = ImFloor(image.GetCenter() - fit * 0.5f);
                    draw_list->AddImage((void*)(intptr_t)texture, fit_pos, fit_pos + ImFloor(fit), uv0, uv1);
                }
                // or icon of the type of file
                else {
                    const float icon_height = IM_FLOOR(image_height * (list ? 1.f : 0.5f));
                    const ImVec2 icon_pos = ImFloor(image.GetCenter() - ImVec2(icon_height, icon_height) * 0.5f);
                    const std::pair<int, int> icon = _fileTypeIcon(file);
                    _drawIconRect(ImRect(icon_pos, icon_pos + ImVec2(icon_height, icon_height)),
                                  icon.first, icon.second, style.Colors[ImGuiCol_TextDisabled]);
                }

                // filename on the right of the image in list mode
                if (list) {
                    const float label_x = image.Max.x + style.ItemInnerSpacing.x;
                    const std::string label = truncatedText(SystemToolkit::filename(BaseToolkit::transliterate(file)),
                                                            pos.x + tile.x - pad - label_x);
                    draw_list->AddText(ImVec2(label_x, IM_FLOOR(pos.y + (tile.y - g.FontSize) * 0.5f)),
                                       ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
                }
            }
        }
    }

    ImGui::EndChildFrame();
    ImGui::PopID();

    return ret;
}

void ImGuiToolkit::OpenHeader(bool* group, int index, int count, bool exclusive)
{
    group[index] = true;
    if (exclusive)
        for (int i = 0; i < count; ++i)
            if (i != index)
                group[i] = false;
}

bool ImGuiToolkit::CollapsingHeader(const char* label, bool* group, int index, int count, bool exclusive, const char* id)
{
    // state of the header is driven by the group (can be changed from elsewhere)
    const bool was_open = group[index];
    ImGui::SetNextItemOpen(was_open, ImGuiCond_Always);
    if (id != nullptr)
        group[index] = ImGui::TreeNodeBehavior(ImGui::GetID(id), ImGuiTreeNodeFlags_CollapsingHeader, label);
    else
        group[index] = ImGui::CollapsingHeader(label);

    // just opened: close all others (those after are closed in this frame, those before in the next)
    if (exclusive && group[index] && !was_open)
        OpenHeader(group, index, count, true);

    return group[index];
}

bool ImGuiToolkit::MenuItemIcon (int i, int j, const char* label, const char* shortcut, bool selected, bool enabled)
{
    ImVec2 draw_pos = ImGui::GetCursorScreenPos();
    ImGuiContext& g = *GImGui;
    draw_pos.y -= g.Style.ItemSpacing.y * 0.5f;

    char text_buf[256];
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "      %s", label);

    // draw menu item
    bool ret = ImGui::MenuItem(text_buf, shortcut, selected, enabled);

    // overlay of icon on top of first item
    _drawIcon(draw_pos, i, j, enabled);

    return ret;
}

bool ImGuiToolkit::BeginMenuIcon(int i, int j, const char *label, bool enabled)
{
    ImGuiWindow *win = ImGui::GetCurrentWindow();
    ImVec2 draw_pos = ImGui::GetCursorScreenPos();

    char text_buf[256];
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "      %s", label);

    // draw menu item
    bool ret = ImGui::BeginMenu(text_buf, enabled);

    if (win->DC.LayoutType == ImGuiLayoutType_Horizontal)
    {
        ImGuiContext& g = *GImGui;
        draw_pos.y += g.Style.ItemInnerSpacing.y;
    }

    // overlay of icon on top of first item
    _drawIcon(draw_pos, i, j, enabled, win);

    return ret;
}

void ImGuiToolkit::ShowIconsWindow(bool* p_open)
{
    if (textureicons == 0)
        textureicons = Resource::getTextureDDS("images/icons.dds");

    const ImGuiIO& io = ImGui::GetIO();

    if ( ImGui::Begin("Icons", p_open) ) {

        ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::Image((void*)(intptr_t)textureicons, ImVec2(640, 640));
        if (ImGui::IsItemHovered())
        {
            float my_tex_w = 640.0;
            float my_tex_h = 640.0;
            float zoom = 4.0f;
            float region_sz = 32.0f; // 64 x 64 icons
            float region_x = io.MousePos.x - pos.x - region_sz * 0.5f;
            if (region_x < 0.0f) region_x = 0.0f; else if (region_x > my_tex_w - region_sz) region_x = my_tex_w - region_sz;
            float region_y = io.MousePos.y - pos.y - region_sz * 0.5f;
            if (region_y < 0.0f) region_y = 0.0f; else if (region_y > my_tex_h - region_sz) region_y = my_tex_h - region_sz;
            ImGui::BeginTooltip();
            int i = (int) ( (region_x + region_sz * 0.5f) / region_sz);
            int j = (int) ( (region_y + region_sz * 0.5f)/ region_sz);
            ImGuiToolkit::Icon(i, j);
            ImGui::SameLine();
            ImGui::Text(" Icon (%d, %d)", i,  j);
            ImVec2 uv0 = ImVec2((region_x) / my_tex_w, (region_y) / my_tex_h);
            ImVec2 uv1 = ImVec2((region_x + region_sz) / my_tex_w, (region_y + region_sz) / my_tex_h);
            ImGui::Image((void*)(intptr_t)textureicons, ImVec2(region_sz * zoom, region_sz * zoom), uv0, uv1, ImVec4(1.0f, 1.0f, 1.0f, 1.0f), ImVec4(1.0f, 1.0f, 1.0f, 0.5f));
            ImGui::EndTooltip();
        }

        ImGui::End();
    }
}


void ImGuiToolkit::setToolTipsEnabled (bool on)
{
    tooltips_enabled = on;
}

bool ImGuiToolkit::toolTipsEnabled ()
{
    return tooltips_enabled;
}

void showToolTip(const char* desc, const char* shortcut)
{
    ImGuiToolkit::PushFont(ImGuiToolkit::FONT_DEFAULT);
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 14.0f);
    ImGui::TextUnformatted(desc);
    ImGui::PopTextWrapPos();

    if (shortcut) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.6, 0.6, 0.6, 0.9f));
        ImGui::Text("%s", shortcut);
        ImGui::PopStyleColor();
    }
    ImGui::EndTooltip();
    ImGui::PopFont();
}

void ImGuiToolkit::ToolTip(const char* desc, const char* shortcut)
{
    if (tooltips_enabled)
        showToolTip(desc, shortcut);
}

// Helper to display a little (?) mark which shows a tooltip when hovered.
void ImGuiToolkit::HelpToolTip(const char* desc, const char* shortcut)
{
    if (tooltips_enabled)
        ImGuiToolkit::Indication( desc, ICON_FA_QUESTION_CIRCLE, shortcut);
    else
        ImGui::Text(" ");
}

// Helper to display a little (?) mark which shows a tooltip when hovered.
void ImGuiToolkit::Indication(const char* desc, const char* icon, const char* shortcut)
{
    ImGui::TextDisabled("%s", icon );
    if (ImGui::IsItemHovered())
        showToolTip(desc, shortcut);
}

void ImGuiToolkit::Indication(const char* desc, int i, int j, const char* shortcut)
{
    ImGuiToolkit::Icon(i, j, false);
    if (ImGui::IsItemHovered())
        showToolTip(desc, shortcut);
}


bool ImGuiToolkit::SliderTiming (const char* label, uint* ms, uint v_min, uint v_max, uint v_step, const char* text_max)
{
    char text_buf[256];
    if ( *ms < v_max || text_max == nullptr)
    {
        int milisec = (*ms)%1000;
        int sec = (*ms)/1000;
        int min = sec/60;

        if (min > 0) {
            if (milisec>0)
                ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%dmin %02ds %03d ms", min, sec%60, milisec);
            else
                ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%dmin %02ds", min, sec%60);
        }
        else if (sec > 0) {
            if (milisec>0)
                ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%ds %03dms", sec, milisec);
            else
                ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%ds", sec);
        }
        else
            ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%03dms", milisec);
    }
    else {
        ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s", text_max);
    }

//    int val = *ms / v_step;
//    bool ret = ImGui::SliderInt(label, &val, v_min / v_step, v_max / v_step, text_buf);
//    *ms = val * v_step;

    // quadratic scale
    float val = (float) (*ms) / (float) v_step;
    bool ret = ImGui::SliderFloat(label, &val, (float) (v_min) / (float) v_step, (float) (v_max) / (float) v_step, text_buf, 2.f);
    *ms = int(floor(val)) * v_step;

    return ret;
}

// Draws a timeline showing
// 1) a cursor at position *time in the range [0 duration]
// 2) a line of tick marks indicating time, every step if possible
// 3) a slider handle below the cursor: user can move the slider
// Behavior
// a) Returns TRUE if the left mouse button LMB is pressed over the timeline
// b) the value of *time is changed to the position of the slider handle from user input (LMB)

#define NUM_MARKS 10
#define LARGE_TICK_INCREMENT 1
#define LABEL_TICK_INCREMENT 3

void ImGuiToolkit::RenderTimeline (ImVec2 min_bbox, ImVec2 max_bbox, guint64 begin, guint64 end, guint64 step, bool verticalflip)
{
    if (begin == GST_CLOCK_TIME_NONE || end == GST_CLOCK_TIME_NONE || step == GST_CLOCK_TIME_NONE)
        return;

    const ImRect timeline_bbox(min_bbox, max_bbox);
    const ImGuiWindow* window = ImGui::GetCurrentWindow();
    static guint64 optimal_tick_marks[NUM_MARKS + LABEL_TICK_INCREMENT] = { 100 * MILISECOND, 500 * MILISECOND, 1 * SECOND, 2 * SECOND, 5 * SECOND, 10 * SECOND, 20 * SECOND, 1 * MINUTE, 2 * MINUTE, 5 * MINUTE, 10 * MINUTE, 60 * MINUTE, 60 * MINUTE };

    const ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const float fontsize = g.FontSize;
    const ImU32 text_color = ImGui::GetColorU32(ImGuiCol_Text);

    // by default, put a tick mark at every frame step and a large mark every second
    guint64 tick_step = step;
    guint64 large_tick_step = optimal_tick_marks[1+LARGE_TICK_INCREMENT];
    guint64 label_tick_step = optimal_tick_marks[1+LABEL_TICK_INCREMENT];
    guint64 tick_delta = 0;

    // keep duration
    const guint64 duration = end - begin;

    // how many pixels to represent one frame step?
    const float step_ = static_cast<float> ( static_cast<double>(tick_step) / static_cast<double>(duration) );
    float tick_step_pixels = timeline_bbox.GetWidth() * step_;

    // large space
    if (tick_step_pixels > 10.f && step > 0)
    {
        // round to nearest
        if (tick_delta > step / 2) {
            label_tick_step += step;
            large_tick_step += step;
            tick_delta = SECOND - label_tick_step;
        }
        else {
            // try to put a label ticks every second
            label_tick_step = (SECOND / step) * step;
            large_tick_step = label_tick_step % 5 ? (label_tick_step % 2 ?  label_tick_step : label_tick_step / 2 ) : label_tick_step / 5;
            tick_delta = SECOND - label_tick_step;
        }
    }
    else {
        // while there is less than 5 pixels between two tick marks (or at last optimal tick mark)
        for ( int i=0; i<10 && tick_step_pixels < 10.f; ++i )
        {
            // try to use the optimal tick marks pre-defined
            tick_step = optimal_tick_marks[i];
            large_tick_step = optimal_tick_marks[i+LARGE_TICK_INCREMENT];
            label_tick_step = optimal_tick_marks[i+LABEL_TICK_INCREMENT];
            tick_step_pixels = timeline_bbox.GetWidth() * static_cast<float> ( static_cast<double>(tick_step) / static_cast<double>(duration) );
        }
    }

    // render tics and text
    char text_buf[24];

    ImGuiToolkit::PushFont(ImGuiToolkit::FONT_BOLD);

    // render tick and text END
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s",
                   GstToolkit::time_to_string(end, GstToolkit::TIME_STRING_MINIMAL).c_str());
    ImVec2 duration_label_size = ImGui::CalcTextSize(text_buf, NULL);
    ImVec2 duration_label_pos = timeline_bbox.GetTR() + ImVec2( -2.f -duration_label_size.x, fontsize);
    if (verticalflip)
        duration_label_pos.y -= fontsize;
    ImGui::RenderTextClipped( duration_label_pos, duration_label_pos + duration_label_size,
                              text_buf, NULL, &duration_label_size);
    window->DrawList->AddLine( timeline_bbox.GetTR(), timeline_bbox.GetBR(), text_color, 1.5f);

    // render tick and text START
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s",
                   GstToolkit::time_to_string(begin, GstToolkit::TIME_STRING_MINIMAL).c_str());
    ImVec2 beginning_label_size = ImGui::CalcTextSize(text_buf, NULL);
    ImVec2 beginning_label_pos = timeline_bbox.GetTL() + ImVec2(3.f, fontsize);
    if (verticalflip)
        beginning_label_pos.y -= fontsize;
    if ( beginning_label_pos.x + beginning_label_size.x < duration_label_pos . x) {
        ImGui::RenderTextClipped( beginning_label_pos, beginning_label_pos + beginning_label_size,
                                  text_buf, NULL, &beginning_label_size);
    }
    window->DrawList->AddLine( timeline_bbox.GetTL(), timeline_bbox.GetBL(), text_color, 1.5f);

    ImGui::PopFont();

    // render the tick marks along TIMELINE
    ImGui::PushStyleColor(ImGuiCol_Text, style.Colors[ImGuiCol_Text] -ImVec4(0.f,0.f,0.f,0.4f));
    ImVec2 pos = verticalflip ? timeline_bbox.GetBL() : timeline_bbox.GetTL();

    // loop ticks from begin to end
    guint64 tick = tick_step > 0 ? (begin / tick_step) * tick_step : 0;
    while ( tick < end )
    {
        // large tick mark ?
        float tick_length = (tick%large_tick_step) ? style.FramePadding.y : fontsize - style.FramePadding.y;

        // label tick mark
        if ( (tick%label_tick_step) < 1 )
        {
            // larger tick mark for label
            tick_length = fontsize;

            // correct tick value for delta for approximation to rounded second marks
            guint64 ticklabel = tick + ( tick_delta * tick / label_tick_step);
            ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s",
                           GstToolkit::time_to_string(ticklabel, GstToolkit::TIME_STRING_MINIMAL).c_str());
            ImVec2 label_size = ImGui::CalcTextSize(text_buf, NULL);
            ImVec2 mini = ImVec2( pos.x - label_size.x / 2.f, pos.y);
            ImVec2 maxi = ImVec2( pos.x + label_size.x / 2.f, pos.y);

            if (verticalflip)   {
                mini.y -= tick_length + label_size.y;
                maxi.y -= tick_length;
            }
            else {
                mini.y += tick_length;
                maxi.y += tick_length + label_size.y;
            }

            // do not overlap with labels for beginning and duration
            if (mini.x - style.ItemSpacing.x > (beginning_label_pos.x + beginning_label_size.x) &&  maxi.x + style.ItemSpacing.x < duration_label_pos.x)
                ImGui::RenderTextClipped(mini, maxi, text_buf, NULL, &label_size);
        }

        // draw the tick mark each step
        window->DrawList->AddLine( pos, pos + ImVec2(0.f, verticalflip ? -tick_length : tick_length), text_color);

        // next tick
        tick += tick_step;
        float tick_percent = static_cast<float> ( static_cast<double>(tick-begin) / static_cast<double>(duration) );
        if (verticalflip)
            pos = ImLerp(timeline_bbox.GetBL(), timeline_bbox.GetBR(), tick_percent);
        else
            pos = ImLerp(timeline_bbox.GetTL(), timeline_bbox.GetTR(), tick_percent);

    }

    ImGui::PopStyleColor(1);
}


void ImGuiToolkit::RenderTimelineBPM (ImVec2 min_bbox, ImVec2 max_bbox, double tempo, double quantum,
                                      guint64 begin, guint64 end, guint64 step, bool verticalflip)
{
    if (tempo<1.)
        return;

    const ImRect timeline_bbox(min_bbox, max_bbox);
    const ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const float fontsize = g.FontSize;
    const ImU32 text_color = ImGui::GetColorU32(ImGuiCol_Text);

    // keep duration
    const guint64 duration = end - begin;

    // by default, put a tick mark at every frame step
    guint64 tick_step = step;

    // how many pixels to represent one frame step?
    const float step_ = static_cast<float> ( static_cast<double>(tick_step) / static_cast<double>(duration) );

    // spacing between small tick marks for frames
    for (float tick_step_pixels = timeline_bbox.GetWidth() * step_; tick_step_pixels < 5.f; tick_step *= 2)
    {
        tick_step_pixels = timeline_bbox.GetWidth() * static_cast<float> ( static_cast<double>(tick_step) / static_cast<double>(duration) );
    }

    // by default, put large mark every beat and label every phase
    guint64 time_beat = GST_SECOND * (60.0 / tempo) ;
    guint64 large_tick_step = time_beat;

    // how many pixels to represent one beat?
    const float beat_ = static_cast<float> ( static_cast<double>(large_tick_step) / static_cast<double>(duration) );

    // spacing between small tick marks for frames
    for (float tick_beat_pixels = timeline_bbox.GetWidth() * beat_; tick_beat_pixels < 10.f; large_tick_step *= 2)
    {
        tick_beat_pixels = timeline_bbox.GetWidth() * static_cast<float> ( static_cast<double>(large_tick_step) / static_cast<double>(duration) );
    }

    guint64 label_tick_step = large_tick_step * (guint64) ceil(quantum);

    // render tics and text
    char text_buf[24];

    ImGuiToolkit::PushFont(ImGuiToolkit::FONT_BOLD);

    // render tick and text END
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s",
                   GstToolkit::time_to_string(end, GstToolkit::TIME_STRING_MINIMAL).c_str());
    ImVec2 duration_label_size = ImGui::CalcTextSize(text_buf, NULL);
    ImVec2 duration_label_pos = timeline_bbox.GetTR() + ImVec2( -2.f -duration_label_size.x, fontsize);
    if (verticalflip)
        duration_label_pos.y -= fontsize;
    ImGui::RenderTextClipped( duration_label_pos, duration_label_pos + duration_label_size,
                              text_buf, NULL, &duration_label_size);
    window->DrawList->AddLine( timeline_bbox.GetTR(), timeline_bbox.GetBR(), text_color, 1.5f);

    // render tick and text START
    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s",
                   GstToolkit::time_to_string(begin, GstToolkit::TIME_STRING_MINIMAL).c_str());
    ImVec2 beginning_label_size = ImGui::CalcTextSize(text_buf, NULL);
    ImVec2 beginning_label_pos = timeline_bbox.GetTL() + ImVec2(3.f, fontsize);
    if (verticalflip)
        beginning_label_pos.y -= fontsize;
    if ( beginning_label_pos.x + beginning_label_size.x < duration_label_pos . x) {
        ImGui::RenderTextClipped( beginning_label_pos, beginning_label_pos + beginning_label_size,
                                  text_buf, NULL, &beginning_label_size);
    }
    window->DrawList->AddLine( timeline_bbox.GetTL(), timeline_bbox.GetBL(), text_color, 1.5f);

    ImGui::PopFont();

    // render the tick marks along TIMELINE
    ImGui::PushStyleColor(ImGuiCol_Text, style.Colors[ImGuiCol_Text] -ImVec4(0.f,0.f,0.f,0.4f));
    ImVec2 pos = verticalflip ? timeline_bbox.GetBL() : timeline_bbox.GetTL();

    // SMALL ticks every step
    float tick_length = style.FramePadding.y;
    guint64 tick = 0;
    while ( tick < end )
    {
        // draw the tick mark each step
        window->DrawList->AddLine( pos, pos + ImVec2(0.f, verticalflip ? -tick_length : tick_length), text_color);

        // next tick
        tick += tick_step;
        float tick_percent = static_cast<float> ( static_cast<double>(tick-begin) / static_cast<double>(duration) );
        if (verticalflip)
            pos = ImLerp(timeline_bbox.GetBL(), timeline_bbox.GetBR(), tick_percent);
        else
            pos = ImLerp(timeline_bbox.GetTL(), timeline_bbox.GetTR(), tick_percent);

    }

    // LARGE tick marks every tempo
    pos = verticalflip ? timeline_bbox.GetBL() : timeline_bbox.GetTL();
    tick_length =  fontsize - style.FramePadding.y;
    tick = 0;
    while ( tick < end )
    {
        // label tick mark
        if ( (tick%label_tick_step) < 1 )
        {
            // beat count label
            guint64 ticklabel = tick / time_beat;
            ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%lu", (unsigned long) ticklabel);
            ImVec2 label_size = ImGui::CalcTextSize(text_buf, NULL);
            ImVec2 mini = ImVec2( pos.x - label_size.x / 2.f, pos.y);
            ImVec2 maxi = ImVec2( pos.x + label_size.x / 2.f, pos.y);

            if (verticalflip)   {
                mini.y -= tick_length + label_size.y;
                maxi.y -= tick_length;
            }
            else {
                mini.y += tick_length;
                maxi.y += tick_length + label_size.y;
            }

            // do not overlap with labels for beginning and duration
            if (mini.x - style.ItemSpacing.x > (beginning_label_pos.x + beginning_label_size.x) &&  maxi.x + style.ItemSpacing.x < duration_label_pos.x)
                ImGui::RenderTextClipped(mini, maxi, text_buf, NULL, &label_size);
        }

        // draw the tick mark each step
        window->DrawList->AddLine( pos, pos + ImVec2(0.f, verticalflip ? -tick_length : tick_length), text_color);

        // next tick
        tick += large_tick_step;
        float tick_percent = static_cast<float> ( static_cast<double>(tick-begin) / static_cast<double>(duration) );
        if (verticalflip)
            pos = ImLerp(timeline_bbox.GetBL(), timeline_bbox.GetBR(), tick_percent);
        else
            pos = ImLerp(timeline_bbox.GetTL(), timeline_bbox.GetTR(), tick_percent);

    }

    ImGui::PopStyleColor(1);
}

bool ImGuiToolkit::InvisibleSliderInt (const char* label, uint *index, uint min, uint max, ImVec2 size)
{
    // get window
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;

    // get id
    const ImGuiID id = window->GetID(label);

    ImVec2 pos = window->DC.CursorPos;
    ImRect bbox(pos, pos + size);
    ImGui::ItemSize(size);
    if (!ImGui::ItemAdd(bbox, id))
        return false;

    // read user input from system
    const bool left_mouse_press = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const bool hovered = ImGui::ItemHoverable(bbox, id);
    bool temp_input_is_active = ImGui::TempInputIsActive(id);
    if (!temp_input_is_active)
    {
        const bool focus_requested = ImGui::FocusableItemRegister(window, id);
        if (focus_requested || (hovered && left_mouse_press) )
        {
            ImGui::SetActiveID(id, window);
            ImGui::SetFocusID(id, window);
            ImGui::FocusWindow(window);
        }
    }
    else
        return false;

    bool value_changed = false;

    if (ImGui::GetActiveID() == id) {
        // Slider behavior
        ImRect grab_slider_bb;
        uint _zero = min;
        uint _end = max;
        value_changed = ImGui::SliderBehavior(bbox, id, ImGuiDataType_U32, index, &_zero,
                                              &_end, "%ld", 1.f, ImGuiSliderFlags_None, &grab_slider_bb);
    }

    return value_changed;
}

bool ImGuiToolkit::InvisibleSliderFloat (const char* label, float *index, float min, float max, ImVec2 size)
{
    // get window
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;

    // get id
    const ImGuiID id = window->GetID(label);

    ImVec2 pos = window->DC.CursorPos;
    ImRect bbox(pos, pos + size);
    ImGui::ItemSize(size);
    if (!ImGui::ItemAdd(bbox, id))
        return false;

    // read user input from system
    const bool left_mouse_press = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const bool hovered = ImGui::ItemHoverable(bbox, id);
    bool temp_input_is_active = ImGui::TempInputIsActive(id);
    if (!temp_input_is_active)
    {
        const bool focus_requested = ImGui::FocusableItemRegister(window, id);
        if (focus_requested || (hovered && left_mouse_press) )
        {
            ImGui::SetActiveID(id, window);
            ImGui::SetFocusID(id, window);
            ImGui::FocusWindow(window);
        }
    }
    else
        return false;

    bool value_changed = false;

    if (ImGui::GetActiveID() == id) {
        // Slider behavior
        ImRect grab_slider_bb;
        float _zero = min;
        float _end = max;
        value_changed = ImGui::SliderBehavior(bbox, id, ImGuiDataType_Float, index, &_zero,
                                              &_end, "%f", 1.f, ImGuiSliderFlags_None, &grab_slider_bb);
    }

    return value_changed;
}

bool HSliderScalar(const char* label, const ImVec2& size, ImGuiDataType data_type, void* p_data, const void* p_min, const void* p_max)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;

    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(label);

    const ImVec2 label_size = ImGui::CalcTextSize(label, NULL, true);
    const ImRect frame_bb(window->DC.CursorPos, window->DC.CursorPos + size);
    const ImRect bb(frame_bb.Min, frame_bb.Max + ImVec2(label_size.x > 0.0f ? style.ItemInnerSpacing.x + label_size.x : 0.0f, 0.0f));

    ImGui::ItemSize(bb, style.FramePadding.y);
    if (!ImGui::ItemAdd(frame_bb, id))
        return false;

    const bool hovered = ImGui::ItemHoverable(frame_bb, id);
    if ((hovered && g.IO.MouseClicked[0]) || g.NavActivateId == id || g.NavInputId == id)
    {
        ImGui::SetActiveID(id, window);
        ImGui::SetFocusID(id, window);
        ImGui::FocusWindow(window);
        g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Up) | (1 << ImGuiDir_Down);
    }

    // Draw frame
    const ImU32 frame_col = ImGui::GetColorU32(g.ActiveId == id ? ImGuiCol_FrameBgActive : g.HoveredId == id ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    ImGui::RenderNavHighlight(frame_bb, id);
    ImGui::RenderFrame(frame_bb.Min, frame_bb.Max, frame_col, true, g.Style.FrameRounding);

    // Slider behavior
    ImRect grab_bb;
    const bool value_changed = ImGui::SliderBehavior(frame_bb, id, data_type, p_data, p_min, p_max, "", 1.f, ImGuiSliderFlags_None, &grab_bb);
    if (value_changed)
        ImGui::MarkItemEdited(id);

    // Render grab
    if (grab_bb.Max.y > grab_bb.Min.y)
        window->DrawList->AddRectFilled(grab_bb.Min, grab_bb.Max, ImGui::GetColorU32(g.ActiveId == id ? ImGuiCol_SliderGrabActive : ImGuiCol_SliderGrab), style.GrabRounding);

    return value_changed;
}

bool ImGuiToolkit::HSliderInt(const char *id, const ImVec2 &size, int *v, int v_min, int v_max)
{
    return HSliderScalar(id, size, ImGuiDataType_S32, v, &v_min, &v_max);
}

bool ImGuiToolkit::HSliderUInt64(const char *id, const ImVec2 &size, guint64 *v, guint64 v_min, guint64 v_max)
{
    return HSliderScalar(id, size, ImGuiDataType_U64, v, &v_min, &v_max);
}


void ImGuiToolkit::ValueBar(float fraction, const ImVec2& size_arg)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return;

    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;

    ImVec2 pos = window->DC.CursorPos;
    ImVec2 size = ImGui::CalcItemSize(size_arg, ImGui::CalcItemWidth(), g.FontSize + style.FramePadding.y*2.0f);
    ImRect bb(pos, pos + size);
    ImGui::ItemSize(size, style.FramePadding.y);
    if (!ImGui::ItemAdd(bb, 0))
        return;

    // Render
    ImGui::RenderFrame(bb.Min, bb.Max, ImGui::GetColorU32(ImGuiCol_FrameBg), true, style.FrameRounding);
    bb.Expand(ImVec2(-style.FrameBorderSize, -style.FrameBorderSize));

    fraction = CLAMP(fraction, -1.f, 1.f);
    if (fraction>0.f) {
        ImGui::RenderRectFilledRangeH(window->DrawList, bb, ImGui::GetColorU32(ImGuiCol_PlotHistogram), 0.5f, 0.5f+(fraction*0.5f), style.FrameRounding);
    }
    else {
        ImGui::RenderRectFilledRangeH(window->DrawList, bb, ImGui::GetColorU32(ImGuiCol_PlotHistogram), 0.5f+(fraction*0.5f), 0.5f, style.FrameRounding);
    }

 }


void ImGuiToolkit::SetFont (ImGuiToolkit::font_style style, const std::string &ttf_font_name, int pointsize, int oversample)
{
    // Font Atlas ImGui Management
    ImGuiIO& io = ImGui::GetIO();
    GLint max = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max);
    io.Fonts->TexDesiredWidth = max / 2;  // optimize use of texture depending on OpenGL drivers

    // Setup font config
    const ImWchar* glyph_ranges = io.Fonts->GetGlyphRangesDefault();
    std::string filename = "fonts/" + ttf_font_name +  ".ttf";
    std::string fontname = ttf_font_name + ", " + std::to_string(pointsize) + "px";
    ImFontConfig font_config;
    fontname.copy(font_config.Name, 40);
    font_config.FontDataOwnedByAtlas = false; // data will be copied in font atlas
    if ( max * max < 16777216 )  // hack: try to avoid font textures too larges by disabling oversamplig
        oversample = 1;
    font_config.OversampleH = CLAMP( oversample, 1, 5 );
    font_config.OversampleV = CLAMP( oversample, 1, 5 );

    // read font in Resource manager
    size_t data_size = 0;
    const char* data_src = Resource::getData(filename, &data_size);

    // temporary copy for instanciation
    void *data = malloc( sizeof (char) * data_size);
    memcpy(data, data_src, data_size);

    // create and add font
    fontmap[style] = io.Fonts->AddFontFromMemoryTTF(data, (int)data_size, static_cast<float>(pointsize), &font_config, glyph_ranges);
    free(data);

    // merge in icons from Font Awesome
    {
        // range for only FontAwesome characters
        static const ImWchar icons_ranges[] = { ICON_MIN_FA, ICON_MAX_FA, 0 };
        font_config.MergeMode = true; // Merging glyphs into current font
        font_config.PixelSnapH = true;
        font_config.GlyphOffset.y = (float) (pointsize) / 20.f;
        fontname = "icons" + fontname;
        fontname.copy(font_config.Name, 40);
        // load FontAwesome only once
        static size_t icons_data_size = 0;
        static const char* icons_data_src = Resource::getData( "fonts/" FONT_ICON_FILE_NAME_FAS, &icons_data_size);
        // temporary copy for instanciation
        void *icons_data = malloc( sizeof (char) * icons_data_size);
        memcpy(icons_data, icons_data_src, icons_data_size);
        // merge font
        io.Fonts->AddFontFromMemoryTTF(icons_data, (int)icons_data_size, static_cast<float>(pointsize-2), &font_config, icons_ranges);
        free(icons_data);
    }

}

void ImGuiToolkit::PushFont (ImGuiToolkit::font_style style)
{
    if (fontmap.count(style) > 0)
        ImGui::PushFont( fontmap[style] );
    else
        ImGui::PushFont( NULL );
}


void ImGuiToolkit::ImageGlyph(font_style type, char c, float h)
{
    ImGuiIO& io = ImGui::GetIO();
    const ImTextureID my_tex_id = io.Fonts->TexID;
    const ImFontGlyph* glyph =  fontmap[type]->FindGlyph(c);
    const ImVec2 size( h * (glyph->X1 - glyph->X0) /  (glyph->Y1 - glyph->Y0)  , h);
    const ImVec2 uv0( glyph->U0, glyph->V0);
    const ImVec2 uv1( glyph->U1, glyph->V1);
    ImGui::Image((void*)(intptr_t)my_tex_id, size, uv0, uv1);
}


void ImGuiToolkit::Spacing()
{
    ImGui::Dummy(ImVec2(0, 0.5 * ImGui::GetTextLineHeight()));
}

void ImGuiToolkit::WindowText(const char* window_name, ImVec2 window_pos, const char* text)
{
    ImGui::SetNextWindowPos(window_pos, ImGuiCond_Always);

    if (ImGui::Begin(window_name, NULL, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground
                     | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings
                     | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav))
    {
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);
        ImGui::Text("%s", text);
        ImGui::PopFont();

        ImGui::End();
    }
}

bool ImGuiToolkit::WindowButton(const char* window_name, ImVec2 window_pos, const char* button_text)
{
    bool ret = false;
    ImGui::SetNextWindowPos(window_pos, ImGuiCond_Always);

    if (ImGui::Begin(window_name, NULL, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground
                     | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings
                     | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav))
    {
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);
        ret = ImGui::Button(button_text);
        ImGui::PopFont();

        ImGui::End();
    }
    return ret;
}

void ImGuiToolkit::WindowDragFloat(const char* window_name, ImVec2 window_pos, float* v, float v_speed, float v_min, float v_max, const char* format)
{
    ImGui::SetNextWindowPos(window_pos, ImGuiCond_Always);

    if (ImGui::Begin(window_name, NULL, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground
                     | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings
                     | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav))
    {
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);
        ImGui::SetNextItemWidth(100.f);
        ImGui::DragFloat("##nolabel", v, v_speed, v_min, v_max, format);
        ImGui::PopFont();

        ImGui::End();
    }
}

ImVec4 __colorHighlight;
ImVec4 __colorHighlightActive;

ImVec4 ImGuiToolkit::HighlightColor(bool active)
{
    if (active)
        return __colorHighlightActive;
    else
        return __colorHighlight;
}

void ImGuiToolkit::SetAccentColor(accent_color color)
{
    // hack : preload texture icon to prevent slow-down of rendering when creating a new icon for the first time
    if (textureicons == 0)
        textureicons = Resource::getTextureDDS("images/icons.dds");


    ImVec4* colors = ImGui::GetStyle().Colors;

    colors[ImGuiCol_Text]                   = ImVec4(1.00f, 1.00f, 1.00f, 1.00f);
    colors[ImGuiCol_TextDisabled]           = ImVec4(0.55f, 0.55f, 0.55f, 1.00f);
    colors[ImGuiCol_WindowBg]               = ImVec4(0.13f, 0.13f, 0.13f, 0.94f);
    colors[ImGuiCol_ChildBg]                = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    colors[ImGuiCol_PopupBg]                = ImVec4(0.16f, 0.16f, 0.16f, 1.00f);
    colors[ImGuiCol_Border]                 = ImVec4(0.69f, 0.69f, 0.69f, 0.25f);
    colors[ImGuiCol_BorderShadow]           = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    colors[ImGuiCol_FrameBg]                = ImVec4(0.39f, 0.39f, 0.39f, 0.55f);
    colors[ImGuiCol_FrameBgHovered]         = ImVec4(0.29f, 0.29f, 0.29f, 0.60f);
    colors[ImGuiCol_FrameBgActive]          = ImVec4(0.22f, 0.22f, 0.22f, 0.80f);
    colors[ImGuiCol_TitleBg]                = ImVec4(0.26f, 0.26f, 0.26f, 0.94f);
    colors[ImGuiCol_TitleBgActive]          = ImVec4(0.27f, 0.27f, 0.27f, 1.00f);
    colors[ImGuiCol_TitleBgCollapsed]       = ImVec4(0.00f, 0.00f, 0.00f, 0.51f);
    colors[ImGuiCol_MenuBarBg]              = ImVec4(0.30f, 0.30f, 0.30f, 0.64f);
    colors[ImGuiCol_ScrollbarBg]            = ImVec4(0.02f, 0.02f, 0.02f, 0.53f);
    colors[ImGuiCol_ScrollbarGrab]          = ImVec4(0.31f, 0.31f, 0.31f, 1.00f);
    colors[ImGuiCol_ScrollbarGrabHovered]   = ImVec4(0.41f, 0.41f, 0.41f, 1.00f);
    colors[ImGuiCol_ScrollbarGrabActive]    = ImVec4(0.51f, 0.51f, 0.51f, 1.00f);
    colors[ImGuiCol_Button]                 = ImVec4(0.47f, 0.47f, 0.47f, 0.72f);
    colors[ImGuiCol_ButtonHovered]          = ImVec4(0.29f, 0.29f, 0.29f, 0.72f);
    colors[ImGuiCol_ButtonActive]           = ImVec4(0.24f, 0.24f, 0.24f, 0.78f);
    colors[ImGuiCol_NavWindowingHighlight]  = ImVec4(1.00f, 1.00f, 1.00f, 0.60f);
    colors[ImGuiCol_NavWindowingDimBg]      = ImVec4(0.80f, 0.80f, 0.80f, 0.13f);
    colors[ImGuiCol_ModalWindowDimBg]       = ImVec4(0.10f, 0.10f, 0.10f, 0.60f);

    if (color == ImGuiToolkit::ACCENT_ORANGE) {

        colors[ImGuiCol_CheckMark]              = ImVec4(1.00f, 0.63f, 0.31f, 1.00f);
        colors[ImGuiCol_SliderGrab]             = ImVec4(0.88f, 0.52f, 0.24f, 1.00f);
        colors[ImGuiCol_SliderGrabActive]       = ImVec4(0.98f, 0.59f, 0.26f, 1.00f);
        colors[ImGuiCol_Header]                 = ImVec4(0.98f, 0.59f, 0.26f, 0.31f);
        colors[ImGuiCol_HeaderHovered]          = ImVec4(0.98f, 0.59f, 0.26f, 0.51f);
        colors[ImGuiCol_HeaderActive]           = ImVec4(0.98f, 0.59f, 0.26f, 1.00f);
        colors[ImGuiCol_Separator]              = ImVec4(0.50f, 0.43f, 0.43f, 0.50f);
        colors[ImGuiCol_SeparatorHovered]       = ImVec4(0.75f, 0.40f, 0.10f, 0.67f);
        colors[ImGuiCol_SeparatorActive]        = ImVec4(0.90f, 0.73f, 0.59f, 0.95f);
        colors[ImGuiCol_ResizeGrip]             = ImVec4(0.52f, 0.49f, 0.49f, 0.50f);
        colors[ImGuiCol_ResizeGripHovered]      = ImVec4(0.90f, 0.73f, 0.59f, 0.77f);
        colors[ImGuiCol_ResizeGripActive]       = ImVec4(0.90f, 0.73f, 0.59f, 0.95f);
        colors[ImGuiCol_Tab]                    = ImVec4(0.58f, 0.35f, 0.18f, 0.82f);
        colors[ImGuiCol_TabHovered]             = ImVec4(0.80f, 0.49f, 0.25f, 0.82f);
        colors[ImGuiCol_TabActive]              = ImVec4(0.80f, 0.49f, 0.25f, 1.00f);
        colors[ImGuiCol_TabUnfocused]           = ImVec4(0.15f, 0.10f, 0.07f, 0.97f);
        colors[ImGuiCol_TabUnfocusedActive]     = ImVec4(0.42f, 0.26f, 0.14f, 1.00f);
        colors[ImGuiCol_PlotLines]              = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
        colors[ImGuiCol_PlotLinesHovered]       = ImVec4(0.59f, 0.73f, 0.90f, 1.00f);
        colors[ImGuiCol_PlotHistogram]          = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
        colors[ImGuiCol_PlotHistogramHovered]   = ImVec4(0.59f, 0.73f, 0.90f, 1.00f);
        colors[ImGuiCol_TextSelectedBg]         = ImVec4(0.98f, 0.59f, 0.26f, 0.64f);
        colors[ImGuiCol_NavHighlight]           = ImVec4(0.98f, 0.59f, 0.26f, 1.00f);
        colors[ImGuiCol_DragDropTarget]         = ImVec4(1.00f, 0.69f, 0.39f, 1.00f);
    }
    else if (color == ImGuiToolkit::ACCENT_GREEN) {

        colors[ImGuiCol_CheckMark]              = ImVec4(0.52f, 0.73f, 0.59f, 1.00f);
        colors[ImGuiCol_SliderGrab]             = ImVec4(0.42f, 0.51f, 0.43f, 1.00f);
        colors[ImGuiCol_SliderGrabActive]       = ImVec4(0.44f, 0.54f, 0.45f, 1.00f);
        colors[ImGuiCol_Header]                 = ImVec4(0.58f, 0.84f, 0.67f, 0.31f);
        colors[ImGuiCol_HeaderHovered]          = ImVec4(0.58f, 0.84f, 0.67f, 0.51f);
        colors[ImGuiCol_HeaderActive]           = ImVec4(0.58f, 0.84f, 0.67f, 0.76f);
        colors[ImGuiCol_Separator]              = ImVec4(0.47f, 0.47f, 0.43f, 0.50f);
        colors[ImGuiCol_SeparatorHovered]       = ImVec4(0.65f, 0.65f, 0.59f, 0.50f);
        colors[ImGuiCol_SeparatorActive]        = ImVec4(0.53f, 0.53f, 0.47f, 0.50f);
        colors[ImGuiCol_ResizeGrip]             = ImVec4(0.50f, 0.58f, 0.52f, 0.50f);
        colors[ImGuiCol_ResizeGripHovered]      = ImVec4(0.50f, 0.65f, 0.52f, 0.77f);
        colors[ImGuiCol_ResizeGripActive]       = ImVec4(0.50f, 0.65f, 0.52f, 0.95f);
        colors[ImGuiCol_Tab]                    = ImVec4(0.48f, 0.58f, 0.52f, 0.82f);
        colors[ImGuiCol_TabHovered]             = ImVec4(0.58f, 0.69f, 0.62f, 0.82f);
        colors[ImGuiCol_TabActive]              = ImVec4(0.58f, 0.70f, 0.62f, 1.00f);
        colors[ImGuiCol_TabUnfocused]           = ImVec4(0.27f, 0.32f, 0.28f, 0.97f);
        colors[ImGuiCol_TabUnfocusedActive]     = ImVec4(0.27f, 0.32f, 0.27f, 1.00f);
        colors[ImGuiCol_PlotLines]              = ImVec4(0.66f, 0.39f, 0.83f, 1.00f);
        colors[ImGuiCol_PlotLinesHovered]       = ImVec4(0.75f, 0.60f, 0.84f, 1.00f);
        colors[ImGuiCol_PlotHistogram]          = ImVec4(0.66f, 0.40f, 0.83f, 1.00f);
        colors[ImGuiCol_PlotHistogramHovered]   = ImVec4(0.75f, 0.60f, 0.84f, 1.00f);
        colors[ImGuiCol_TextSelectedBg]         = ImVec4(0.47f, 0.62f, 0.49f, 0.71f);
        colors[ImGuiCol_NavHighlight]           = ImVec4(0.58f, 0.84f, 0.67f, 1.00f);
        colors[ImGuiCol_DragDropTarget]         = ImVec4(0.68f, 0.94f, 0.77f, 1.00f);
    }
    else {
        // default BLUE
        colors[ImGuiCol_CheckMark]              = ImVec4(0.31f, 0.63f, 1.00f, 1.00f);
        colors[ImGuiCol_SliderGrab]             = ImVec4(0.24f, 0.52f, 0.88f, 1.00f);
        colors[ImGuiCol_SliderGrabActive]       = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
        colors[ImGuiCol_Header]                 = ImVec4(0.26f, 0.59f, 0.98f, 0.31f);
        colors[ImGuiCol_HeaderHovered]          = ImVec4(0.26f, 0.59f, 0.98f, 0.51f);
        colors[ImGuiCol_HeaderActive]           = ImVec4(0.26f, 0.59f, 0.98f, 0.71f);
        colors[ImGuiCol_Separator]              = ImVec4(0.43f, 0.43f, 0.50f, 0.50f);
        colors[ImGuiCol_SeparatorHovered]       = ImVec4(0.10f, 0.40f, 0.75f, 0.67f);
        colors[ImGuiCol_SeparatorActive]        = ImVec4(0.59f, 0.73f, 0.90f, 0.95f);
        colors[ImGuiCol_ResizeGrip]             = ImVec4(0.49f, 0.49f, 0.52f, 0.50f);
        colors[ImGuiCol_ResizeGripHovered]      = ImVec4(0.59f, 0.73f, 0.90f, 0.77f);
        colors[ImGuiCol_ResizeGripActive]       = ImVec4(0.59f, 0.73f, 0.90f, 0.95f);
        colors[ImGuiCol_Tab]                    = ImVec4(0.18f, 0.35f, 0.58f, 0.82f);
        colors[ImGuiCol_TabHovered]             = ImVec4(0.25f, 0.49f, 0.80f, 0.82f);
        colors[ImGuiCol_TabActive]              = ImVec4(0.25f, 0.49f, 0.80f, 1.00f);
        colors[ImGuiCol_TabUnfocused]           = ImVec4(0.07f, 0.10f, 0.15f, 0.97f);
        colors[ImGuiCol_TabUnfocusedActive]     = ImVec4(0.14f, 0.26f, 0.42f, 1.00f);
        colors[ImGuiCol_PlotLines]              = ImVec4(0.94f, 0.57f, 0.01f, 1.00f);
        colors[ImGuiCol_PlotLinesHovered]       = ImVec4(1.00f, 0.82f, 0.00f, 1.00f);
        colors[ImGuiCol_PlotHistogram]          = ImVec4(0.94f, 0.57f, 0.01f, 1.00f);
        colors[ImGuiCol_PlotHistogramHovered]   = ImVec4(1.00f, 0.82f, 0.00f, 1.00f);
        colors[ImGuiCol_TextSelectedBg]         = ImVec4(0.26f, 0.59f, 0.98f, 0.64f);
        colors[ImGuiCol_NavHighlight]           = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
        colors[ImGuiCol_DragDropTarget]         = ImVec4(0.46f, 0.69f, 1.00f, 1.00f);
    }

    __colorHighlight = colors[ImGuiCol_TabUnfocusedActive];
    __colorHighlightActive = colors[ImGuiCol_CheckMark];

}

void word_wrap(std::string *str, unsigned per_line)
{
    unsigned line_begin = 0;
    while (line_begin < str->size())
    {
        const unsigned ideal_end = line_begin + per_line ;
        unsigned line_end = ideal_end < str->size() ? ideal_end : str->size()-1;

        if (line_end == str->size() - 1)
            ++line_end;
        else if (std::isspace(str->at(line_end)))
        {
            str->replace(line_end, 1, 1, '\n' );
            ++line_end;
        }
        else    // backtrack
        {
            unsigned end = line_end;
            while ( end > line_begin && !std::isspace(str->at(end)))
                --end;

            if (end != line_begin)
            {
                line_end = end;
                str->replace(line_end++, 1,  1, '\n' );
            }
            else {
                str->insert(line_end++, 1, '\n' );
            }
        }

        line_begin = line_end;
    }
}



bool ImGuiToolkit::InputTime(const char *label, guint64 *time, guint64 max_time, bool *valid, ImGuiInputTextFlags flag)
{
    bool changed = false;

    // filtering for reading MM:SS.MS text entry
    static std::regex RegExTime("([0-9]+\\:)?([0-9]+\\:)?([0-5][0-9]|[0-9])((\\.|\\,)[0-9]+)?");
    struct TextFilters
    {
        static int FilterTime(ImGuiInputTextCallbackData *data)
        {
            if (data->EventChar < 256 && strchr("0123456789.,:", (char) data->EventChar))
                return 0;
            return 1;
        }
    };

    // convert gst time to hh mm s.ms
    guint64 tmp_time = *time;
    guint64 ms = GST_TIME_AS_MSECONDS(tmp_time);
    guint64 hh = ms / 3600000;
    guint64 mm = (ms % 3600000) / 60000;
    ms -= (hh * 3600000 + mm * 60000);
    float sec = (float) (ms) / 1000.f;

    // write time into string
    char buf_time_input[64] = "";
    snprintf(buf_time_input, 64, "%02lu:%02lu:%04.1f", (unsigned long) hh, (unsigned long) mm, sec);

    // draw input text field
    const ImGuiContext &g = *GImGui;
    ImGui::PushStyleColor(ImGuiCol_Text,
                          flag & ImGuiInputTextFlags_ReadOnly
                              ? g.Style.Colors[ImGuiCol_TextDisabled]
                              : *valid ? ImVec4(1.f, 1.f, 1.f, 1.f) : ImVec4(IMGUI_COLOR_RED, 1.f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg,
                          flag & ImGuiInputTextFlags_ReadOnly ? g.Style.Colors[ImGuiCol_WindowBg]
                                                              : g.Style.Colors[ImGuiCol_FrameBg]);
    ImGuiToolkit::PushFont(FONT_MONO);
    ImGui::InputText(label,
                     buf_time_input,
                     64,
                     ImGuiInputTextFlags_CallbackCharFilter | flag,
                     TextFilters::FilterTime);
    ImGui::PopFont();
    ImGui::PopStyleColor(2);

    // test string format with regular expression
    *valid = std::regex_match(buf_time_input, RegExTime);

    if (valid) {
        ms = 0;
        sec = 0.f;
        // split the "HH:MM:SS.ms" string in HH MM SS.ms
        std::string timing(buf_time_input);
        std::size_t found = timing.find_last_of(':');
        // read the right part SS.ms as a value
        if (std::string::npos != found
            && BaseToolkit::is_a_value(timing.substr(found + 1), &sec)) {
            ms = (guint64) (sec * 1000.f);
            // read right part MM as a number
            timing = timing.substr(0, found);
            found = timing.find_last_of(':');
            int min = 0;
            if (std::string::npos != found
                && BaseToolkit::is_a_number(timing.substr(found + 1), &min)) {
                ms += 60000 * (guint64) min;
                // read right part HH as a number
                timing = timing.substr(0, found);
                int hour = 0;
                if (std::string::npos != found && BaseToolkit::is_a_number(timing, &hour)) {
                    ms += 3600000 * (guint64) hour;
                }
            }
        }
        // set time
        tmp_time = GST_MSECOND * ms;
        *valid &= tmp_time < max_time;
    }

    if (valid && ImGui::IsItemDeactivatedAfterEdit()) {
        *time = tmp_time;
        changed = true;
    }

    return changed;
}

static int InputTextCallback(ImGuiInputTextCallbackData* data)
{
    std::string* str = static_cast<std::string*>(data->UserData);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize)
    {
        IM_ASSERT(data->Buf == str->c_str());
        str->resize(data->BufTextLen);
        data->Buf = (char*)str->c_str();
    }

    return 0;
}

bool ImGuiToolkit::InputText(const char* label, std::string* str, ImGuiInputTextFlags flag)
{
    ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackResize | flag;

    return ImGui::InputText(label, (char*)str->c_str(), str->capacity() + 1, flags, InputTextCallback, str);
}

bool ImGuiToolkit::InputTextMultiline(const char* label, std::string* str, const ImVec2& size, int *numline)
{
    ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackResize;

    ImGui::InputTextMultiline(label, (char*)str->c_str(), str->capacity() + 1, size, flags, InputTextCallback, str);

    // number of lines
    if (numline)
        *numline = std::count(str->begin(), str->end(), '\n') + 1;

    return ImGui::IsItemDeactivatedAfterEdit();
}

void ImGuiToolkit::TextMultiline(const char* label, const std::string &str, float width)
{
    size_t numlines = std::count(str.begin(), str.end(), '\n') + 1;

    const ImGuiContext& g = *GImGui;
    ImVec2 size(width, numlines * g.FontSize + 2 * (g.Style.ItemSpacing.y + g.Style.FramePadding.y) );

    ImGui::PushStyleColor(ImGuiCol_FrameBg, g.Style.Colors[ImGuiCol_FrameBgHovered]);
    ImGui::InputTextMultiline(label, (char*)str.c_str(), str.capacity() + 1, size, ImGuiInputTextFlags_ReadOnly);
    ImGui::PopStyleColor();
}


std::string unwrapp(const std::string &input)
{
    std::string output = input;
    output.erase( std::remove( output.begin(), output.end(), '\n'), output.end());
    return output;
}

std::string wrapp(const std::string &input, size_t per_line)
{
    std::string text(input);
    size_t line_begin = 0;

    while (line_begin < text.size())
    {
        const size_t ideal_end = line_begin + per_line ;
        size_t line_end = ideal_end <= text.size() ? ideal_end : text.size()-1;

        if (line_end == text.size() - 1)
            ++line_end;
        else if (std::isspace(text[line_end]))
            text.insert(++line_end, 1, '\n');
        else    // backtrack
        {
            size_t end = line_end;
            while ( end > line_begin && !std::isspace(text[end]))
                --end;

            if (end != line_begin)
            {
                line_end = end;
                text.insert(++line_end, 1, '\n');
            }
            else
                text.insert(line_end++, 1, '\n');
        }
        line_begin = line_end;
    }

    return text;
}

std::string ImGuiToolkit::truncatedText(const std::string &text, float width)
{
    const char *begin = text.c_str();
    const char *end   = begin + text.size();
    float text_width  = ImGui::CalcTextSize(begin, end).x;

    if (text_width <= width)
        return text;

    static const char ellipsis[] = " \uF141 "; // HORIZONTAL ELLIPSIS
    float ellipsis_width = ImGui::CalcTextSize(ellipsis).x;
    float available = width - ellipsis_width;

    if (available <= 0.f)
        return ellipsis;

    // Measure each half independently and use proportional scaling
    const char *mid = begin + 2 * text.size() / 3;
    float first_w   = ImGui::CalcTextSize(begin, mid).x;
    float second_w  = ImGui::CalcTextSize(mid,   end).x;

    size_t prefix_len = (first_w  > 0.f) ? (size_t)(available * 0.66f / first_w  * (mid - begin)) : 0;
    size_t suffix_len = (second_w > 0.f) ? (size_t)(available * 0.34f / second_w * (end - mid))   : 0;

    prefix_len = std::min(prefix_len, (size_t)(mid - begin));
    suffix_len = std::min(suffix_len, (size_t)(end - mid));

    if (ImGui::CalcTextSize(begin, begin + prefix_len).x < available * 0.66f)
        prefix_len++;

    return std::string(begin, begin + prefix_len) + ellipsis + std::string(end - suffix_len, end);
}

bool ImGuiToolkit::InputCodeMultiline(const char* label, std::string *str, const ImVec2& size, int *numline)
{
    bool ret = false;
    char hiddenlabel[256];
    snprintf(hiddenlabel, 256, "##%s", label);

    // Draw the label with default font
    ImVec2 pos_top = ImGui::GetCursorPos();
    ImGui::SetCursorPosX(pos_top.x + size.x + 8);
    ImGui::Text("%s", label);

    // Draw code with mono font
    ImGuiToolkit::PushFont(FONT_MONO);
    static ImVec2 onechar = ImGui::CalcTextSize("C");

    // prepare input multiline
    ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_CtrlEnterForNewLine;

    // work on a string wrapped to the number of chars in a line
    std::string edited = wrapp( *str, (size_t) floor(size.x / onechar.x) - 1);

    ImGui::SetCursorPos(pos_top);

    // Input text into std::string with callback
    if (ImGui::InputTextMultiline(hiddenlabel, (char*)edited.c_str(), edited.capacity() + 1, size, flags, InputTextCallback, &edited)
        && ImGui::IsItemDeactivated() ){
        // unwrap after edit
        *str = unwrapp(edited);
        // return number of lines
        ret = true;
    }

    // number of lines
    if (numline)
        *numline = std::count(edited.begin(), edited.end(), '\n') + 1;

    ImGui::PopFont();

    return ret;
}

void ImGuiToolkit::CodeMultiline(const char* label, const std::string &str, float width)
{
    char hiddenlabel[256];
    snprintf(hiddenlabel, 256, "##%s", label);

    ImGuiToolkit::PushFont(FONT_MONO);
    static ImVec2 onechar = ImGui::CalcTextSize("C");

    std::string displayed_text = wrapp( str, (size_t) floor(width / onechar.x) - 1);

    ImGuiToolkit::TextMultiline(hiddenlabel, displayed_text, width);
    ImGui::PopFont();

    ImGui::SameLine();
    ImGui::Text("%s", label);
}

ImVec4 ImGuiToolkit::ColorConvertARGBToFloat4(ImU32 in)
{
    const float s = 1.0f/255.0f;
    return ImVec4(
        ((in >> IM_COL32_B_SHIFT) & 0xFF) * s,
        ((in >> IM_COL32_G_SHIFT) & 0xFF) * s,
        ((in >> IM_COL32_R_SHIFT) & 0xFF) * s,
        ((in >> IM_COL32_A_SHIFT) & 0xFF) * s);
}

ImU32 ImGuiToolkit::ColorConvertFloat4ToARGB(const ImVec4& in)
{
    ImU32 out;
    out  = ((ImU32)IM_F32_TO_INT8_SAT(in.x)) << IM_COL32_B_SHIFT;
    out |= ((ImU32)IM_F32_TO_INT8_SAT(in.y)) << IM_COL32_G_SHIFT;
    out |= ((ImU32)IM_F32_TO_INT8_SAT(in.z)) << IM_COL32_R_SHIFT;
    out |= ((ImU32)IM_F32_TO_INT8_SAT(in.w)) << IM_COL32_A_SHIFT;
    return out;
}
