/*
 * This file is part of vimix - video live mixer
 *
 * **Copyright** (C) 2019-2026 Bruno Herbelin <bruno.herbelin@gmail.com>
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
#ifndef __IMGUI_TOOLKIT_H_
#define __IMGUI_TOOLKIT_H_

#include <glib.h>
#include <string>
#include <vector>
#include <list>
#include <functional>

#include "imgui.h"
#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif

#include "IconsFontAwesome5.h" // IWYU pragma: export

void _drawIcon(ImVec2 screenpos, int i, int j, bool enabled = true, struct ImGuiWindow* window = nullptr );
    
namespace ImGuiToolkit
{
    // Icons from resource icon.dds
    void Icon (int i, int j, bool enabled = true);
    bool IconButton (int i, int j, const char *tooltips = nullptr, const char *shortcut = nullptr);
    bool IconButton (const char* icon, const char *tooltips = nullptr, const char *shortcut = nullptr);
    bool IconMultistate (std::vector<std::pair<int, int> > icons, int* state, std::vector<std::string> tooltips);
    bool IconToggle (int i, int j, int i_toggle, int j_toggle, bool* toggle, const char *tooltips[] = nullptr);
    bool IconToggle (int i, int j, bool* toggle, const char *tooltip = nullptr, const char *shortcut = nullptr);
    bool IconToggle (const char* icon, bool* toggle, const char *tooltip = nullptr, const char *shortcut = nullptr);
    void ShowIconsWindow(bool* p_open);

    // buttons and gui items with icon
    bool ButtonIcon (int i, int j, const char* tooltip = nullptr, bool enabled = true, bool expanded = false);
    bool ButtonIconToggle (int i, int j, bool* toggle, const char *tooltip = nullptr);
    bool ButtonIconMultistate (std::vector<std::pair<int, int> > icons, int* state, std::vector<std::string> tooltips);
    bool BeginMenuIcon(int i, int j, const char *label, bool enabled = true);
    bool MenuItemIcon (int i, int j, const char* label, const char* shortcut = nullptr, bool selected = false, bool enabled = true);
    bool SelectableIcon(int i, int j, const char* label, bool selected, const ImVec2& size_arg = ImVec2(0,0), ImGuiDir dir = ImGuiDir_None);
    bool ComboIcon (const char* label, int* current_item, std::vector<std::tuple<int, int, std::string> > items, std::vector<std::string> tooltips = {});

    // collapsing header with open state stored in group[index] (of count headers);
    // if exclusive, opening it closes the other headers of the group
    // (an id can be given if the label is not constant)
    bool CollapsingHeader (const char* label, bool* group, int index, int count, bool exclusive, const char* id = nullptr);
    // open a header of the group from outside (also closes the others if exclusive)
    void OpenHeader (bool* group, int index, int count, bool exclusive);

    // buttons
    bool ButtonToggle  (const char* label, bool* toggle, const char *tooltip = nullptr);
    bool ButtonSwitch  (const char* label, bool* toggle, const char *tooltip = nullptr, bool enabled = true);
    void ButtonOpenUrl (const char* label, const char* url, const ImVec2& size_arg = ImVec2(0,0));
    void ButtonDisabled(const char* label, const ImVec2& size_arg = ImVec2(0,0));
    // disable following items if on (to be matched with PopDisabled with same argument)
    void PushDisabled(bool on);
    void PopDisabled(bool on);
    // keep the current window on top of other windows (to call between Begin and End)
    // (display order also gives priority for mouse hovering), except when a popup is open
    void KeepWindowOnTop();
    // windows begun between BeginWindowGroup() and EndWindowGroup() behave as one for display order:
    // when one of them is focused (e.g. clicked), the others are brought to front with it
    int  BeginWindowGroup();
    void EndWindowGroup(int group);
    bool TextButton    (const char* text, const char *tooltip = nullptr, const char *shortcut = nullptr);

    // selector of files with their preview, in a grid of images in 3 or 2 columns (filename in tooltip),
    // or in a list of filenames with a small image on the left.
    // The texture, texture coordinates and aspect ratio of a preview are given by the preview callback
    // (returns false if not available: an icon of the type of file is shown).
    // size.y is the maximum height. Returns true when a file is clicked (selected is updated),
    // and activated is set to true on double clic
    typedef enum {
        FILESELECTOR_GRID = 0,
        FILESELECTOR_GRID_LARGE,
        FILESELECTOR_LIST
    } FileSelectorMode;
    typedef std::function<bool(const std::string &, unsigned int *, ImVec2 *, ImVec2 *, float *)> FilePreviewCallback;
    bool FileSelector (const char *id, const std::list<std::string> &files, std::string *selected,
                       const ImVec2 &size, FileSelectorMode mode, FilePreviewCallback preview,
                       bool *activated = nullptr);

    // tooltip and mouse over help
    void setToolTipsEnabled (bool on);
    bool toolTipsEnabled ();
    void ToolTip    (const char* desc, const char* shortcut = nullptr);
    void HelpToolTip(const char* desc, const char* shortcut = nullptr);
    void Indication (const char* desc, const char* icon, const char* shortcut = nullptr);
    void Indication (const char* desc, int i, int j, const char* shortcut = nullptr);

    // sliders
    bool SliderTiming (const char* label, uint *ms, uint v_min, uint v_max, uint v_step, const char* text_max = nullptr);
    void RenderTimeline (ImVec2 min_bbox, ImVec2 max_bbox, guint64 begin, guint64 end, guint64 step, bool verticalflip = false);
    void RenderTimelineBPM (ImVec2 min_bbox, ImVec2 max_bbox, double tempo, double quantum, guint64 begin, guint64 end, guint64 step, bool verticalflip = false);
    bool InvisibleSliderInt(const char* label, uint *index, uint min, uint max, const ImVec2 size);
    bool InvisibleSliderFloat(const char* label, float *index, float min, float max, const ImVec2 size);
    bool HSliderInt(const char *id, const ImVec2 &size, int *v, int v_min, int v_max);
    bool HSliderUInt64(const char *id, const ImVec2 &size, guint64 *v, guint64 v_min, guint64 v_max);
    void ValueBar(float fraction, const ImVec2& size_arg);

    // fonts from resources 'fonts/'
    typedef enum {
        FONT_DEFAULT =0,
        FONT_BOLD,
        FONT_ITALIC,
        FONT_MONO,
        FONT_LARGE
    } font_style;
    void SetFont (font_style type, const std::string &ttf_font_name, int pointsize, int oversample = 2);
    void PushFont (font_style type);
    void ImageGlyph(font_style type, char c, float h = 60);
    void Spacing();

    // text input
    bool InputTime(const char *label, guint64 *time, guint64 max_time, bool *valid, ImGuiInputTextFlags flag = 0);
    bool InputText(const char* label, std::string* str, ImGuiInputTextFlags flag = ImGuiInputTextFlags_CharsNoBlank);
    bool InputTextMultiline(const char* label, std::string* str, const ImVec2& size = ImVec2(0, 0), int *numline = NULL);
    void TextMultiline(const char* label, const std::string &str, float width);

    bool InputCodeMultiline(const char* label, std::string *str, const ImVec2& size = ImVec2(0, 0), int *numline = NULL);
    void CodeMultiline(const char* label, const std::string &str, float width);

    std::string truncatedText(const std::string &text, float width);

    // accent color of UI
    typedef enum {
        ACCENT_BLUE =0,
        ACCENT_ORANGE,
        ACCENT_GREEN
    } accent_color;
    void SetAccentColor (accent_color color);
    struct ImVec4 HighlightColor (bool active = true);

    // varia
    void WindowText(const char* window_name, ImVec2 window_pos, const char* text);
    bool WindowButton(const char* window_name, ImVec2 window_pos, const char* text);
    void WindowDragFloat(const char* window_name, ImVec2 window_pos, float* v, float v_speed, float v_min, float v_max, const char* format);

    // Helper functions for imgui window aspect-ratio constraints
    struct CustomConstraints
    {
        static void AspectRatio(ImGuiSizeCallbackData* data) {
            float *ar = (float*) data->UserData;
            data->DesiredSize.y = (data->CurrentSize.x / (*ar)) + 35.f;
        }
        static void Square(ImGuiSizeCallbackData* data) {
            data->DesiredSize.x = data->DesiredSize.y = (data->DesiredSize.x > data->DesiredSize.y ? data->DesiredSize.x : data->DesiredSize.y);
        }
    };

    ImVec4 ColorConvertARGBToFloat4(ImU32 in);
    ImU32 ColorConvertFloat4ToARGB(const ImVec4 &in);
}

#endif // __IMGUI_TOOLKIT_H_
