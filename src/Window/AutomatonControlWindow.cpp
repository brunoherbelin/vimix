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

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <set>

// ImGui
#include "Toolkit/ImGuiToolkit.h"
#include "imgui.h"
#include "imgui_internal.h"

#include "defines.h"
#include "IconsVimixImage.h"
#include "Settings.h"
#include "Metronome.h"
#include "Mixer.h"
#include "Draft.h"
#include "Session.h"
#include "ActionManager.h"
#include "Source/Source.h"
#include "Automaton/AutomatonMath.h"
#include "Automaton/AutomatonRig.h"
#include "Automaton/PathAutomaton.h"
#include "UserInterfaceManager.h"

#include "AutomatonControlWindow.h"

#define AUTOMATON_IMGUI_COLOR(a) ImVec4(COLOR_AUTOMATON, a)
#define AUTOMATON_ALPHA_CURVE          1.0f   // timeline curve
#define AUTOMATON_ALPHA_CURVE_PAUSED   0.4f   // timeline curve of a paused automaton
#define AUTOMATON_ALPHA_CURVE_DISABLED 0.3f  // timeline curve of a disabled automaton
#define AUTOMATON_ALPHA_MARK           0.8f   // timeline marks of events
#define AUTOMATON_ALPHA_HEAD           1.0f   // timeline head of a paused automaton
#define AUTOMATON_ALPHA_GRID_HEAD      0.5f   // play head of the metronome in the beats grid
#define AUTOMATON_ALPHA_MARK_DISABLED  0.3f   // timeline marks of events of a disabled automaton

AutomatonControlWindow::AutomatonControlWindow () : WorkspaceWindow("Kinetics"), name_id_(0), name_editing_(0), name_focus_(false), drag_offset_(0.0), drag_period_(4.0), drag_anchor_(0.0), drag_anchor_x_(0.f), drag_span_(0.0), drag_page_(0.0), drag_mode_(1), period_slider_(2.f), period_sliding_(false)
{
    name_buffer_[0] = '\0';
}

void AutomatonControlWindow::setVisible (bool on)
{
    // restore workspace to show the window
    if (WorkspaceWindow::clear_workspace_enabled) {
        WorkspaceWindow::restoreWorkspace(on);
        // do not change status if ask to hide (consider user asked to toggle because the window was not visible)
        if (!on)  return;
    }

    if (Settings::application.widget.automatons_view > 0 &&
        Settings::application.widget.automatons_view != Settings::application.current_view) {
        Settings::application.widget.automatons_view = -1;
        on = true;
    }

    Settings::application.widget.automatons = on;
}

bool AutomatonControlWindow::Visible () const
{
    return ( Settings::application.widget.automatons
             && (Settings::application.widget.automatons_view < 0 ||
                 Settings::application.widget.automatons_view == Settings::application.current_view )
             );
}

void AutomatonControlWindow::Render ()
{
    const float h = ImGui::GetTextLineHeight();
    ImGui::SetNextWindowPos(ImVec2(520, 420), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(34.f * h, 20.f * h), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(24.f * h, 13.f * h), ImVec2(FLT_MAX, FLT_MAX));

    if ( !ImGui::Begin(name_, &Settings::application.widget.automatons,
                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoTitleBar |
                       ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoNavInputs ))
    {
        ImGui::End();
        return;
    }

    AutomatonRig *rig = Mixer::manager().session()->automatons();
    View *view = Mixer::manager().view();
    const bool can_insert = !Draft::manager().active() && !Mixer::manager().editingDraft();

    // menu (no title bar)
    if (ImGui::BeginMenuBar())
    {
        if (ImGuiToolkit::IconButton(ICON_VI_CLOSE_WIDGET))
            Settings::application.widget.automatons = false;

        if (ImGui::BeginMenu(IMGUI_TITLE_AUTOMATONS))
        {
            // global disable (temporary: automatons do not act on sources)
            // all are back to their start first: out of the way, ready to play from the start when enabled
            bool disabled = Settings::application.automatons_disabled;
            if ( ImGui::MenuItem( ICON_FA_BAN "  Disable", nullptr, &disabled) ) {
                if (disabled)
                    rig->rewind();
                Settings::application.automatons_disabled = disabled;
            }

            ImGui::Separator();
            if ( ImGui::MenuItem( ICON_FA_PLAY "  Play all", nullptr, false, rig->anyPaused()) ) {
                rig->setPaused(false);
                Action::manager().store("Kinetics: Play all");
            }
            if ( ImGui::MenuItem( ICON_FA_PAUSE "  Pause all", nullptr, false, !rig->empty() && !rig->allPaused()) ) {
                rig->setPaused(true);
                Action::manager().store("Kinetics: Pause all");
            }
            if ( ImGui::MenuItem( ICON_FA_FAST_BACKWARD "  Restart all", nullptr, false, !rig->empty()) ) {
                rig->restart();
                Action::manager().store("Kinetics: Restart all");
            }
            if ( ImGui::MenuItem( ICON_FA_TRASH "  Delete all", nullptr, false, !rig->empty()) ) {
                // (linked sources stay where they are, see AutomatonRig::remove)
                const std::vector<Automaton *> all(rig->begin(), rig->end());
                for (auto a : all)
                    rig->remove(a);
                Action::manager().store("Kinetics: Delete all");
            }

            // timing of all looping automatons (one cycle has no phase)
            ImGui::Separator();
            bool any_loop = false;
            for (auto it = rig->begin(); it != rig->end(); ++it)
                any_loop |= (*it)->loop();
            if ( ImGuiToolkit::MenuItemIcon( ICON_VI_PHASE_RESET, " Reset phase shift all", nullptr, false, any_loop) ) {
                rig->lock();
                for (auto it = rig->begin(); it != rig->end(); ++it)
                    if ((*it)->loop())
                        (*it)->setOffset(0.0);
                rig->unlock();
                Action::manager().store("Kinetics: Reset phase all");
            }
            // (same limits as scaling the cycle on the timeline)
            static const double factors[2] = { 2.0, 0.5 };
            static const char *labels[2] = { " " UNICODE_MULTIPLY "2 Scale cycle all", " " UNICODE_HALF " Scale cycle all" };
            static const int icons[2][2] = { {ICON_VI_SPEED_SLOWDOWN}, {ICON_VI_SPEED_ACCELERATE} };
            for (int f = 0; f < 2; ++f) {
                if ( ImGuiToolkit::MenuItemIcon( icons[f][0], icons[f][1], labels[f], nullptr, false, any_loop) ) {
                    rig->lock();
                    for (auto it = rig->begin(); it != rig->end(); ++it)
                        if ((*it)->loop())
                            (*it)->setPeriod( std::min(64.0, std::max(0.25, (*it)->period() * factors[f])) );
                    rig->unlock();
                    Action::manager().store(std::string("Kinetics: ") + (labels[f] + 2));
                }
            }

            ImGui::Separator();
            if ( ImGui::MenuItem( MENU_CLOSE,  SHORTCUT_AUTOMATONS) )
                Settings::application.widget.automatons = false;

            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu(ICON_FA_PLUS "  Insert", can_insert))
        {
            for (size_t t = 0; t < Automaton::Types.size(); ++t) {
                const std::string label = std::string(Automaton::Types[t].first) + "  " + Automaton::Types[t].second;
                if ( ImGui::MenuItem( label.c_str(), nullptr, false,
                                      Automaton::accepts( (Automaton::Type) t, view->mode()) ) ) {
                    Automaton *a = rig->add( (Automaton::Type) t, view );
                    if (a)
                        Action::manager().store(a->name() + ": Insert");
                }
            }
            ImGui::Separator();
            ImGui::TextDisabled("in %s view", Settings::application.views[view->mode()].name.c_str());
            ImGui::EndMenu();
        }

        // metronome
        char info[64];
        const double q = std::max(1.0, Metronome::manager().quantum());
        const double b = rig->beats();
        snprintf(info, 64, "%.1f BPM   %d / %d",
                 Metronome::manager().tempo(), (int) std::floor(b - q * std::floor(b / q)) + 1, (int) q);
        // followed by the icon of the Timer window (to open it)
        const float w_icon = ImGui::CalcTextSize(ICON_FA_CLOCK).x + ImGui::GetStyle().ItemSpacing.x;
        const float w = ImGui::CalcTextSize(info).x + ImGui::GetStyle().ItemSpacing.x + w_icon;
        ImGui::SameLine(ImGui::GetWindowWidth() - w - ImGui::GetStyle().WindowPadding.x);
        ImGui::TextDisabled("%s", info);
        ImGui::SameLine();
        if (ImGuiToolkit::IconButton(ICON_FA_CLOCK, "Timer", SHORTCUT_TIMER))
            UserInterface::manager().timercontrol.setVisible(true);

        ImGui::EndMenuBar();
    }

    // timelines on top, control bar of selected automaton at the bottom of the window
    const ImGuiContext& g = *GImGui;
    const float bar_height = g.FontSize + g.Style.FramePadding.y * 4.0f;
    const float timeline_h = std::max(bar_height, ImGui::GetContentRegionAvail().y - bar_height - g.Style.ItemSpacing.y - 2.f * g.Style.FramePadding.y);
    ImGui::BeginChild("##AutomatonTimelines", ImVec2(0, timeline_h));
    RenderTimelines(rig);
    // clic in the background deselects
    if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered())
        rig->setSelected(nullptr);
    ImGui::EndChild();

    DrawControlBar(rig, rig->selected());

    ImGui::End();
}

void AutomatonControlWindow::RenderTimelines (AutomatonRig *rig)
{
    if (rig->empty()) {
        ImGui::Spacing();
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_ITALIC);
        ImGui::TextDisabled("No kinetic in this session. Insert one with +.");
        ImGui::PopFont();
        return;
    }

    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImGuiStyle &style = ImGui::GetStyle();
    const float label_w = 11.f * ImGui::GetTextLineHeight();
    // same height as the timelines of the media player (double line)
    const float row_h = (ImGui::GetFontSize() + style.FramePadding.y) * 2.f;
    const float header_h = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float x0 = origin.x + label_w;
    // two columns of small stacked buttons on the right (minimal margin for the icon of last column)
    const float period_w = 0.5f * row_h;
    const float x1 = origin.x + width - 2.f * period_w - 4.f - std::max(0.f, ImGui::GetFrameHeight() - period_w);
    const float xb = x1 + 2.f;                                   // drag mode buttons
    const float xs = xb + period_w + style.ItemInnerSpacing.x;                        // reset phase and shape buttons
    const float bottom = origin.y + header_h + row_h * float(rig->size());
    // line of time in seconds below the rows (same height as the line of beats)
    const float footer_h = header_h;

    // the width of the timeline is the longest cycle (or pattern of cycles)
    double span = 1.0;
    for (auto it = rig->begin(); it != rig->end(); ++it)
        span = std::max(span, (*it)->repetition());
    // timeline shows the current page of time
    const double beats = rig->beats();
    double page = std::floor(beats / span) * span;
    // unchanged while dragging a timeline (to not rescale under the mouse)
    if (drag_span_ > 0.0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        drag_span_ = 0.0;
    if (drag_span_ > 0.0) {
        span = drag_span_;
        page = drag_page_;
    }
    auto X = [&](double t) { return x0 + (x1 - x0) * float((t - page) / span); };

    const ImU32 col_grid = ImGui::GetColorU32(ImGuiCol_Text, 0.12f);
    const ImU32 col_bar  = ImGui::GetColorU32(ImGuiCol_Text, 0.35f);
    const ImU32 col_text = ImGui::GetColorU32(ImGuiCol_TextDisabled);

    // beats grid, with bars of the metronome quantum
    const double quantum = std::max(1.0, Metronome::manager().quantum());
    for (int k = 0; k <= int(std::ceil(span)); ++k) {
        const double t = page + k;
        const float x = X(t);
        if (x > x1 + 1.f)
            break;
        const double in_bar = t - quantum * std::floor(t / quantum);
        const bool bar = in_bar < 0.5;
        dl->AddLine(ImVec2(x, origin.y + header_h * 0.5f), ImVec2(x, bottom), bar ? col_bar : col_grid);
        if (k < int(std::ceil(span))) {
            char txt[16];
            snprintf(txt, 16, "%d", int(std::round(in_bar)) + 1);
            // last beat of the phase (quantum of the timer) fully opaque, to show its length
            const bool last = int(std::round(in_bar)) + 1 == int(std::round(quantum));
            // centered in the beat (in its visible part, if the last beat is cut by the timeline)
            const float xc = 0.5f * (x + std::min(X(t + 1.0), x1)) - 0.5f * ImGui::CalcTextSize(txt).x;
            dl->AddText(ImVec2(xc, origin.y), last ? ImGui::GetColorU32(ImGuiCol_Text) : bar ? col_bar : col_text, txt);
        }
    }

    // phase lock (of the session), on the right of the beats grid:
    // play and pause do not shift the cycles
    ImGui::SetCursorScreenPos(ImVec2(xb + 3.f, origin.y));
    bool lock = rig->phaseLock();
    static const char *tooltips_lock[2] = { "Phase unlocked\nPlay continues at the next beat (shifting the cycle)",
                                            "Phase locked\nPlay continues when the cycle comes back to where it stopped" };
    if (ImGuiToolkit::IconToggle(ICON_VI_PHASE_UNLOCKED, ICON_VI_PHASE_LOCKED, &lock, tooltips_lock)) {
        rig->setPhaseLock(lock);
        Action::manager().store(std::string("Kinetics: Phase lock ") + (lock ? "on" : "off"));
    }

    // play head of the metronome in the beats grid (short, semi transparent)
    if (beats >= page && beats <= page + span) {
        ImVec4 c = ImGuiToolkit::HighlightColor();
        c.w *= AUTOMATON_ALPHA_GRID_HEAD;
        const float x = X(beats);
        dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + header_h), ImGui::GetColorU32(c), 2.f);
    }

    // marks of events across all rows (drawn faint, on top of rows)
    std::vector<float> marks;

    int i = 0;
    for (auto it = rig->begin(); it != rig->end(); ++it, ++i) {
        Automaton *a = *it;
        const float y = origin.y + header_h + row_h * float(i);
        const bool selected = rig->selected() == a;
        ImGui::PushID( (int) (a->id() & 0x7FFFFFFF) );

        // items of the row are vertically centered (placed one after the other on their own line,
        // to avoid the text baseline offset of SameLine)
        const float yc = y + 0.5f * row_h;
        float xc = origin.x;
        auto place = [&](float h) { ImGui::SetCursorScreenPos(ImVec2(xc, yc - 0.5f * h)); };
        auto next  = [&]() { xc = ImGui::GetItemRectMax().x + style.ItemSpacing.x; };

        // icon of the view of the automaton
        place(a->mode() == View::LAYER ? ImGui::GetTextLineHeightWithSpacing() : ImGui::GetTextLineHeight());
        // enabled if it is the current view
        const bool inview = Mixer::manager().view()->mode() == a->mode();
        if (a->mode() == View::LAYER)
            ImGuiToolkit::Icon(ICON_VI_LAYERS, inview);
        else if (inview)
            ImGui::Text("%s", a->mode() == View::MIXING ? ICON_FA_BULLSEYE : ICON_FA_OBJECT_UNGROUP);
        else
            ImGui::TextDisabled("%s", a->mode() == View::MIXING ? ICON_FA_BULLSEYE : ICON_FA_OBJECT_UNGROUP);
        if (ImGui::IsItemHovered())
            ImGuiToolkit::ToolTip( (Settings::application.views[a->mode()].name + " view").c_str() );
        next();

        // ViewSpace (same as for sources)
        static std::vector< std::pair<int,int> > ws_icon = { {ICON_VI_VIEWSPACE_1},
                                                            {ICON_VI_VIEWSPACE_2},
                                                            {ICON_VI_VIEWSPACE_3},
                                                            {ICON_VI_VIEWSPACE_4} };
        static std::vector< std::string > ws_tooltip = { "Workspace 1", "Workspace 2",
                                                         "Workspace 3", "Workspace 4" };
        // linked sources and automaton share the same ViewSpace:
        // with one source linked, both change; with several, the automaton follows its sources
        std::set<uint64_t> linked;
        if (PathAutomaton *pa = dynamic_cast<PathAutomaton *>(a))
            linked = pa->linkedSources();
        int ws_index = (int) a->viewSpace();
        const bool singleviewspace = Mixer::manager().viewSpaceOnlyShown((uint) ws_index);
        place(linked.size() > 1 ? ImGui::GetTextLineHeightWithSpacing() : ImGui::GetFrameHeight());
        if (linked.size() > 1) {
            // cannot change
            ImGuiToolkit::Icon(ws_icon[ws_index].first, ws_icon[ws_index].second, false);
            if (ImGui::IsItemHovered())
                ImGuiToolkit::ToolTip( (std::string("Workspace ") + std::to_string(ws_index + 1) +
                                        "\nSame as its linked sources").c_str() );
        }
        else if (ImGuiToolkit::IconMultistate(ws_icon, &ws_index, ws_tooltip)) {
            rig->lock();
            a->setViewSpace((uint) ws_index);
            rig->unlock();
            // the source linked goes too (and other automatons follow it)
            Source *s = linked.empty() ? nullptr : Mixer::manager().findSource(*linked.begin());
            if (s)
                Mixer::manager().setViewSpace(s, (uint) ws_index);
            Action::manager().store(a->name() + ": Workspace " + std::to_string(ws_index + 1));
            // keep the automaton visible if its workspace was the only one shown
            if ( singleviewspace ){
                rig->setSelected(a);
                Mixer::manager().showViewSpace(a->viewSpace(), true, true);
                if (Mixer::manager().view()->mode() != a->mode())
                    Mixer::manager().setView(a->mode());
            };
        }
        next();

        const std::string label = std::string(Automaton::Types[a->type()].first) + " " + a->name();
        // dimmed if its workspace is hidden
        const bool shown = Mixer::manager().viewSpaceShown(a->viewSpace());
        if (!shown)
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (!a->active()) {
            ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImGui::GetStyleColorVec4(ImGuiCol_FrameBgHovered));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImGui::GetStyleColorVec4(ImGuiCol_FrameBgActive));
        }
        // select, and show only its workspace (to interact with it in the view)
        auto select = [rig, a]() {
            rig->setSelected(a);
            Mixer::manager().showViewSpace(a->viewSpace(), true, true);
            if (Mixer::manager().view()->mode() != a->mode())
                Mixer::manager().setView(a->mode());
        };
        // selectable of the height of the row background, with text centered
        // (or input text to edit the name)
        const float w_label = x0 - xc - style.ItemSpacing.x;
        if (name_editing_ == a->id()) {
            ImGui::SetCursorScreenPos(ImVec2(xc, yc - 0.5f * ImGui::GetFrameHeight()));
            ImGui::SetNextItemWidth(w_label);
            if (name_focus_) {
                ImGui::SetKeyboardFocusHere();
                name_focus_ = false;
            }
            if (ImGui::InputText("##rowname", name_buffer_, 64,
                    ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CharsNoBlank)
                || ImGui::IsItemDeactivatedAfterEdit()) {
                if (strlen(name_buffer_) > 0 && a->name() != name_buffer_) {
                    // (one word, unique among kinetics and sources: can be targetted by OSC)
                    rig->rename(a, name_buffer_);
                    Action::manager().store(a->name() + ": Rename");
                }
                name_editing_ = 0;
            }
            // back to selectable when leaving the input
            if (ImGui::IsItemDeactivated())
                name_editing_ = 0;
        }
        else {
            ImGui::SetCursorScreenPos(ImVec2(xc, y + 2.f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x, 0.f));
            ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.f, 0.5f));
            if (ImGui::Selectable(label.c_str(), selected, 0,  ImVec2(w_label, row_h - 4.f)))
                select();
            ImGui::PopStyleVar(2);
            // edit name button, right aligned on the selectable of the selected automaton
            if (selected) {
                ImGui::SetItemAllowOverlap();
                ImGui::SetCursorScreenPos(ImVec2(xc + w_label - 0.5f * ImGui::GetFrameHeight(), yc - 0.5f * ImGui::GetFrameHeight()));
                if (ImGuiToolkit::IconButton(ICON_FA_I_CURSOR, "Rename")) {
                    name_editing_ = a->id();
                    name_focus_ = true;
                    name_id_ = a->id();
                    strncpy(name_buffer_, a->name().c_str(), 63);
                    name_buffer_[63] = '\0';
                }
            }
        }
        if (!a->active())
            ImGui::PopStyleColor(3);
        if (!shown)
            ImGui::PopStyleColor();


        // one cycle (not looping): a shot on its own clock
        const bool once = !a->loop();
        // looping: duration of the cycle, or of all cycles of the pattern
        const double r = a->repetition();

        // clic in the timeline also selects
        ImGui::SetCursorScreenPos(ImVec2(x0, y));
        if (ImGui::InvisibleButton("##row", ImVec2(std::max(1.f, x1 - x0), row_h)))
            select();
        // drag the timeline of the selected automaton to
        // - shift its phase (by quarters of beat)
        // - or scale its cycle duration, stretching from the start of the cycle
        //   at the left of the timeline (fixed when starting to drag)
        // (one cycle: no phase, scaling from the left of the timeline)
        const int drag_mode = once ? 1 : drag_mode_;
        if (selected) {
            if (ImGui::IsItemActivated()) {
                drag_offset_ = a->offset();
                drag_period_ = a->period();
                drag_anchor_ = once ? page : drag_offset_ + std::floor((page - drag_offset_) / r) * r;
                drag_anchor_x_ = X(drag_anchor_);
                drag_span_ = span;
                drag_page_ = page;
            }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                const ImVec2 delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
                if (drag_mode == 0) {
                    const double d = double(delta.x / (x1 - x0)) * span;
                    a->setOffset( std::round((drag_offset_ + d) * 4.0) / 4.0 );
                }
                else {
                    // ratio of distances to the anchor (grab point follows the mouse)
                    const float xg = std::max(ImGui::GetIO().MouseClickedPos[ImGuiMouseButton_Left].x - drag_anchor_x_, 10.f);
                    const double k = double(std::max(xg + delta.x, 1.f) / xg);
                    // whole beats (quarters of beat below one beat)
                    double p = drag_period_ * k;
                    p = p < 1.0 ? std::round(p * 4.0) / 4.0 : std::round(p);
                    p = std::min(64.0, std::max(0.25, p));
                    // a cycle still starts at the anchor (exact: no rounding needed)
                    a->setPeriod(p);
                    if (!once) {
                        const double rp = a->repetition();
                        a->setOffset( drag_anchor_ - rp * std::floor(drag_anchor_ / rp) );
                    }
                }
            }
            if (ImGui::IsItemDeactivated()) {
                drag_span_ = 0.0;
                if (a->period() != drag_period_)
                    Action::manager().store(a->name() + ": Period");
                else if (a->offset() != drag_offset_)
                    Action::manager().store(a->name() + ": Phase");
            }
            if (ImGui::IsItemHovered() || ImGui::IsItemActive())
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        }
        if (ImGui::IsItemHovered()) {
            char info[64];
            if (once)
                snprintf(info, 64, "%g beat%s, one cycle", a->period(), a->period() == 1.0 ? "" : "s");
            else if (std::abs(a->offset()) < 1e-6)
                snprintf(info, 64, "%g beat%s / cycle, no phase shift", a->period(), a->period() == 1.0 ? "" : "s");
            else
                snprintf(info, 64, "%g beat%s / cycle, shift by %+g", a->period(), a->period() == 1.0 ? "" : "s", a->offset());
            // pattern of cycles, if any (e.g. "1100")
            std::string tip(info);
            if (!once && !a->pattern().empty()) {
                tip += "\npattern ";
                for (bool s : a->pattern())
                    tip += s ? '1' : '0';
            }
            ImGuiToolkit::ToolTip(tip.c_str());
        }

        // mode of drag on timeline (selected automaton only): toggle up / down
        if (selected) {
            // filled rect on the active mode
            const float ym = y + 0.5f * row_h;
            dl->AddRectFilled(ImVec2(xb, drag_mode == 0 ? y + 2.f : ym), ImVec2(xb + period_w, drag_mode == 0 ? ym : y + row_h - 2.f),
                              ImGui::GetColorU32(ImGuiCol_FrameBg), 0);
            // (no phase for single shot)
            ImGuiToolkit::PushDisabled(once);
            ImGui::SetCursorScreenPos(ImVec2(xb, y));
            if (ImGuiToolkit::IconButton(ICON_VI_PHASE_SHIFT, "Phase shift\nDrag timeline to shift cycle in time"))
                drag_mode_ = 0;
            ImGui::SetCursorScreenPos(ImVec2(xb, ym));
            if (ImGuiToolkit::IconButton(ICON_VI_PHASE_SCALE, "Scale cycle\nDrag timeline to change cycle duration"))
                drag_mode_ = 1;

            // reset phase shift (no background)
            ImGui::SetCursorScreenPos(ImVec2(xs, y));
            if (ImGuiToolkit::IconButton(ICON_VI_PHASE_RESET, "Reset phase shift") && a->offset() != 0.0) {
                a->setOffset(0.0);
                Action::manager().store(a->name() + ": Phase");
            }
            ImGuiToolkit::PopDisabled(once);
            // shape of the motion curve
            static std::vector< std::pair<int, int> > icons_shape = { {ICON_VI_MOTION_LINEAR}, {ICON_VI_MOTION_SMOOTH}, {ICON_VI_MOTION_PULSE} };
            static std::vector< std::string > tooltips_shape = { "Linear curve", "Smooth curve", "Pulse curve" };
            ImGui::SetCursorScreenPos(ImVec2(xs, ym));
            int shape = a->shape();
            if (ImGuiToolkit::IconMultistate(icons_shape, &shape, tooltips_shape)) {
                a->setShape(shape);
                Action::manager().store(a->name() + ": Curve " + Automaton::Shapes[shape]);
            }

        }

        ImGui::PopID();

        // row background
        const ImU32 col_row = ImGui::GetColorU32(ImGuiCol_FrameBgActive, selected ? 1.3f : a->active() ? 0.5f : 0.1f);
        dl->AddRectFilled(ImVec2(x0, y + 2.f), ImVec2(x1, y + row_h - 2.f), col_row, style.FrameRounding);

        const ImU32 col_curve = ImGui::GetColorU32(AUTOMATON_IMGUI_COLOR(!a->active() ? AUTOMATON_ALPHA_CURVE_DISABLED : (a->paused() ? AUTOMATON_ALPHA_CURVE_PAUSED : AUTOMATON_ALPHA_CURVE)));
        const ImU32 col_mark  = ImGui::GetColorU32(AUTOMATON_IMGUI_COLOR(a->active() ? AUTOMATON_ALPHA_MARK : AUTOMATON_ALPHA_MARK_DISABLED));
        const float width_curve = selected ? 2.5f : 1.5f;

        // play head of the automaton: moving with beats when playing,
        // otherwise frozen at the location of pause or where the motion was
        // stopped by disabling (first occurrence in this page)
        const bool still = a->paused() || a->resuming() || !a->active();
        double th = beats;
        if (still)
            th = a->time() - r * std::floor((a->time() - page) / r);

        // one cycle (not looping): a shot on its own clock, left aligned
        // (the moment it will start is shown in beats, see below)
        double t_start = page, t_end = page + span;
        if (once) {
            t_end = t_start + a->period();
            th = t_start + a->shot() * a->period();
        }

        // motion curve over the page of time (over the cycle if one only)
        const float top = y + 5.f, low = y + row_h - 5.f;
        const double t0 = std::max(page, t_start), t1 = std::min(page + span, t_end);
        if (t1 > t0) {
            const int N = std::max(2, int((X(t1) - X(t0)) / 2.f));
            std::vector<ImVec2> points;
            points.reserve(N + 1);
            for (int k = 0; k <= N; ++k) {
                const double t = t0 + (t1 - t0) * double(k) / double(N);
                const float u = once ? float(std::min((t - t_start) / a->period(), std::nextafter(1.0, 0.0)))
                                     : float(a->progressAt(t));
                points.push_back( ImVec2(X(t), low - (low - top) * a->curve(u)) );
            }
            dl->AddPolyline(points.data(), (int) points.size(), col_curve, false, width_curve);
        }

        // events: start of cycles and remarkable instants (and end of cycle if one only)
        // (pattern: remarkable instants only in cycles played, thick mark at its start)
        const std::vector<bool> pattern = once ? std::vector<bool>() : a->pattern();
        std::vector<float> events = a->events();
        events.insert(events.begin(), 0.f);
        if (once)
            events.push_back(1.f);
        const double c0 = once ? 0.0 : AutomatonMath::cycle(page, a->period(), a->offset());
        const double c1 = once ? 0.0 : c0 + std::ceil(span / a->period()) + 1.0;
        const double origin_cycles = once ? t_start : a->offset();
        for (double c = c0; c <= c1; c += 1.0) {
            // cycle in the pattern
            size_t k = 0;
            if (!pattern.empty()) {
                const double n = double(pattern.size());
                k = std::min(size_t(c - n * std::floor(c / n)), pattern.size() - 1);
            }
            for (size_t e = 0; e < events.size(); ++e) {
                if (e > 0 && !pattern.empty() && !pattern[k])
                    break;
                const double t = origin_cycles + (c + events[e]) * a->period();
                if (t < page - 1e-6 || t > page + span + 1e-6)
                    continue;
                const float x = X(t);
                const bool bound = (e == 0 && k == 0) || (once && e + 1 == events.size());
                dl->AddLine(ImVec2(x, y + 2.f), ImVec2(x, y + row_h - 2.f), col_mark, bound ? 2.f : 1.f);
                if (selected)
                    marks.push_back(x);
            }
        }

        // play head of the automaton (gray if disabled, like the selectable of the row)
        const ImU32 col_head = a->active() ? ImGui::GetColorU32(ImGuiToolkit::HighlightColor())
                                            : ImGui::GetColorU32(ImGuiCol_FrameBg);
        if (th >= page - 1e-6 && th <= page + span + 1e-6) {
            const float x = X(th);
            if (once || !a->resuming())
                dl->AddLine(ImVec2(x, y + 2.f), ImVec2(x, y + row_h - 2.f), col_head, 2.f);
            dl->AddCircleFilled(ImVec2(x, low - (low - top) * a->curve(float(a->progress()))), 4.f, col_head);
        }
        // moment when the motion will resume
        if (a->resuming() && a->resumeTime() != Automaton::TIME_UNSET) {
            const double tr = a->resumeTime();
            if (tr >= page && tr <= page + span) {
                const float x = X(tr);
                dl->AddLine(ImVec2(x, y + 2.f), ImVec2(x, y + row_h - 2.f), col_head, 2.f);
                dl->AddTriangleFilled(ImVec2(x - 6.f, y + 2.f), ImVec2(x + 6.f, y + 2.f),
                                      ImVec2(x, y + 11.f), col_head);
            }
        }
        // moment when the motion will stop (pause pending)
        if (a->pausing() && a->stopTime() != Automaton::TIME_UNSET) {
            const double ts = a->stopTime();
            if (ts >= page && ts <= page + span) {
                const float x = X(ts);
                dl->AddLine(ImVec2(x, y + 2.f), ImVec2(x, y + row_h - 2.f), col_head, 2.f);
                dl->AddTriangleFilled(ImVec2(x - 6.f, y + row_h - 2.f), ImVec2(x + 6.f, y + row_h - 2.f),
                                      ImVec2(x, y + row_h - 11.f), col_head);
            }
        }
    }

    // events of selected automaton across all rows
    const ImU32 col_faint = ImGui::GetColorU32(AUTOMATON_IMGUI_COLOR(0.25f));
    for (float x : marks)
        dl->AddLine(ImVec2(x, origin.y + header_h), ImVec2(x, bottom), col_faint);

    // time in seconds from the start of the page, below the rows
    const double tempo = Metronome::manager().tempo();
    if (tempo > 0.0) {
        const double seconds = span * 60.0 / tempo;
        // step between ticks: enough space for their labels
        const float min_dx = ImGui::CalcTextSize("00.00s").x + 6.f;
        static const double steps[] = { 0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0 };
        double step = steps[0];
        for (double s : steps) {
            step = s;
            if ((x1 - x0) * float(s / seconds) >= min_dx)
                break;
        }
        auto XS = [&](double s) { return x0 + (x1 - x0) * float(s / seconds); };
        const float yt = bottom + 2.f;
        // total duration of the timeline, right aligned after the timeline
        char total[32];
        if (seconds >= 60.0)
            snprintf(total, 32, "%d:%04.1f", int(seconds) / 60, std::fmod(seconds, 60.0));
        else
            snprintf(total, 32, "%.2fs", seconds);
        const float x_total = origin.x + width - ImGui::CalcTextSize(total).x;
        dl->AddText(ImVec2(x_total, yt), col_bar, total);
        for (int k = 0; k * step <= seconds + 1e-6; ++k) {
            const double s = k * step;
            const float x = XS(s);
            dl->AddLine(ImVec2(x, bottom), ImVec2(x, bottom + footer_h * 0.5f), col_grid, 2.f);
            char txt[16];
            if (s >= 60.0)
                snprintf(txt, 16, "%d:%02d", int(s) / 60, int(s) % 60);
            else
                snprintf(txt, 16, "%gs", s);
            // no label overflowing the timeline
            if (x + 5.f + ImGui::CalcTextSize(txt).x <= std::min(x1, x_total - 3.f))
                dl->AddText(ImVec2(x + 5.f, yt), col_text, txt);
        }
    }

    // reserve space in window
    ImGui::SetCursorScreenPos(ImVec2(origin.x, bottom + footer_h));
    ImGui::Dummy(ImVec2(width, style.ItemSpacing.y));
}

bool AutomatonControlWindow::DrawControlBar (AutomatonRig *rig, Automaton *a)
{
    const ImGuiContext& g = *GImGui;
    const float h_space = g.Style.ItemInnerSpacing.x;
    const float v_space = g.Style.FramePadding.y;
    const float bar_height = g.FontSize + v_space * 4.0f;
    const float bar_width = ImGui::GetContentRegionAvail().x;

    // draw box
    const ImVec2 top = ImGui::GetCursorScreenPos();
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    draw_list->AddRectFilled(top, top + ImVec2(bar_width, bar_height), ImGui::GetColorU32(ImGuiCol_FrameBg), h_space);

    // buttons style
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.00f, 0.00f, 0.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.14f, 0.14f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.24f, 0.24f, 0.24f, 0.2f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.14f, 0.14f, 0.14f, 0.5f));

    ImGui::SetCursorScreenPos(top + ImVec2(h_space, v_space));

    // no automaton: disabled bar
    if (a == nullptr) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.6f, 0.6f, 0.6f, 0.5f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.f, 0.f, 0.f, 0.f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.f, 0.f, 0.f, 0.f));
        ImGui::Button(ICON_FA_FAST_BACKWARD);
        ImGui::SameLine(0, h_space);
        ImGui::Button(ICON_FA_PLAY, ImVec2(ImGui::GetFrameHeightWithSpacing(), 0));
        ImGui::PopStyleColor(3 + 5);
        ImGui::SetCursorScreenPos(top + ImVec2(0.f, bar_height + v_space));
        return false;
    }

    // restart: back to start of cycle
    if (ImGui::Button(ICON_FA_FAST_BACKWARD)) {
        rig->lock();
        a->restart( Metronome::manager().beats(), rig->phaseLock() );
        rig->unlock();
        Action::manager().store(a->name() + ": Restart");
    }
    if (ImGui::IsItemHovered())
        ImGuiToolkit::ToolTip(a->paused() || a->pausing() ? "Restart\nBack to start and stay paused"
                              : !a->loop() ? (a->sync() ? "Restart\nPlay from the start at the next beat"
                                                        : "Restart\nPlay from the start now")
                              : rig->phaseLock() ? "Restart\nBack to start, play at the next start of cycle (phase locked)"
                                                 : "Restart\nStart cycle at the next beat");

    // play / pause toggle: the action applies to the state requested (stopped, or about to stop),
    // but the icon shows the state of the motion (it changes when the action pending is effective)
    // One cycle is played (or played again from the start), never paused
    ImGui::SameLine(0, h_space);
    const bool once = !a->loop();
    const bool stopped = a->paused() || a->pausing();
    const bool moving = !a->paused() && !a->resuming();
    if (ImGui::Button(!moving || once ? ICON_FA_PLAY : ICON_FA_PAUSE,
                      ImVec2(ImGui::GetFrameHeightWithSpacing(), 0))) {
        // (one cycle waiting to start: nothing to do)
        if (stopped || !once || !a->resuming()) {
            const bool replay = once && !stopped;
            rig->lock();
            if (replay)
                a->restart( Metronome::manager().beats(), rig->phaseLock() );
            else
                a->setPaused( !stopped );
            rig->unlock();
            Action::manager().store(a->name() + (replay ? ": Play again" : stopped ? ": Play" : ": Pause"));
        }
    }
    if (ImGui::IsItemHovered()) {
        const std::string when = once ? (a->sync() ? "at the next beat" : "now")
                                      : rig->phaseLock() ? "when the cycle comes back to this point" : "at the next beat";
        std::string tip;
        if (once)
            tip = a->resuming() ? "Play\nWaiting to start " + when
                                : stopped ? "Play\nPlay the cycle once, starting " + when
                                          : "Play\nPlay again from the start, " + when;
        else if (a->pausing())
            tip = "Pause\nCancel pause and continue motion";
        else if (a->paused())
            tip = "Play\nContinue motion " + when;
        else if (a->resuming())
            tip = "Play\nCancel play and stay still";
        else
            tip = "Pause\nStop motion at the next beat";
        ImGuiToolkit::ToolTip(tip.c_str());
    }

    // waiting for the next beat to start, to resume or to pause
    if (a->resuming() || a->pausing()) {
        ImGui::SameLine(0, h_space);
        ImGui::AlignTextToFramePadding();
        ImGui::Text(ICON_FA_HOURGLASS_HALF);
        if (ImGui::IsItemHovered())
            ImGuiToolkit::ToolTip(a->pausing() ? "Waiting for the next beat to pause"
                                  : once ? "Waiting for the next beat to start"
                                  : rig->phaseLock() ? "Waiting for the cycle to come back to this point"
                                                     : "Waiting for the next beat to continue");
    }

    // right aligned: loop mode
    static std::vector< std::pair<int, int> > icons_loop = { {ICON_VI_LOOP_STOP}, {ICON_VI_LOOP_RESTART} };
    static std::vector< std::string > tooltips_loop = { "One cycle\nPlay one cycle and pause",
                                                        "Loop\nRepeat cycles indefinitely" };
    ImGui::SameLine();
    const bool directional = a->type() < Automaton::AUTOMATON_HEART;  // linear, circular and free path
    // right part: direction (or invert) loop | [linked sources] enable delete
    // the combo of linked sources takes the space left (if enough)
    PathAutomaton *pa = dynamic_cast<PathAutomaton *>(a);
    const float x_left  = ImGui::GetCursorScreenPos().x;
    const float x_right = top.x + bar_width;
    const float w_icons = bar_height * 3.f;
    const float w_sep   = ImGui::CalcTextSize("|").x + 2.f * h_space;
    float w_combo = 0.f;
    if (pa && !pa->links().empty()) {
        w_combo = std::min(8.f * ImGui::GetTextLineHeight(),
                           x_right - 2.f * bar_height - w_sep - w_icons - x_left - 2.f * h_space);
        if (w_combo < 4.f * ImGui::GetTextLineHeight())
            w_combo = 0.f;
    }
    ImGui::SetCursorScreenPos(ImVec2(x_right - 2.f * bar_height - (w_combo > 0.f ? w_combo + h_space : 0.f) - w_sep - w_icons,
                                     ImGui::GetCursorScreenPos().y));

    // direction (not reversed: clockwise, or starting from first point to second)
    if (directional) {
        static std::vector< std::pair<int, int> > icons_circular = { {ICON_VI_CLOCKWISE}, {ICON_VI_COUNTERCLOCKWISE} };
        static std::vector< std::string > tooltips_circular = { "Clockwise", "Counter-clockwise" };
        static std::vector< std::pair<int, int> > icons_linear = { {ICON_VI_RIGHT_LEFT}, {ICON_VI_LEFT_RIGHT} };
        static std::vector< std::string > tooltips_linear = { "Forward\nStart from first point", "Reverse\nStart from end point" };
        const bool circular = a->type() == Automaton::AUTOMATON_CIRCULAR;
        int current_direction = a->reverse() ? 1 : 0;
        if (ImGuiToolkit::IconMultistate(circular ? icons_circular : icons_linear, &current_direction,
                                         circular ? tooltips_circular : tooltips_linear)) {
            rig->lock();
            a->setReverse(current_direction > 0);
            rig->unlock();
            Action::manager().store(a->name() + ": Direction");
        }
        ImGui::SameLine(0, h_space);
    }
    // invert the effect of fields (pull instead of push)
    else {
        static const char *tooltips_invert[2] = { "Push\nPush sources away", "Pull\nPull sources inside" };
        bool inverted = a->reverse();
        if (ImGuiToolkit::IconToggle(ICON_VI_PUSH, ICON_VI_PULL, &inverted, tooltips_invert)) {
            rig->lock();
            a->setReverse(inverted);
            rig->unlock();
            Action::manager().store(a->name() + (inverted ? ": Pull" : ": Push"));
        }
        ImGui::SameLine(0, h_space);
    }

    // sync to beat (one cycle only, looping is always synced)
    if (!a->loop()) {
        static std::vector< std::pair<int, int> > icons_sync = { {ICON_VI_SYNC_NONE}, {ICON_VI_SYNC_BEAT} };
        static std::vector< std::string > tooltips_sync = { "A-Sync\nPlay and restart now (not aligned with beats)",
                                                            "Sync to beat\nPlay and restart at the next beat" };
        int current_sync = a->sync() ? 1 : 0;
        if (ImGuiToolkit::IconMultistate(icons_sync, &current_sync, tooltips_sync)) {
            rig->lock();
            a->setSync(current_sync > 0);
            rig->unlock();
            Action::manager().store(a->name() + (a->sync() ? ": Sync to beat" : ": A-Sync"));
        }
        ImGui::SameLine(0, h_space);
    }
    // pattern of cycles (looping only; popup drawn with the default style, below)
    else {
        if (ImGuiToolkit::IconButton(ICON_VI_PATTERN, "Pattern\nCycles played or holding in the loop"))
            ImGui::OpenPopup("##AutomatonPattern");
        ImGui::SameLine(0, h_space);
    }

    int current_loop = a->loop() ? 1 : 0;
    if (ImGuiToolkit::IconMultistate(icons_loop, &current_loop, tooltips_loop)) {
        rig->lock();
        a->setLoop(current_loop > 0);
        rig->unlock();
        Action::manager().store(a->name() + (a->loop() ? ": Loop" : ": One cycle"));
    }

    // Separator
    ImGui::SameLine(0, h_space);
    ImGui::Text("|");

    // linked sources: select one to unlink it
    if (w_combo > 0.f) {
        ImGui::SameLine(0, h_space);
        ImGui::SetNextItemWidth(w_combo);
        const size_t n = pa->links().size();
        const std::string label = std::string(ICON_FA_LINK "  ") + std::to_string(n) + (n > 1 ? " sources" : " source");
        if (ImGui::BeginCombo("##AutomatonLinks", label.c_str())) {
            AutomatonLink to_remove;
            bool remove = false;
            int k = 0;
            for (auto &l : pa->links()) {
                ImGui::PushID(k++);
                Source *s = Mixer::manager().findSource(l.source);
                const std::string item = (s ? std::string(s->initials()) + " - " + s->name() : std::string("(missing source)"))
                                         + "  (" + AutomatonRig::linkLabel(l, pa->mode()) + ")";
                if (ImGui::MenuItem(item.c_str(), nullptr, true)) {
                    to_remove = l;
                    remove = true;
                }
                if (ImGui::IsItemHovered())
                    ImGuiToolkit::ToolTip("Unlink");
                ImGui::PopID();
            }
            ImGui::EndCombo();
            if (remove) {
                rig->unlink(pa, to_remove);
                Action::manager().store(a->name() + ": Unlink");
            }
        }
        else if (ImGui::IsItemHovered())
            ImGuiToolkit::ToolTip("Linked sources\nSelect one to unlink it");
    }

    // enable
    ImGui::SameLine(0, h_space);
    ImGui::SetCursorScreenPos(ImVec2(x_right - 2.f * bar_height, ImGui::GetCursorScreenPos().y));
    bool on = a->enabled();

    // not available if all automatons are disabled
    const bool all_disabled = Settings::application.automatons_disabled;
    ImGuiToolkit::PushDisabled(all_disabled);
    const char *tooltip[2] = {"Disabled", "Enabled"};
    if ( ImGuiToolkit::IconToggle(ICON_VI_BANNED, ICON_VI_CHECKED, &on, tooltip ) && !all_disabled ){
        rig->setEnabled(a, on);
        Action::manager().store(a->name() + (on ? ": Enable" : ": Disable"));
    }
    ImGuiToolkit::PopDisabled(all_disabled);
    if (all_disabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGuiToolkit::ToolTip("All Kinetics are disabled\n(see menu)");


    // delete, at the right end
    ImGui::SameLine(0, h_space);
    ImGui::SetCursorScreenPos(ImVec2(x_right - bar_height, ImGui::GetCursorScreenPos().y));
    const bool del = ImGui::Button(ICON_FA_TRASH);
    if (ImGui::IsItemHovered())
        ImGuiToolkit::ToolTip("Delete");

    ImGui::PopStyleColor(5);

    // pattern of cycles, above the bar and right aligned
    ImGui::SetNextWindowPos(top + ImVec2(bar_width, 0.f), ImGuiCond_Always, ImVec2(1.f, 1.f));
    if (ImGui::BeginPopup("##AutomatonPattern")) {
        DrawPattern(rig, a);
        ImGui::EndPopup();
    }

    // move cursor below the bar
    ImGui::SetCursorScreenPos(top + ImVec2(0.f, bar_height + v_space));

    if (del) {
        const std::string label = a->name() + ": Delete";
        rig->remove(a);
        Action::manager().store(label);
    }
    return del;
}

void AutomatonControlWindow::DrawPattern (AutomatonRig *rig, Automaton *a)
{
    // cycles of the pattern (without pattern: a single cycle played)
    std::vector<bool> steps = a->pattern();
    if (steps.empty())
        steps.assign(1, true);
    const float width = float(Automaton::MAX_PATTERN) * ImGui::GetFrameHeight();

    // cycles played or holding (the last cycle played cannot hold)
    static const char *tooltips[2] = { "Hold", "Play" };
    const long played = std::count(steps.begin(), steps.end(), true);
    for (size_t k = 0; k < steps.size(); ++k) {
        ImGui::PushID(int(k));
        bool on = steps[k];
        const bool locked = on && played < 2;
        ImGuiToolkit::PushDisabled(locked);
        if (ImGuiToolkit::IconToggle(ICON_VI_PATTERN_HOLD, ICON_VI_PATTERN_MOTION, &on, tooltips) && !locked) {
            steps[k] = on;
            rig->lock();
            a->setPattern(steps);
            rig->unlock();
            Action::manager().store(a->name() + ": Pattern");
        }
        ImGuiToolkit::PopDisabled(locked);
        ImGui::PopID();
        if (k + 1 < steps.size())
            ImGui::SameLine(0, 0);
    }

    // number of cycles in the pattern (new cycles holding)
    int n = int(steps.size());
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.5f * ImGui::GetFrameHeight());
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 0.5f * ImGui::GetFrameHeight());
    ImGui::SetNextItemWidth(width);
    if (ImGui::SliderInt("##PatternCycles", &n, 1, int(Automaton::MAX_PATTERN), "")) {
        steps.resize(size_t(n), false);
        // (at least one cycle played)
        if (std::find(steps.begin(), steps.end(), true) == steps.end())
            steps.front() = true;
        rig->lock();
        a->setPattern(steps);
        rig->unlock();
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
        Action::manager().store(a->name() + ": Pattern");
    ImGui::PopStyleVar(2);
}
