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

#include "IconsFontAwesome5.h"
#include "Source/MediaSource.h"
#include "Source/SourceList.h"
#include <string>
#include <algorithm>
#include <list>
#include <tuple>
#include <sstream>
#include <iomanip>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/vector_angle.hpp>

// ImGui
#include "imgui.h"
#include "Toolkit/ImGuiToolkit.h"
#include "imgui_internal.h"

#include "defines.h"
#include "IconsVimixImage.h"
#include "Settings.h"
#include "Source/Source.h"
#include "Mixer.h"
#include "Source/SourceCallback.h"
#include "ControlManager.h"
#include "Toolkit/GstToolkit.h"
#include "Metronome.h"
#include "Player/MediaPlayer.h"
#include "InputCallbacks.h"
#include "Automaton/Automaton.h"
#include "Automaton/AutomatonRig.h"

#include "InputMappingWindow.h"

InputMappingWindow::InputMappingWindow() : WorkspaceWindow("InputMappingInterface")
{
    input_mode = { ICON_FA_KEYBOARD "  Keyboard",
                   ICON_FA_CALCULATOR "   Numpad" ,
                   ICON_FA_NETWORK_WIRED "  OSC Triggers" ,
                   ICON_FA_GAMEPAD "  Gamepad 1",
                   ICON_FA_CLOCK "   Timer",
                   ICON_FA_GAMEPAD "  Gamepad 2" };
    current_input_for_mode = { INPUT_KEYBOARD_FIRST, INPUT_NUMPAD_FIRST, INPUT_OSCTRIGGER_FIRST,
                               INPUT_GAMEPAD_1_FIRST, INPUT_TIMER_FIRST, INPUT_GAMEPAD_2_FIRST };
    current_input_ = current_input_for_mode[Settings::application.mapping.mode];
    show_all_inputs_ = false;
}

void InputMappingWindow::setVisible(bool on)
{
    // restore workspace to show the window
    if (WorkspaceWindow::clear_workspace_enabled) {
        WorkspaceWindow::restoreWorkspace(on);
        // do not change status if ask to hide (consider user asked to toggle because the window was not visible)
        if (!on)  return;
    }

    if (Settings::application.widget.inputs_view > 0 && Settings::application.widget.inputs_view != Settings::application.current_view) {
        Settings::application.widget.inputs_view = -1;
        on = true;
    }

    Settings::application.widget.inputs = on;
}

bool InputMappingWindow::Visible() const
{
    return ( Settings::application.widget.inputs
             && (Settings::application.widget.inputs_view < 0 || Settings::application.widget.inputs_view == Settings::application.current_view )
             );
}

///
/// Name of each type of callback displayed in the user interface
///
static const char* callback_names[31] = { "Select",
                                   ICON_FA_BULLSEYE "  Alpha",
                                   ICON_FA_BULLSEYE "  Loom",
                                   ICON_FA_OBJECT_UNGROUP "  Geometry",
                                   ICON_FA_OBJECT_UNGROUP "  Grab",
                                   ICON_FA_OBJECT_UNGROUP "  Resize",
                                   ICON_FA_OBJECT_UNGROUP "  Turn",
                                   ICON_FA_LAYER_GROUP "  Depth",
                                   ICON_FA_PLAY_CIRCLE "  Play",
                                   ICON_FA_PLAY_CIRCLE "  Speed",
                                   ICON_FA_PLAY_CIRCLE "  Fast forward",
                                   ICON_FA_PLAY_CIRCLE "  Seek",
                                   ICON_FA_PLAY_CIRCLE "  Flag",
                                   ICON_FA_PLAY_CIRCLE "  Restart",
                                   "  None",
                                   "  None",
                                   "  None",
                                   "  None",
                                   ICON_FA_PALETTE "  Gamma",
                                   ICON_FA_PALETTE "  Brightness",
                                   ICON_FA_PALETTE "  Contrast",
                                   ICON_FA_PALETTE "  Saturation",
                                   ICON_FA_PALETTE "  Hue",
                                   ICON_FA_PALETTE "  Threshold",
                                   ICON_FA_PALETTE "  Invert",
                                   "  None",
                                   "  None",
                                   "  None",
                                   "  None",
                                   "  None",
                                   ICON_FA_BAN "  Disable"
};

static const char *callbackName(uint type)
{
    static const uint num_names = sizeof(callback_names) / sizeof(*callback_names);
    return type < num_names ? callback_names[type] : "  Other";
}

///
/// Draw a combo box listing the current source, all sources, all batch and all kinetics of
/// the current session. Returns a Target variant : target::Unset if nothing selected
///
Target InputMappingWindow::ComboSelectTarget(const Target &current)
{
    Target selected;
    Session *ses = Mixer::manager().session();

    // depending on variant, fill the label of combo
    std::string label = targetLabel(current, ses);

    if (ImGui::BeginCombo("##ComboSelectSource", label.c_str()) )
    {
        if (ImGui::Selectable( ICON_FA_MOUSE_POINTER "  Current source" )) {
            selected = target::Current{};
        }
        for (auto sit = ses->begin(); sit != ses->end(); ++sit) {
            label = std::string((*sit)->initials()) + " - " + (*sit)->name();
            if (ImGui::Selectable( label.c_str() )) {
                selected = target::Source{ (*sit)->id() };
            }
        }
        for (size_t b = 0; b < ses->numBatch(); ++b){
            label = std::string(ICON_FA_CHECK_CIRCLE " Batch #") + std::to_string(b);
            if (ImGui::Selectable( label.c_str() )) {
                selected = target::Batch{ b };
            }
        }
        AutomatonRig *rig = ses->automatons();
        for (auto ait = rig->begin(); ait != rig->end(); ++ait) {
            // (push id: names of kinetics are not unique)
            ImGui::PushID( (void*) *ait );
            label = std::string(ICON_FA_ATOM "  ") + (*ait)->name();
            if (ImGui::Selectable( label.c_str() )) {
                selected = target::Kinetic{ (*ait)->id() };
            }
            ImGui::PopID();
        }

        ImGui::EndCombo();
    }

    return selected;
}

///
/// Properties of a target, to decide which callbacks are possible on it
///
struct TargetKind
{
    bool imageprocessing = false;
    bool mediaplayer = false;
    bool kinetic = false;
    TargetKind(const Target &t, Session *se) {
        kinetic = std::holds_alternative<target::Kinetic>(t);
        if (std::holds_alternative<target::Source>(t)) {
            SourceList sl = targetSources(t, se);
            if (!sl.empty()) {
                imageprocessing = sl.front()->imageProcessingEnabled();
                mediaplayer = dynamic_cast<MediaSource*>(sl.front()) != nullptr;
            }
        }
    }
};

uint InputMappingWindow::ComboSelectCallback(uint current, bool imageprocessing, bool ismediaplayer, bool kinetic)
{
    // a kinetic can only play, pause, restart, or be disabled
    if (kinetic) {
        if (current != 0 && current != SourceCallback::CALLBACK_PLAY && current != SourceCallback::CALLBACK_REPLAY
            && current != SourceCallback::CALLBACK_DISABLE)
            return SourceCallback::CALLBACK_INVALID;

        uint selected = 0;
        if (ImGui::BeginCombo("##ComboSelectCallback", callbackName(current)) ) {
            for (uint i : { SourceCallback::CALLBACK_PLAY, SourceCallback::CALLBACK_REPLAY,
                            SourceCallback::CALLBACK_DISABLE }) {
                if ( ImGui::Selectable( callback_names[i]) )
                    selected = i;
            }
            ImGui::EndCombo();
        }
        return selected;
    }

    if (!ismediaplayer && current > SourceCallback::CALLBACK_PLAY && current <= SourceCallback::CALLBACK_FLAG)
        return SourceCallback::CALLBACK_INVALID;

    // (restart and disable are only for kinetics)
    if (current == SourceCallback::CALLBACK_REPLAY || current == SourceCallback::CALLBACK_DISABLE)
        return SourceCallback::CALLBACK_INVALID;

    if (!imageprocessing && current >= SourceCallback::CALLBACK_GAMMA)
        return SourceCallback::CALLBACK_INVALID;

    uint selected = 0;
    if (ImGui::BeginCombo("##ComboSelectCallback", callbackName(current)) ) {
        for (uint i = SourceCallback::CALLBACK_ALPHA;
            i <= (ismediaplayer ? SourceCallback::CALLBACK_FLAG : SourceCallback::CALLBACK_PLAY) ; ++i){
            if ( ImGui::Selectable( callback_names[i]) ) {
                selected = i;
            }
        }
        if (imageprocessing) {
            for (uint i = SourceCallback::CALLBACK_GAMMA; i <= SourceCallback::CALLBACK_INVERT; ++i){
                if ( ImGui::Selectable( callback_names[i]) ) {
                    selected = i;
                }
            }
        }
        ImGui::EndCombo();
    }

    return selected;
}

struct ClosestIndex
{
    int index;
    float val;
    ClosestIndex (float v) { val = v; index = 0; }
    void operator()(float v) { if (v < val) ++index; }
};

void testButton(SourceCallback *callback, const Target &target,
    const std::string& tooltip, int i, int j, Session *se = nullptr)
{
    if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tooltip.c_str());

    // by default, the target is in the current session
    if (se == nullptr)
        se = Mixer::manager().session();

    // Define the triplet type
    using SourceCallbackTriplet = std::tuple<Source*, SourceCallback*, SourceCallback*>;

    // Create a list of triplets to contain list of source and their callbacks
    static std::list<SourceCallbackTriplet> triplets;

    // kinetic being tested, and its state to revert
    static Session *kinetic_session = nullptr;
    static uint64_t kinetic_id = 0;
    static int kinetic_reverse = InputCallbacks::KINETIC_NONE;

    ImGuiToolkit::IconButton(i, j, "Press to test");
    if (ImGui::IsItemActivated())
    {
        triplets.clear();
        kinetic_reverse = InputCallbacks::KINETIC_NONE;

        // case of a kinetic target: act on it directly
        if (Automaton *a = targetKinetic(target, se)) {
            kinetic_reverse = InputCallbacks::kineticCall(se->automatons(), a, callback, Metronome::manager().beats());
            kinetic_session = se;
            kinetic_id = a->id();
        }
        // prepare all triplets for the sources of the target
        else {
            SourceList sl = targetSources(target, se);
            for (Source *s : sl) {
                SourceCallback *fwd = callback->clone();
                SourceCallback *bwd = nullptr;
                if (callback->bidirectional())
                    bwd = callback->reverse(s);
                triplets.push_back( std::make_tuple(s, fwd, bwd) );
            }
        }
        // apply all forwards callbacks
        for (const auto& [src, fwd, bwd] : triplets) {
            src->call( fwd );
        }

    }
    if (ImGui::IsItemDeactivated()) {
        // revert the kinetic (if it still exists)
        if (kinetic_reverse != InputCallbacks::KINETIC_NONE) {
            if (Automaton *a = targetKinetic(target::Kinetic{kinetic_id}, kinetic_session))
                InputCallbacks::kineticRevert(kinetic_session->automatons(), a, kinetic_reverse);
            kinetic_reverse = InputCallbacks::KINETIC_NONE;
        }
        // revert all callbacks
        for (const auto& [src, fwd, bwd] : triplets) {
            if ( bwd != nullptr )
                src->call( bwd, true );
            else if (fwd != nullptr)
                src->finish( fwd );
        }
        // finished testing: clear the triplet list
        triplets.clear();
    }
}

void InputMappingWindow::SliderParametersCallback(SourceCallback *callback, const Target &target)
{
    const float right_align = -1.05f * ImGui::GetTextLineHeightWithSpacing();
    static const char *press_tooltip[3] = {"Key Press\nApply value on key press",
                              "Key Down\nApply value on key down,\nrevert on key up",
                              "Repeat\nMaintain key down to repeat and iterate" };
    static std::vector< std::pair<int,int> > speed_icon = { {ICON_VI_SPEED_FASTEST}, {ICON_VI_SPEED_FAST}, {ICON_VI_SPEED_SMOOTH}, {ICON_VI_SPEED_SLOW}, {ICON_VI_SPEED_SLOWEST} };
    static std::vector< std::string > speed_tooltip = { "Fastest\n0 ms", "Fast\n60 ms", "Smooth\n120 ms", "Slow\n240 ms", "Slowest\n500 ms" };
    static std::vector< float > speed_values = { 0.f, 60.f, 120.f, 240.f, 500.f };

    switch ( callback->type() ) {
    case SourceCallback::CALLBACK_ALPHA:
    {
        SetAlpha *edited = static_cast<SetAlpha*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        ClosestIndex d = std::for_each(speed_values.begin(), speed_values.end(), ClosestIndex(edited->duration()));
        int speed_index = d.index;
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGuiToolkit::IconMultistate(speed_icon, &speed_index, speed_tooltip ))
            edited->setDuration(speed_values[speed_index]);

        float val = edited->value();
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        ImGui::SetNextItemWidth(right_align);
        if (ImGui::SliderFloat("##CALLBACK_ALPHA", &val, -1.f, 1.f, "%.2f"))
            edited->setValue(val);

        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Alpha value to set if the source is\nvisible (1.0), transparent (0.0),\nor innactive (-1.0)", ICON_VI_ALPHA);
    }
        break;
    case SourceCallback::CALLBACK_LOOM:
    {
        ImGuiToolkit::Indication(press_tooltip[2], ICON_VI_KEY_REPEAT);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        Loom *edited = static_cast<Loom*>(callback);
        float val = edited->value();
        ImGui::SetNextItemWidth(right_align);
        if (ImGui::SliderFloat("##CALLBACK_LOOM", &val, -1.f, 1.f, "%.2f", 2.f))
            edited->setValue(val);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Increment alpha to make the source more visible (>0) or more transparent (<0)", ICON_VI_ALPHA_INCREMENT);
    }
        break;
    case SourceCallback::CALLBACK_GEOMETRY:
    {
        SetGeometry *edited = static_cast<SetGeometry*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        ClosestIndex d = std::for_each(speed_values.begin(), speed_values.end(), ClosestIndex(edited->duration()));
        int speed_index = d.index;
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGuiToolkit::IconMultistate(speed_icon, &speed_index, speed_tooltip ))
            edited->setDuration(speed_values[speed_index]);

        if (std::holds_alternative<target::Source>(target) || std::holds_alternative<target::Batch>(target)) {
            SourceList sl = targetSources(target, Mixer::manager().session());
            // 1. Case of target as a Source
            if (std::holds_alternative<target::Source>(target)) {
                // Button to capture the source current geometry
                ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
                if (ImGui::Button("Capture", ImVec2(right_align, 0)) && !sl.empty()) {
                    edited->setTarget( sl.front()->group(View::GEOMETRY) );
                }
            }
            // 2. Case of target as a batch
            else {
                // Combo box to set which source to capture
                if (ImGui::BeginCombo("##ComboSelectGeometryCapture", "Capture") )
                {
                    for (Source *s : sl) {
                        std::string label = std::string(s->initials()) + " - " + s->name();
                        // C to capture the source current geometry
                        if (ImGui::Selectable( label.c_str() )) {
                            edited->setTarget( s->group(View::GEOMETRY) );
                        }
                    }
                    ImGui::EndCombo();
                }
            }

            ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
            testButton(edited, target, "Capture source geometry to restore it later (position, scale and rotation).", ICON_VI_TRANSFORM_RESET);
        }
        else {

            ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
            ImGui::TextDisabled("Invalid");
        }
    }
        break;

    case SourceCallback::CALLBACK_GRAB:
    {
        ImGuiToolkit::Indication(press_tooltip[2], ICON_VI_KEY_REPEAT);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        Grab *edited = static_cast<Grab*>(callback);
        float val[2] = {edited->value().x, edited->value().y};
        ImGui::SetNextItemWidth(right_align);
        if (ImGui::SliderFloat2("##CALLBACK_GRAB", val, -2.f, 2.f, "%.2f"))
            edited->setValue( glm::vec2(val[0], val[1]));
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Increment vector (x,y) to move the source horizontally and vertically.", ICON_VI_POSITION_RESET);
    }
        break;

    case SourceCallback::CALLBACK_RESIZE:
    {
        ImGuiToolkit::Indication(press_tooltip[2], ICON_VI_KEY_REPEAT);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        Resize *edited = static_cast<Resize*>(callback);
        float val[2] = {edited->value().x, edited->value().y};
        ImGui::SetNextItemWidth(right_align);
        if (ImGui::SliderFloat2("##CALLBACK_RESIZE", val, -2.f, 2.f, "%.2f"))
            edited->setValue( glm::vec2(val[0], val[1]));
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Increment vector (x,y) to scale the source horizontally and vertically.", ICON_VI_SCALE_INCREMENT);

    }
        break;

    case SourceCallback::CALLBACK_TURN:
    {
        ImGuiToolkit::Indication(press_tooltip[2], ICON_VI_KEY_REPEAT);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        Turn *edited = static_cast<Turn*>(callback);
        float val = edited->value();
        ImGui::SetNextItemWidth(right_align);
        if ( ImGui::SliderAngle("##CALLBACK_TURN", &val, -180.f, 180.f) )
            edited->setValue(val );

        ImGui::SameLine(0, IMGUI_SAME_LINE / 3);
        testButton(edited, target, "Rotation speed (\u00B0/s) to turn the source clockwise (>0) or counterclockwise (<0)", ICON_VI_ANGLE);
    }
        break;

    case SourceCallback::CALLBACK_DEPTH:
    {
        SetDepth *edited = static_cast<SetDepth*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        ClosestIndex d = std::for_each(speed_values.begin(), speed_values.end(), ClosestIndex(edited->duration()));
        int speed_index = d.index;
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGuiToolkit::IconMultistate(speed_icon, &speed_index, speed_tooltip ))
            edited->setDuration(speed_values[speed_index]);

        float val = edited->value();
        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::SliderFloat("##CALLBACK_DEPTH", &val, 11.9f, 0.1f, "%.1f"))
            edited->setValue(val);

        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Depth value to place the source front (12) or back (0) in the scene.", ICON_VI_LAYERS_CENTRAL);
    }
        break;

    case SourceCallback::CALLBACK_PLAY:
    {
        Play *edited = static_cast<Play*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);

        int val = edited->value() ? 1 : 0;
        ImGui::SetNextItemWidth(right_align);
        if (ImGui::SliderInt("##CALLBACK_PLAY", &val, 0, 1, "Pause  |   Play "))
            edited->setValue(val>0);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        std::string tip = "Play or pause the source.";
        if (Automaton *a = targetKinetic(target, Mixer::manager().session()))
            tip = a->loop() ? "Play or pause the kinetic."
                            : "Play the single cycle of the kinetic\n(again from the start if playing).";
        testButton(edited, target, tip, ICON_VI_PLAY);
    }
        break;

    case SourceCallback::CALLBACK_DISABLE:
    {
        Disable *edited = static_cast<Disable*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);

        int val = edited->value() ? 1 : 0;
        ImGui::SetNextItemWidth(right_align);
        if (ImGui::SliderInt("##CALLBACK_DISABLE", &val, 0, 1, "Enable | Disable"))
            edited->setValue(val>0);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Disable or enable the kinetic.", ICON_VI_BANNED);
    }
        break;

    case SourceCallback::CALLBACK_REPLAY:
    {
        ImGuiToolkit::Indication(press_tooltip[0], ICON_VI_KEY_PRESS);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        ImGuiToolkit::ButtonDisabled( "Restart", ImVec2(right_align, 0) );
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        std::string tip = "Restart the cycle of the kinetic at the next beat,\nor play again a single cycle.";
        if (Automaton *a = targetKinetic(target, Mixer::manager().session()))
            tip = a->loop() ? ( Mixer::manager().session()->automatons()->phaseLock()
                                ? "Restart the cycle of the kinetic\nat the next start of its cycle (phase locked)."
                                : "Restart the cycle of the kinetic at the next beat." )
                            : a->sync() ? "Play the single cycle of the kinetic\nfrom the start, at the next beat."
                                        : "Play the single cycle of the kinetic\nfrom the start, now.";
        testButton(callback, target, tip, ICON_VI_RESTART);
    }
        break;

    case SourceCallback::CALLBACK_PLAYSPEED:
    {
        PlaySpeed *edited = static_cast<PlaySpeed*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        ClosestIndex d = std::for_each(speed_values.begin(), speed_values.end(), ClosestIndex(edited->duration()));
        int speed_index = d.index;
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGuiToolkit::IconMultistate(speed_icon, &speed_index, speed_tooltip ))
            edited->setDuration(speed_values[speed_index]);

        float val = edited->value();
        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::SliderFloat("##CALLBACK_PLAYSPEED", &val, -10.f, 10.f, UNICODE_MULTIPLY " %.2f"))
            edited->setValue(val);

        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Factor to multiply the playback speed of a video source.", ICON_VI_DURATION_FASTER_SLOWER);
    }
        break;

    case SourceCallback::CALLBACK_PLAYFFWD:
    {
        PlayFastForward *edited = static_cast<PlayFastForward*>(callback);

        ImGuiToolkit::Indication(press_tooltip[2], ICON_VI_KEY_REPEAT);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);

        int val = (int) edited->value();
        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::SliderInt("##CALLBACK_PLAYFFWD", &val, 30, 1000, "%d ms"))
            edited->setValue( MAX(1, val) );

        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Step increment (in miliseconds) to jump fast-forward in a video source.", ICON_VI_SEEK_STEP);
    }
        break;

    case SourceCallback::CALLBACK_SEEK:
    {
        Seek *edited = static_cast<Seek*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        // Text input field for MM:SS:MS seek target time
        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);

        guint64 duration = GST_SECOND * 1000;
        if (std::holds_alternative<target::Source>(target)) {
            SourceList sl = targetSources(target, Mixer::manager().session());
            MediaSource *ms = sl.empty() ? nullptr : dynamic_cast<MediaSource*>(sl.front());
            if (ms)
                duration = ms->mediaplayer()->timeline()->duration();
        }

        static bool valid = false;
        guint64 target_time = edited->value();
        if ( ImGuiToolkit::InputTime("##CALLBACK_SEEK", &target_time, duration, &valid) ){
            if (valid)
                edited->setValue( target_time );
        }

        ImGui::SameLine(0, IMGUI_SAME_LINE / 3);
        testButton(edited, target, "Target time (HH:MM:SS.MS) to set where to jump to in a video source.", ICON_VI_TIME_TARGET);
    }
        break;

    case SourceCallback::CALLBACK_FLAG:
    {
        Flag *edited = static_cast<Flag*>(callback);

        ImGuiToolkit::Indication(press_tooltip[0], ICON_VI_KEY_PRESS);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);

        int max = -1;
        if (std::holds_alternative<target::Source>(target)) {
            SourceList sl = targetSources(target, Mixer::manager().session());
            MediaSource *ms = sl.empty() ? nullptr : dynamic_cast<MediaSource*>(sl.front());
            if (ms)
                max = ms->mediaplayer()->timeline()->numFlags() - 1;
        }
        int val = MIN( (int) edited->value(), max);

        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::SliderInt("##CALLBACK_PLAY_FLAG", &val, -1, max, val < 0 ?  ICON_FA_FLAG " Next" : ICON_FA_FLAG " %d"))
            edited->setValue(val );

        ImGui::SameLine(0, IMGUI_SAME_LINE / 3);
        testButton(edited, target, "Flag to jump to in a video source.", ICON_VI_FLAG_BOOKMARK);

    }
        break;

    case SourceCallback::CALLBACK_BRIGHTNESS:
    {
        SetBrightness *edited = static_cast<SetBrightness*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        ClosestIndex d = std::for_each(speed_values.begin(), speed_values.end(), ClosestIndex(edited->duration()));
        int speed_index = d.index;
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGuiToolkit::IconMultistate(speed_icon, &speed_index, speed_tooltip ))
            edited->setDuration(speed_values[speed_index]);

        float val = edited->value();
        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::SliderFloat("##CALLBACK_BRIGHTNESS", &val, -1.f, 1.f))
            edited->setValue(val);

        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Brightness for color correction.", ICON_VI_BRIGHTNESS);
    }
        break;

    case SourceCallback::CALLBACK_CONTRAST:
    {
        SetContrast *edited = static_cast<SetContrast*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        ClosestIndex d = std::for_each(speed_values.begin(), speed_values.end(), ClosestIndex(edited->duration()));
        int speed_index = d.index;
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGuiToolkit::IconMultistate(speed_icon, &speed_index, speed_tooltip ))
            edited->setDuration(speed_values[speed_index]);

        float val = edited->value();
        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::SliderFloat("##CALLBACK_CONTRAST", &val, -1.f, 1.f))
            edited->setValue(val);

        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Contrast for color correction.", ICON_VI_CONTRAST);
    }
        break;

    case SourceCallback::CALLBACK_SATURATION:
    {
        SetSaturation *edited = static_cast<SetSaturation*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        ClosestIndex d = std::for_each(speed_values.begin(), speed_values.end(), ClosestIndex(edited->duration()));
        int speed_index = d.index;
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGuiToolkit::IconMultistate(speed_icon, &speed_index, speed_tooltip ))
            edited->setDuration(speed_values[speed_index]);

        float val = edited->value();
        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::SliderFloat("##CALLBACK_SATURATION", &val, -1.f, 1.f))
            edited->setValue(val);

        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Saturation for color correction.", ICON_VI_COLOR_SATURATION);
    }
        break;

    case SourceCallback::CALLBACK_HUE:
    {
        SetHue *edited = static_cast<SetHue*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        ClosestIndex d = std::for_each(speed_values.begin(), speed_values.end(), ClosestIndex(edited->duration()));
        int speed_index = d.index;
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGuiToolkit::IconMultistate(speed_icon, &speed_index, speed_tooltip ))
            edited->setDuration(speed_values[speed_index]);

        float val = edited->value();
        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::SliderFloat("##CALLBACK_HUE", &val, 0.f, 1.f))
            edited->setValue(val);

        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Hue shift for color correction.", ICON_VI_COLOR_HUE);
    }
        break;

    case SourceCallback::CALLBACK_THRESHOLD:
    {
        SetThreshold *edited = static_cast<SetThreshold*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        ClosestIndex d = std::for_each(speed_values.begin(), speed_values.end(), ClosestIndex(edited->duration()));
        int speed_index = d.index;
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGuiToolkit::IconMultistate(speed_icon, &speed_index, speed_tooltip ))
            edited->setDuration(speed_values[speed_index]);

        float val = edited->value();
        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::SliderFloat("##CALLBACK_THRESHOLD", &val, 0.0, 1.0, val < 0.001 ? "None" : "%.2f"))
            edited->setValue(val);

        ImGui::SameLine(0, IMGUI_SAME_LINE / 3);
        testButton(edited, target, "Threshold for color correction.", ICON_VI_COLOR_THRESHOLD);
    }
        break;

    case SourceCallback::CALLBACK_GAMMA:
    {
        SetGamma *edited = static_cast<SetGamma*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);

        ClosestIndex d = std::for_each(speed_values.begin(), speed_values.end(), ClosestIndex(edited->duration()));
        int speed_index = d.index;
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGuiToolkit::IconMultistate(speed_icon, &speed_index, speed_tooltip ))
            edited->setDuration(speed_values[speed_index]);

        glm::vec4 val = edited->value();
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::ColorEdit3("##CALLBACK_GAMMA Color", glm::value_ptr(val), ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel) )
            edited->setValue(val);
        ImGui::SetNextItemWidth(right_align);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        if (ImGui::SliderFloat("##CALLBACK_GAMMA Gamma", &val.w, 0.5f, 10.f, "%.2f", 2.f) )
            edited->setValue(val);

        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Set Gamma color correction.", ICON_VI_COLOR_GAMMA);
    }
        break;

    case SourceCallback::CALLBACK_INVERT:
    {
        SetInvert *edited = static_cast<SetInvert*>(callback);

        bool bd = edited->bidirectional();
        if ( ImGuiToolkit::IconToggle(ICON_VI_KEY_PRESS, ICON_VI_KEY_DOWN, &bd, press_tooltip ) )
            edited->setBidirectional(bd);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);

        int val = (int) edited->value();
        ImGui::SetNextItemWidth(right_align);
        if (ImGui::Combo("##CALLBACK_INVERT", &val, "None\0Color RGB\0Luminance\0"))
            edited->setValue( (float) val);
        ImGui::SameLine(0, IMGUI_SAME_LINE / 2);
        testButton(edited, target, "Invert mode for color correction.", ICON_VI_COLOR_INVERT);
    }
        break;

    default:
        break;
    }
}


static std::string valueToString(float v)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << v;
    return oss.str();
}

static std::string valueToString(const glm::vec2 &v)
{
    return valueToString(v.x) + ", " + valueToString(v.y);
}

std::string callbackValueString(SourceCallback *callback)
{
    if (callback == nullptr)
        return std::string("0");

    switch (callback->type()) {

        // float value
        case SourceCallback::CALLBACK_ALPHA:
            return valueToString( static_cast<SetAlpha*>(callback)->value() );

        case SourceCallback::CALLBACK_LOOM:
            return valueToString( static_cast<Loom*>(callback)->value() );

        case SourceCallback::CALLBACK_TURN:
            return valueToString( static_cast<Turn*>(callback)->value() );

        case SourceCallback::CALLBACK_DEPTH:
            return valueToString( static_cast<SetDepth*>(callback)->value() );

        // float value, inherited from ValueSourceCallback
        case SourceCallback::CALLBACK_PLAYSPEED:
            return UNICODE_MULTIPLY " " + valueToString( static_cast<PlaySpeed*>(callback)->value() );

        case SourceCallback::CALLBACK_BRIGHTNESS:
        case SourceCallback::CALLBACK_CONTRAST:
        case SourceCallback::CALLBACK_SATURATION:
        case SourceCallback::CALLBACK_HUE:
        case SourceCallback::CALLBACK_THRESHOLD:
            return valueToString( static_cast<ValueSourceCallback*>(callback)->value() );

        // two float values
        case SourceCallback::CALLBACK_GRAB:
            return valueToString( static_cast<Grab*>(callback)->value() );

        case SourceCallback::CALLBACK_RESIZE:
            return valueToString( static_cast<Resize*>(callback)->value() );

        // boolean value
        case SourceCallback::CALLBACK_PLAY:
            return static_cast<Play*>(callback)->value() ? "Play" : "Pause";

        case SourceCallback::CALLBACK_DISABLE:
            return static_cast<Disable*>(callback)->value() ? "Disable" : "Enable";

        // integer value, in milliseconds
        case SourceCallback::CALLBACK_PLAYFFWD:
            return std::to_string( static_cast<PlayFastForward*>(callback)->value() ) + " ms";

        // time value, displayed as HH:MM:SS.MS
        case SourceCallback::CALLBACK_SEEK:
            return GstToolkit::time_to_string( static_cast<Seek*>(callback)->value(),
                                               GstToolkit::TIME_STRING_MINIMAL );

        // index of a flag, negative meaning the next one
        case SourceCallback::CALLBACK_FLAG:
        {
            const int f = static_cast<Flag*>(callback)->value();
            return f < 0 ? std::string("Next") : std::to_string(f);
        }

        // color and gamma value
        case SourceCallback::CALLBACK_GAMMA:
        {
            const glm::vec4 g = static_cast<SetGamma*>(callback)->value();
            return valueToString(g.w) + " (" + valueToString(g.r) + ", "
                    + valueToString(g.g) + ", " + valueToString(g.b) + ")";
        }

        // mode of inversion, as listed in the combo of SliderParametersCallback
        case SourceCallback::CALLBACK_INVERT:
        {
            static const char *invert_names[3] = { "None", "Color RGB", "Luminance" };
            const int i = (int) static_cast<SetInvert*>(callback)->value();
            return std::string( i > -1 && i < 3 ? invert_names[i] : "None" );
        }

        // geometry has no single value: give the captured transform
        case SourceCallback::CALLBACK_GEOMETRY:
        {
            Group g;
            static_cast<SetGeometry*>(callback)->getTarget(&g);
            return valueToString( glm::vec2(g.translation_) ) + " "
                    + UNICODE_MULTIPLY " " + valueToString( glm::vec2(g.scale_) );
        }

        default:
            break;
    }

    return std::string("0");
}

std::list< std::pair<int, int> > callbackIcons(SourceCallback *callback)
{
    std::list< std::pair<int, int> >  icons;

    std::pair <int, int> bidirectional_icon;
    if (callback->bidirectional())
        bidirectional_icon = {ICON_VI_KEY_DOWN};
    else
        bidirectional_icon = {ICON_VI_KEY_PRESS} ;

    float d = -1.f;
    switch(callback->type()) {

        // key press or key down, and a duration to reach the value
        case SourceCallback::CALLBACK_ALPHA:
            icons.push_back( bidirectional_icon );
            d= static_cast<SetAlpha*>(callback)->duration();
            break;
        case SourceCallback::CALLBACK_GEOMETRY:
            icons.push_back( bidirectional_icon );
            d = static_cast<SetGeometry*>(callback)->duration();
            break;
        case SourceCallback::CALLBACK_DEPTH:
            icons.push_back( bidirectional_icon );
            d = static_cast<SetDepth*>(callback)->duration();
            break;
        case SourceCallback::CALLBACK_PLAYSPEED:
        case SourceCallback::CALLBACK_BRIGHTNESS:
        case SourceCallback::CALLBACK_CONTRAST:
        case SourceCallback::CALLBACK_SATURATION:
        case SourceCallback::CALLBACK_HUE:
        case SourceCallback::CALLBACK_THRESHOLD:
            icons.push_back( bidirectional_icon );
            d = static_cast<ValueSourceCallback*>(callback)->duration();
            break;
        case SourceCallback::CALLBACK_GAMMA:
            icons.push_back( bidirectional_icon );
            d = static_cast<SetGamma*>(callback)->duration();
            break;

        // key press or key down, applied immediately
        case SourceCallback::CALLBACK_PLAY:
        case SourceCallback::CALLBACK_DISABLE:
        case SourceCallback::CALLBACK_SEEK:
        case SourceCallback::CALLBACK_INVERT:
            icons.push_back( bidirectional_icon );
            break;

        // maintain the key down to repeat and iterate
        case SourceCallback::CALLBACK_LOOM:
        case SourceCallback::CALLBACK_GRAB:
        case SourceCallback::CALLBACK_RESIZE:
        case SourceCallback::CALLBACK_TURN:
        case SourceCallback::CALLBACK_PLAYFFWD:
            icons.push_back( {ICON_VI_KEY_REPEAT } );
            break;

        // key press only
        case SourceCallback::CALLBACK_FLAG:
        case SourceCallback::CALLBACK_REPLAY:
            icons.push_back( {ICON_VI_KEY_PRESS } );
            break;

        default:
            break;
    }

    if (d > 240.f)
        icons.push_back( {ICON_VI_SPEED_SLOWEST} );
    else if (d > 120.f)
        icons.push_back( {ICON_VI_SPEED_SLOW} );
    else if (d > 60.f)
        icons.push_back( {ICON_VI_SPEED_SMOOTH} );
    else if (d > 0.f)
        icons.push_back( {ICON_VI_SPEED_FAST} );
    else if (d > -1.f)
        icons.push_back( {ICON_VI_SPEED_FASTEST} );

    return icons;
}

#define MENU_ALL_INPUTS "All active inputs"

///
/// True if at least one input is mapped in the session, or in a session nested in it
///
static bool anyInputAssigned(Session *S)
{
    if (!S->inputCallbacks()->empty())
        return true;
    for (uint i = INPUT_KEYBOARD_FIRST; i <= INPUT_GAMEPAD_2_LAST; ++i) {
        if (S->inputCallbacks()->assignedNested(i))
            return true;
    }
    return false;
}

///
/// Mode of the input mapping interface showing an input (index in input_mode)
///
static uint64_t inputMode(uint id)
{
    if (id >= INPUT_NUMPAD_FIRST && id <= INPUT_NUMPAD_LAST)
        return 1;
    if (id >= INPUT_OSCTRIGGER_FIRST && id <= INPUT_OSCTRIGGER_LAST)
        return 2;
    if (id >= INPUT_GAMEPAD_1_FIRST && id <= INPUT_GAMEPAD_1_LAST)
        return 3;
    if (id >= INPUT_TIMER_FIRST && id <= INPUT_TIMER_LAST)
        return 4;
    if (id >= INPUT_GAMEPAD_2_FIRST && id <= INPUT_GAMEPAD_2_LAST)
        return 5;
    return 0;
}

///
/// Label of an input with the icon of its device, e.g. keyboard icon + 'Key A'
///
static std::string inputDisplayLabel(uint id)
{
    std::string label = Control::inputLabel(id);

    if (id >= INPUT_KEYBOARD_FIRST && id <= INPUT_KEYBOARD_LAST)
        label = ICON_FA_KEYBOARD "  Key " + label;
    else if (id >= INPUT_NUMPAD_FIRST && id <= INPUT_NUMPAD_LAST)
        label = ICON_FA_CALCULATOR "  Key " + label;
    else if (id >= INPUT_GAMEPAD_1_FIRST && id <= INPUT_GAMEPAD_1_LAST)
        label = ICON_FA_GAMEPAD " 1  " + label;
    else if (id >= INPUT_GAMEPAD_2_FIRST && id <= INPUT_GAMEPAD_2_LAST)
        label = ICON_FA_GAMEPAD " 2  " + label;
    else if (id >= INPUT_OSCTRIGGER_FIRST && id <= INPUT_OSCTRIGGER_LAST)
        label = ICON_FA_NETWORK_WIRED "  " + label;
    else if (id >= INPUT_TIMER_FIRST && id <= INPUT_TIMER_LAST)
        label = ICON_FA_CLOCK "  " + label;

    return label;
}

void InputMappingWindow::Render()
{
    const ImGuiContext& g = *GImGui;
    const ImVec2 keyItemSpacing = ImVec2(g.FontSize * 0.2f, g.FontSize * 0.2f);
    const ImVec2 keyLetterIconSize = ImVec2(g.FontSize * 1.9f, g.FontSize * 1.9f);
    const ImVec2 keyLetterItemSize = keyLetterIconSize + keyItemSpacing;
    const ImVec2 keyNumpadIconSize = ImVec2(g.FontSize * 2.4f, g.FontSize * 2.4f);
    const ImVec2 keyNumpadItemSize = keyNumpadIconSize + keyItemSpacing;
    const float  fixed_height = keyLetterItemSize.y * 5.f + g.Style.WindowBorderSize + g.FontSize + g.Style.FramePadding.y * 2.0f + keyItemSpacing.y;
    const float  inputarea_width = keyLetterItemSize.x * 5.f;

    ImGui::SetNextWindowPos(ImVec2(510, 710), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(1000, fixed_height), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(900, fixed_height), ImVec2(FLT_MAX, fixed_height));

    if ( !ImGui::Begin(name_, &Settings::application.widget.inputs,
                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoTitleBar |  ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoNavInputs ))
    {
        ImGui::End();
        return;
    }

    // short variable to refer to session
    Session *S = Mixer::manager().session();

    // list of all inputs is possible only if some inputs are mapped
    const bool any_input_assigned = anyInputAssigned(S);
    if (!any_input_assigned)
        show_all_inputs_ = false;

    // menu (no title bar)
    if (ImGui::BeginMenuBar())
    {
        // Close and widget menu
        if (ImGuiToolkit::IconButton(ICON_VI_CLOSE_WIDGET))
            Settings::application.widget.inputs = false;
        if (ImGui::BeginMenu(IMGUI_TITLE_INPUT_MAPPING))
        {
            // Disable
            ImGui::MenuItem( ICON_FA_BAN "  Disable", nullptr, &Settings::application.mapping.disabled);

            // Clear all
            if ( ImGui::MenuItem( ICON_FA_BACKSPACE " Clear all" ) )
                S->inputCallbacks()->clear();

            // output manager menu
            ImGui::Separator();
            bool pinned = Settings::application.widget.inputs_view == Settings::application.current_view;
            std::string menutext = std::string( ICON_FA_MAP_PIN "    Stick to ") + Settings::application.views[Settings::application.current_view].name + " view";
            if ( ImGui::MenuItem( menutext.c_str(), nullptr, &pinned) ){
                if (pinned)
                    Settings::application.widget.inputs_view = Settings::application.current_view;
                else
                    Settings::application.widget.inputs_view = -1;
            }
            if ( ImGui::MenuItem( MENU_CLOSE, SHORTCUT_INPUTS) )
                Settings::application.widget.inputs = false;

            ImGui::EndMenu();
        }

        // Selection of the keyboard mode
        const char *mode_label = show_all_inputs_ ? MENU_ALL_INPUTS
                                                  : input_mode[Settings::application.mapping.mode].c_str();
        if (ImGui::BeginMenu( mode_label ))
        {
            // list modes with Gamepad 2 (mode 5) after Gamepad 1 (mode 3)
            static const std::array< size_t, 6 > menu_order = { 0, 1, 3, 5, 4, 2 };
            for (size_t i : menu_order) {
                if (ImGui::MenuItem(input_mode[i].c_str())) {
                    if (!show_all_inputs_)
                        current_input_for_mode[Settings::application.mapping.mode] = current_input_;
                    Settings::application.mapping.mode = i;
                    current_input_ = current_input_for_mode[i];
                    show_all_inputs_ = false;
                }
            }
            // list all inputs mapped in the session
            ImGui::Separator();
            if (ImGui::MenuItem(MENU_ALL_INPUTS, nullptr, show_all_inputs_, any_input_assigned)) {
                if (!show_all_inputs_)
                    current_input_for_mode[Settings::application.mapping.mode] = current_input_;
                show_all_inputs_ = true;
            }
            ImGui::EndMenu();
        }

        // Options for current key
        const std::string key = (current_input_ <= INPUT_NUMPAD_LAST) ? "  Key " : "  ";
        const std::string keymenu = ICON_FA_ARROW_RIGHT + key + Control::manager().inputLabel(current_input_);
        if (!show_all_inputs_ && ImGui::BeginMenu(keymenu.c_str()) )
        {
            if ( ImGui::MenuItem(ICON_FA_TIMES "  Reset", NULL, false, S->inputCallbacks()->assigned(current_input_) ) )
                // remove all source callback of this input
                S->inputCallbacks()->removeAll(current_input_);

            if (ImGuiToolkit::BeginMenuIcon(ICON_VI_METRONOME, "Metronome",
                                 S->inputCallbacks()->assigned(current_input_) && Settings::application.mapping.mode != 4 ))
            {
                Metronome::Synchronicity sync = S->inputCallbacks()->synchrony(current_input_);
                bool active = sync == Metronome::SYNC_NONE;
                if (ImGuiToolkit::MenuItemIcon(ICON_VI_SYNC_NONE, " Not synchronized", NULL, active )){
                    S->inputCallbacks()->setSynchrony(current_input_, Metronome::SYNC_NONE);
                }
                active = sync == Metronome::SYNC_BEAT;
                if (ImGuiToolkit::MenuItemIcon(ICON_VI_SYNC_BEAT, " Sync to beat", NULL, active )){
                    S->inputCallbacks()->setSynchrony(current_input_, Metronome::SYNC_BEAT);
                }
                active = sync == Metronome::SYNC_PHASE;
                if (ImGuiToolkit::MenuItemIcon(ICON_VI_SYNC_PHASE, " Sync to phase", NULL, active )){
                    S->inputCallbacks()->setSynchrony(current_input_, Metronome::SYNC_PHASE);
                }
                ImGui::EndMenu();
            }

            std::list<uint> models = S->inputCallbacks()->assignedInputs();
            if (models.empty())
                ImGui::TextDisabled(ICON_FA_COPY "  Copy from");
            else {
                if (ImGui::BeginMenu(ICON_FA_COPY "  Copy from", models.size() > 0) )
                {
                    for (auto m = models.cbegin(); m != models.cend(); ++m) {
                        if ( *m != current_input_ )   {
                            if ( ImGui::MenuItem( Control::inputLabel( *m ).c_str() ) ){
                                S->inputCallbacks()->copy( *m, current_input_);
                            }
                        }
                    }
                    ImGui::EndMenu();
                }
            }
            ImGui::EndMenu();
        }
        ImGui::EndMenuBar();
    }

    // current window draw parameters
    const ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImDrawList* draw_list = window->DrawList;
    ImVec2 frame_top = ImGui::GetCursorScreenPos();

    // list of all inputs replaces the mode-specific interface
    if (show_all_inputs_) {
        RenderAllInputs(S);
        ImGui::End();
        return;
    }

    // change mode if an input is pressed (except timers)
    for (uint k = INPUT_KEYBOARD_FIRST; k <= INPUT_GAMEPAD_2_LAST; ++k) {
        if (inputMode(k) != 4 && Control::manager().inputActive(k))
            Settings::application.mapping.mode = inputMode(k);
    }

    //
    // KEYBOARD
    //
    if ( Settings::application.mapping.mode == 0 ) {

        // Draw table of letter keys [A] to [Y]
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);
        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.50f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, keyItemSpacing);
        ImVec4 color = ImGui::GetStyle().Colors[ImGuiCol_Header];
        color.w /= Settings::application.mapping.disabled ? 2.f : 0.9f;
        ImGui::PushStyleColor(ImGuiCol_Header, color);
        color = ImGui::GetStyle().Colors[ImGuiCol_Text];
        color.w /= Settings::application.mapping.disabled ? 2.f : 1.0f;
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetColorU32(ImGuiCol_Header, 0.4f));

        for (uint ik = INPUT_KEYBOARD_FIRST; ik <= INPUT_KEYBOARD_LAST; ++ik){
            int i = ik - INPUT_KEYBOARD_FIRST;
            // draw overlay on active keys
            if ( Control::manager().inputActive(ik) ) {
                ImVec2 pos = frame_top + keyLetterItemSize * ImVec2(
                    static_cast<float>(i % 5),
                    floor(i / 5)
                );
                draw_list->AddRectFilled(pos, pos + keyLetterIconSize, ImGui::GetColorU32(ImGuiCol_Border), 6.f);
                // set current
                current_input_ = ik;
            }
            // draw key button
            ImGui::PushID(ik);
            if (ImGui::Selectable(Control::manager().inputLabel(ik).c_str(), S->inputCallbacks()->assignedAnywhere(ik), 0, keyLetterIconSize)) {
                current_input_ = ik;
                // TODO SET VAR current input assigned??
            }
            ImGui::PopID();

            // if user clics and drags an assigned key icon...
            if (S->inputCallbacks()->assigned(ik) && ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                ImGui::SetDragDropPayload("DND_KEYBOARD", &ik, sizeof(uint));
                ImGui::Text( ICON_FA_HAND_POINT_RIGHT " %s ", Control::manager().inputLabel(ik).c_str());
                ImGui::EndDragDropSource();
            }
            // ...and drops it onto another key icon
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("DND_KEYBOARD")) {
                    if ( payload->DataSize == sizeof(uint) ) {
                        // drop means change key of input callbacks
                        uint previous_input_key = *(const int*)payload->Data;
                        // swap
                        S->inputCallbacks()->swap(previous_input_key, ik);
                        // switch to this key
                        current_input_ = ik;
                    }
                }
                ImGui::EndDragDropTarget();
            }

            // 5 elements in a row
            if ((i % 5) < 4) ImGui::SameLine();

            // Draw frame
            ImVec2 pos = frame_top + keyLetterItemSize * ImVec2(
                static_cast<float>(i % 5),
                floor(i / 5)
            );
            if (ik == current_input_)
                draw_list->AddRect(pos, pos + keyLetterIconSize, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 3.f);
            else
                draw_list->AddRect(pos, pos + keyLetterIconSize, ImGui::GetColorU32(ImGuiCol_Button), 6.f, ImDrawCornerFlags_All, 0.1f);

        }
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        ImGui::PopFont();

    }
    //
    // NUMPAD
    //
    else if ( Settings::application.mapping.mode == 1 ) {

        // custom layout of numerical keypad
        std::vector<uint> numpad_inputs = { INPUT_NUMPAD_FIRST+7, INPUT_NUMPAD_FIRST+8, INPUT_NUMPAD_FIRST+9, INPUT_NUMPAD_FIRST+11,
                                            INPUT_NUMPAD_FIRST+4, INPUT_NUMPAD_FIRST+5, INPUT_NUMPAD_FIRST+6, INPUT_NUMPAD_FIRST+12,
                                            INPUT_NUMPAD_FIRST+1, INPUT_NUMPAD_FIRST+2, INPUT_NUMPAD_FIRST+3, INPUT_NUMPAD_FIRST+13,
                                            INPUT_NUMPAD_FIRST+0, INPUT_NUMPAD_FIRST+10, INPUT_NUMPAD_FIRST+14 };

        // Draw table of keypad keys
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);
        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.50f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, keyItemSpacing);
        ImVec4 color = ImGui::GetStyle().Colors[ImGuiCol_Header];
        color.w /= Settings::application.mapping.disabled ? 2.f : 0.9f;
        ImGui::PushStyleColor(ImGuiCol_Header, color);
        color = ImGui::GetStyle().Colors[ImGuiCol_Text];
        color.w /= Settings::application.mapping.disabled ? 2.f : 1.0f;
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetColorU32(ImGuiCol_Header, 0.4f));

        for (size_t p = 0; p < numpad_inputs.size(); ++p){
            uint ik = numpad_inputs[p];
            ImVec2 iconsize = p == 12 ? keyNumpadIconSize + ImVec2(keyNumpadIconSize.x+ g.Style.ItemSpacing.x, 0.f) : keyNumpadIconSize;
            ImVec2 itemsize = p == 12 ? keyNumpadItemSize + ImVec2(keyNumpadItemSize.x+ g.Style.ItemSpacing.x, 0.f) : keyNumpadItemSize;
            // draw overlay on active keys
            if ( Control::manager().inputActive(ik) ) {
                ImVec2 pos = frame_top + itemsize * ImVec2( static_cast<float>(p % 4), floor(p / 4) );
                pos += p > 12 ? ImVec2(keyNumpadIconSize.x+ g.Style.ItemSpacing.x, 0.f) : ImVec2(0,0);
                draw_list->AddRectFilled(pos, pos + iconsize, ImGui::GetColorU32(ImGuiCol_Border), 6.f);
                // set current
                current_input_ = ik;
            }
            // draw key button
            ImGui::PushID(ik);
            if (ImGui::Selectable(Control::manager().inputLabel(ik).c_str(), S->inputCallbacks()->assignedAnywhere(ik), 0, iconsize)) {
                current_input_ = ik;
            }
            ImGui::PopID();
            // if user clics and drags an assigned key icon...
            if (S->inputCallbacks()->assigned(ik) && ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                ImGui::SetDragDropPayload("DND_NUMPAD", &ik, sizeof(uint));
                ImGui::Text( ICON_FA_HAND_POINT_RIGHT " %s ", Control::manager().inputLabel(ik).c_str());
                ImGui::EndDragDropSource();
            }
            // ...and drops it onto another key icon
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("DND_NUMPAD")) {
                    if ( payload->DataSize == sizeof(uint) ) {
                        // drop means change key of input callbacks
                        uint previous_input_key = *(const int*)payload->Data;
                        // swap
                        S->inputCallbacks()->swap(previous_input_key, ik);
                        // switch to this key
                        current_input_ = ik;
                    }
                }
                ImGui::EndDragDropTarget();
            }

            // 4 elements in a row
            if ((p % 4) < 3) ImGui::SameLine();

            // Draw frame
            ImVec2 pos = frame_top + itemsize * ImVec2(
                static_cast<float>(p % 4),
                floor(p / 4)
            );
            pos += p > 12 ? ImVec2(keyNumpadIconSize.x + g.Style.ItemSpacing.x, 0.f) : ImVec2(0,0);
            if (ik == current_input_)
                draw_list->AddRect(pos, pos + iconsize, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 3.f);
            else
                draw_list->AddRect(pos, pos + iconsize, ImGui::GetColorU32(ImGuiCol_Button), 6.f, ImDrawCornerFlags_All, 0.1f);

        }
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        ImGui::PopFont();

    }
    //
    // OSC TRIGGERS
    //
    else if ( Settings::application.mapping.mode == 2 ) {

        // Draw table of OSC triggers buttons
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_DEFAULT);
        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.2f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, keyItemSpacing);
        ImVec4 color = ImGui::GetStyle().Colors[ImGuiCol_Header];
        color.w /= Settings::application.mapping.disabled ? 2.f : 0.9f;
        ImGui::PushStyleColor(ImGuiCol_Header, color);
        color = ImGui::GetStyle().Colors[ImGuiCol_Text];
        color.w /= Settings::application.mapping.disabled ? 2.f : 1.0f;
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetColorU32(ImGuiCol_Header, 0.4f));

        const ImVec2 touch_bar_size = keyNumpadItemSize * ImVec2(0.65f, 0.2f);
        const ImVec2 touch_bar_pos  = keyNumpadItemSize * ImVec2(0.125f, 0.6f);

        for (uint it = INPUT_OSCTRIGGER_FIRST; it <= INPUT_OSCTRIGGER_LAST; ++it){
            size_t t = it - INPUT_OSCTRIGGER_FIRST;
            ImVec2 pos = frame_top + keyNumpadItemSize * ImVec2( static_cast<float>(t % 4), floor(t / 4) );

            // draw overlay on active keys
            if ( Control::manager().inputActive(it) ) {
                draw_list->AddRectFilled(pos, pos + keyNumpadIconSize, ImGui::GetColorU32(ImGuiCol_Border), 6.f);
                // set current
                current_input_ = it;
            }

            // draw key button
            ImGui::PushID(it);
            if (ImGui::Selectable(std::to_string(t).c_str(), S->inputCallbacks()->assignedAnywhere(it), 0, keyNumpadIconSize))
                current_input_ = it;
            ImGui::PopID();

            // if user clics and drags an assigned key icon...
            if (S->inputCallbacks()->assigned(it) && ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                ImGui::SetDragDropPayload("DND_OSCTRIGGER", &it, sizeof(uint));
                ImGui::Text( ICON_FA_HAND_POINT_RIGHT " %s ", Control::manager().inputLabel(it).c_str());
                ImGui::EndDragDropSource();
            }
            // ...and drops it onto another key icon
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("DND_OSCTRIGGER")) {
                    if ( payload->DataSize == sizeof(uint) ) {
                        // drop means change key of input callbacks
                        uint previous_input_key = *(const int*)payload->Data;
                        // swap
                        S->inputCallbacks()->swap(previous_input_key, it);
                        // switch to this key
                        current_input_ = it;
                    }
                }
                ImGui::EndDragDropTarget();
            }

            // 4 elements in a row
            if ((t % 4) < 3) ImGui::SameLine();

            // Draw frame
            if (it == current_input_)
                draw_list->AddRect(pos, pos + keyNumpadIconSize, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 3.f);
            else
                draw_list->AddRect(pos, pos + keyNumpadIconSize, ImGui::GetColorU32(ImGuiCol_Button), 6.f, ImDrawCornerFlags_All, 0.1f);

            // Draw value bar
            ImVec2 prev = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos( pos + touch_bar_pos);
            ImGui::ProgressBar(Control::manager().inputValue(it), touch_bar_size, "");
            ImGui::SetCursorScreenPos( prev );

        }

        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        ImGui::PopFont();

    }
    //
    // GAMEPAD 1 & 2
    //
    else if ( Settings::application.mapping.mode == 3 || Settings::application.mapping.mode == 5 ) {

        // inputs of the gamepad selected by the mode
        const uint first_button = Settings::application.mapping.mode == 3 ? INPUT_GAMEPAD_1_FIRST_BUTTON : INPUT_GAMEPAD_2_FIRST_BUTTON;
        const uint first_axis   = Settings::application.mapping.mode == 3 ? INPUT_GAMEPAD_1_FIRST_AXIS : INPUT_GAMEPAD_2_FIRST_AXIS;

        // custom layout of gamepad buttons
        std::vector<uint> gamepad_inputs = { first_button+11, first_button+13,
                                             first_button+6,
                                             first_button+2, first_button+3,

                                             first_button+14, first_button+12,
                                             first_button+7,
                                             first_button+0, first_button+1,

                                             first_button+4, first_button+9,
                                             first_button+8,
                                             first_button+10, first_button+5  };

        std::vector< std::string > gamepad_labels = {  ICON_FA_ARROW_UP,  ICON_FA_ARROW_DOWN,
                                                       ICON_FA_CHEVRON_CIRCLE_LEFT, "X", "Y",
                                                       ICON_FA_ARROW_LEFT, ICON_FA_ARROW_RIGHT,
                                                       ICON_FA_CHEVRON_CIRCLE_RIGHT, "A", "B",
                                                       "L1", "LT", ICON_FA_DOT_CIRCLE, "RT", "R1" };

        // Draw table of Gamepad Buttons
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);
        ImVec4 color = ImGui::GetStyle().Colors[ImGuiCol_Header];
        color.w /= Settings::application.mapping.disabled ? 2.f : 0.9f;
        ImGui::PushStyleColor(ImGuiCol_Header, color);
        color = ImGui::GetStyle().Colors[ImGuiCol_Text];
        color.w /= Settings::application.mapping.disabled ? 2.f : 1.0f;
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetColorU32(ImGuiCol_Header, 0.4f));

        // CENTER text for button
        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, keyItemSpacing);
        for (size_t b = 0; b < gamepad_inputs.size(); ++b ){
            uint ig = gamepad_inputs[b];
            // draw overlay on active keys
            if ( Control::manager().inputActive(ig) ) {
                ImVec2 pos = frame_top + keyLetterItemSize * ImVec2(
                    static_cast<float>(b % 5),
                    floor(b / 5)
                );
                draw_list->AddRectFilled(pos, pos + keyLetterIconSize, ImGui::GetColorU32(ImGuiCol_Border), 6.f);
                // set current
                current_input_ = ig;
            }
            // draw key button
            ImGui::PushID(ig);
            if (ImGui::Selectable(gamepad_labels[b].c_str(), S->inputCallbacks()->assignedAnywhere(ig), 0, keyLetterIconSize))
                current_input_ = ig;
            ImGui::PopID();

            // if user clics and drags an assigned key icon...
            if (S->inputCallbacks()->assigned(ig) && ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                ImGui::SetDragDropPayload("DND_GAMEPAD", &ig, sizeof(uint));
                ImGui::Text( ICON_FA_HAND_POINT_RIGHT " %s ", Control::manager().inputLabel(ig).c_str());
                ImGui::EndDragDropSource();
            }
            // ...and drops it onto another key icon
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("DND_GAMEPAD")) {
                    if ( payload->DataSize == sizeof(uint) ) {
                        // drop means change key of input callbacks
                        uint previous_input_key = *(const int*)payload->Data;
                        // swap
                        S->inputCallbacks()->swap(previous_input_key, ig);
                        // switch to this key
                        current_input_ = ig;
                    }
                }
                ImGui::EndDragDropTarget();
            }

            if ((b % 5) < 4) ImGui::SameLine();

            // Draw frame
            ImVec2 pos = frame_top + keyLetterItemSize * ImVec2(
                static_cast<float>(b % 5),
                floor(b / 5)
            );
            if (ig == current_input_)
                draw_list->AddRect(pos, pos + keyLetterIconSize, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 3.f);
            else if ( b!= 2 && b!= 7 && b!=12 )
                draw_list->AddRect(pos, pos + keyLetterIconSize, ImGui::GetColorU32(ImGuiCol_Button), 6.f, ImDrawCornerFlags_All, 0.1f);

        }
        ImGui::PopStyleVar();
        ImGui::PopFont();

        // set current the most active gamepad axis
        float max_axis = 0.f;
        for (uint a = first_axis; a <= first_axis + 5; ++a) {
            const float v = ABS(Control::manager().inputValue(a));
            if (Control::manager().inputActive(a) && v > max_axis) {
                max_axis = v;
                current_input_ = a;
            }
        }

        // Table of Gamepad Axis
        const ImVec2 axis_top = frame_top + ImVec2(0.f, 3.f * keyLetterItemSize.y);
        const ImVec2 axis_item_size(inputarea_width / 2.f, (2.f * keyLetterItemSize.y) / 3.f);
        const ImVec2 axis_icon_size = axis_item_size - g.Style.ItemSpacing * 0.5f;
        const ImVec2 axis_bar_size = axis_icon_size * ImVec2(0.4f, 0.4f);
        ImVec2 axis_bar_pos(axis_icon_size.x * 0.5f, axis_icon_size.y *0.3f );

        // LEFT align for 3 axis on the left
        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.09f, 0.5f));

        // define top left screen cursor position
        ImVec2 pos = axis_top;
        // Draw a little bar showing activity on the gamepad axis
        ImGui::SetCursorScreenPos( pos + axis_bar_pos);
        ImGuiToolkit::ValueBar(Control::manager().inputValue(first_axis), axis_bar_size);
        // Draw button to assign the axis to an action
        ImGui::SetCursorScreenPos( pos );
        if (ImGui::Selectable("LX", S->inputCallbacks()->assignedAnywhere(first_axis), 0, axis_icon_size))
            current_input_ = first_axis;
        // Draw frame around current gamepad axis
        if (current_input_ == first_axis)
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 3.f);
        else
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Button), 6.f, ImDrawCornerFlags_All, 0.1f);

        pos = axis_top + ImVec2( 0, axis_item_size.y);
        ImGui::SetCursorScreenPos( pos + axis_bar_pos);
        ImGuiToolkit::ValueBar(Control::manager().inputValue(first_axis+1), axis_bar_size);
        ImGui::SetCursorScreenPos( pos );
        if (ImGui::Selectable("LY", S->inputCallbacks()->assignedAnywhere(first_axis+1), 0, axis_icon_size))
            current_input_ = first_axis+1;
        if (current_input_ == first_axis+1)
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 3.f);
        else
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Button), 6.f, ImDrawCornerFlags_All, 0.1f);

        pos = axis_top + ImVec2( 0, 2.f * axis_item_size.y);
        ImGui::SetCursorScreenPos( pos + axis_bar_pos);
        // trigger: value in range [0 1]
        ImGui::ProgressBar(Control::manager().inputValue(first_axis+2), axis_bar_size, "");
        ImGui::SetCursorScreenPos( pos );
        if (ImGui::Selectable("L2", S->inputCallbacks()->assignedAnywhere(first_axis+2), 0, axis_icon_size))
            current_input_ = first_axis+2;
        if (current_input_ == first_axis+2)
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 3.f);
        else
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Button), 6.f, ImDrawCornerFlags_All, 0.1f);

        ImGui::PopStyleVar();

        // RIGHT align for 3 axis on the right
        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.91f, 0.5f));
        axis_bar_pos.x = g.Style.ItemSpacing.x;

        pos = axis_top + ImVec2( axis_item_size.x, 0.f);
        ImGui::SetCursorScreenPos( pos + axis_bar_pos);
        ImGuiToolkit::ValueBar(Control::manager().inputValue(first_axis+3), axis_bar_size);
        ImGui::SetCursorScreenPos( pos );
        if (ImGui::Selectable("RX", S->inputCallbacks()->assignedAnywhere(first_axis+3), 0, axis_icon_size))
            current_input_ = first_axis+3;
        if (current_input_ == first_axis+3)
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 3.f);
        else
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Button), 6.f, ImDrawCornerFlags_All, 0.1f);

        pos = axis_top + ImVec2( axis_item_size.x, axis_item_size.y);
        ImGui::SetCursorScreenPos( pos + axis_bar_pos);
        ImGuiToolkit::ValueBar(Control::manager().inputValue(first_axis+4), axis_bar_size);
        ImGui::SetCursorScreenPos( pos );
        if (ImGui::Selectable("RY", S->inputCallbacks()->assignedAnywhere(first_axis+4), 0, axis_icon_size))
            current_input_ = first_axis+4;
        if (current_input_ == first_axis+4)
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 3.f);
        else
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Button), 6.f, ImDrawCornerFlags_All, 0.1f);

        pos = axis_top + ImVec2( axis_item_size.x, 2.f * axis_item_size.y);
        ImGui::SetCursorScreenPos( pos + axis_bar_pos);
        // trigger: value in range [0 1]
        ImGui::ProgressBar(Control::manager().inputValue(first_axis+5), axis_bar_size, "");
        ImGui::SetCursorScreenPos( pos );
        if (ImGui::Selectable("R2", S->inputCallbacks()->assignedAnywhere(first_axis+5), 0, axis_icon_size))
            current_input_ = first_axis+5;
        if (current_input_ == first_axis+5)
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 3.f);
        else
            draw_list->AddRect(pos, pos + axis_icon_size, ImGui::GetColorU32(ImGuiCol_Button), 6.f, ImDrawCornerFlags_All, 0.1f);

        ImGui::PopStyleVar(2);

        // Done with color change
        ImGui::PopStyleColor(3);

    }
    //
    // TIMER
    //
    else if ( Settings::application.mapping.mode == 4 ) {

        ImGuiIO& io = ImGui::GetIO();
        const ImVec2 circle_center = frame_top + (ImVec2(inputarea_width, inputarea_width) )/ 2.f;
        const float circle_radius = (inputarea_width - IMGUI_SAME_LINE) / 2.f;
        const glm::vec2 mpo = glm::vec2 (io.MousePos.x - circle_center.x, io.MousePos.y - circle_center.y);
        const float angle = - glm::orientedAngle( glm::normalize(mpo), glm::vec2(1.f,0.f));
        const float lenght = glm::length(mpo);
        const float cm = 0.03f ; // circle margin

        // color palette
        ImVec4 color = ImGui::GetStyle().Colors[ImGuiCol_Header];
        color.w /= Settings::application.mapping.disabled ? 2.f : 0.9f;
        ImGui::PushStyleColor(ImGuiCol_Header, color);
        color = ImGui::GetStyle().Colors[ImGuiCol_Text];
        color.w /= Settings::application.mapping.disabled ? 2.f : 1.0f;
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetColorU32(ImGuiCol_Header, 0.4f));

        // draw background ring
        static ImU32 colorbg = ImGui::GetColorU32(ImGuiCol_FrameBgActive, 0.6f);
        draw_list->AddCircleFilled(circle_center, circle_radius, colorbg, PLOT_CIRCLE_SEGMENTS);

        // metronome timer info
        char text_buf[24] = {0};
        const double q = Metronome::manager().quantum();
        static const float resolution = PLOT_CIRCLE_SEGMENTS / (2.f * M_PI);
        static ImVec2 buffer[PLOT_CIRCLE_SEGMENTS];

        // draw all slices of metronome ring
        for (uint ip = 0 ; ip < (uint) floor(q) ; ++ip) {
            float a0 = cm - M_PI_2 + (float(ip) * (2.f * M_PI)) / floor(q);
            float a1 = (-2.f * cm) + a0 + (2.f * M_PI) / floor(q);
            int n = ImMax(3, (int)((a1 - a0) * resolution));
            double da = (a1 - a0) / (n - 1);
            int index = 0;
            // start drawing at center point of slice
            float a01 =  (a0 + a1) / 2.f;
            buffer[index++] = ImVec2(circle_center.x + cm * circle_radius * cos(a01), circle_center.y + cm * circle_radius * sin(a01));
            // draw round external border of slice
            for (int i = 0; i < n; ++i) {
                double a = a0 + i * da;
                buffer[index++] = ImVec2(circle_center.x + circle_radius * cos(a), circle_center.y + circle_radius * sin(a));
            }
            // Test mouse over in slices of the circle
            // 1) test if mouse is inside area
            if (ImGui::IsMouseHoveringRect(frame_top, frame_top + ImVec2(inputarea_width, inputarea_width), true))
            {
                // 2) test angle of mouse coordinate in circle
                if (lenght < circle_radius && ( ( angle > a0 && angle < a1) || (angle + (2.f * M_PI) > a0 && angle + (2.f * M_PI) < a1) ) )
                {
                    // draw the mouse-over slice
                    draw_list->AddConvexPolyFilled(buffer, index, ImGui::GetColorU32(ImGuiCol_HeaderHovered));
                    // indicate tempo of mouse-over slice
                    snprintf(text_buf, 24, "%d/%d", ip + 1, (int) floor(q) );

                    // mouse clic
                    if (ImGui::IsMouseClicked(0)) {
                        current_input_ = ip + INPUT_TIMER_FIRST;
                    }
                }
            }

            // draw the slice showing its assigned in this session
            if (S->inputCallbacks()->assignedAnywhere(ip + INPUT_TIMER_FIRST))
                draw_list->AddConvexPolyFilled(buffer, index, ImGui::GetColorU32(ImGuiCol_Header));

            // draw the border of the slice
            if (ip + INPUT_TIMER_FIRST == current_input_)
                // current active slice has bold white border
                draw_list->AddPolyline(buffer, index, ImGui::GetColorU32(ImGuiCol_Text), true, 3.f);
            else
                draw_list->AddPolyline(buffer, index, ImGui::GetColorU32(ImGuiCol_Button), true, 0.5f);

        }

        // draw clock hand
        float a = -M_PI_2 + (Metronome::manager().phase()/q) * (2.f * M_PI);
        draw_list->AddLine(ImVec2(circle_center.x + cos(a), circle_center.y + sin(a)),
                           ImVec2(circle_center.x + circle_radius * cos(a), circle_center.y + circle_radius * sin(a)),
                           ImGui::GetColorU32(ImGuiCol_PlotHistogram), 2.f);

        // display text indication 'x / N' on mouse over in a central circle
        draw_list->AddCircleFilled(circle_center, circle_radius * 0.25f, ImGui::GetColorU32(ImGuiCol_Button, 10.f), PLOT_CIRCLE_SEGMENTS);
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_MONO);
        ImVec2 label_size = ImGui::CalcTextSize(text_buf, NULL);
        ImGui::SetCursorScreenPos(circle_center - label_size/2);
        ImGui::Text("%s", text_buf);
        ImGui::PopFont();

        ImGui::PopStyleColor(3);
    }

    // Draw child Window (right) to list reactions to input
    ImGui::SetCursorScreenPos(frame_top + g.Style.FramePadding + ImVec2(inputarea_width,0.f));
    {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.f, g.Style.ItemSpacing.y * 2.f) );
        ImGui::BeginChild("InputsMappingInterfacePanel", ImVec2(0, 0), false, ImGuiWindowFlags_NoNavInputs);
        float w = ImGui::GetWindowWidth() *0.25f;

        // adding actions is possible only if there are sources in the session
        if (!Mixer::manager().session()->empty()) {

            static bool temp_new_input = false;
            static Target temp_new_target;
            static uint temp_new_callback = 0;

            ///
            /// list of input callbacks for the current input
            ///

            // 1. Callbacks inside Session Sources (e.g., Bundles)
            // NB: the list is established by InputCallbacks, which knows when it changed
            std::list<InputCallbacks::Nested> nested = S->inputCallbacks()->nested(current_input_);
            if (!nested.empty()) {
                // this input is mapped inside one or more bundles: show it disabled,
                // the test button being the only active element
                for (auto nit = nested.cbegin(); nit != nested.cend(); ++nit) {

                    ImGui::PushID( (void*) nit->callback );

                    ImGuiToolkit::Indication("This action is mapped inside a bundle and cannot be modified here",ICON_FA_LOCK);

                    // label of the target and value of the action
                    const std::string label = targetLabel( nit->target, nit->session );
                    const std::string value = callbackValueString( nit->callback );

                    // where it is, and on what
                    ImGui::SameLine(0, IMGUI_SAME_LINE);
                    char text_buf[1024];
                    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s%s", nit->path.c_str(), label.c_str());
                    ImGuiToolkit::ButtonDisabled ( text_buf, ImVec2(w, 0) );

                    // what it does
                    ImGui::SameLine(0, IMGUI_SAME_LINE);
                    ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s", callbackName( nit->callback->type() ));
                    ImGuiToolkit::ButtonDisabled ( text_buf, ImVec2(w, 0) );

                    // action description icons
                    ImGui::SameLine(0, IMGUI_SAME_LINE);
                    std::list< std::pair<int, int> > icons = callbackIcons( nit->callback );
                    for (auto ics = icons.cbegin(); ics != icons.cend(); ++ics) {
                        ImGui::SameLine(0, IMGUI_SAME_LINE);
                        ImGuiToolkit::Icon( ics->first, ics->second, false );
                    }

                    // target value
                    ImGui::SameLine(0, IMGUI_SAME_LINE);
                    ImVec2 size = ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight(), 0.0f);
                    ImGuiToolkit::ButtonDisabled ( value.c_str(), size );

                    // Test button: apply this callback to its target
                    ImGui::SameLine(0, IMGUI_SAME_LINE / 2.f);
                    if (std::holds_alternative<target::Current>(nit->target)) {
                        ImGuiToolkit::Indication("Unavailable in this context",ICON_FA_BAN);
                    }
                    else {
                        ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "Set %s of  '%s'  to %s",
                                                                                        callbackName( nit->callback->type() ),
                                                                                        label.c_str(),
                                                                                        value.c_str());
                        testButton( nit->callback, nit->target, text_buf, ICON_VI_EXECUTE, nit->session );
                    }
                    ImGui::PopID();
                }
            }

            // 2. Callbacks directly assigned to the current input in this session
            if (S->inputCallbacks()->assigned(current_input_)) {

                auto result = S->inputCallbacks()->at(current_input_);
                for (auto kit = result.cbegin(); kit != result.cend(); ++kit) {

                    Target target = kit->first;
                    SourceCallback *callback = kit->second;

                    // push ID because we repeat the same UI
                    ImGui::PushID( (void*) callback);

                    // Delete interface
                    if (ImGuiToolkit::IconButton(ICON_FA_MINUS, "Remove") ){
                        S->inputCallbacks()->remove(callback);
                        // reload
                        ImGui::PopID();
                        break;
                    }

                    // Select Target
                    ImGui::SameLine(0, IMGUI_SAME_LINE);
                    ImGui::SetNextItemWidth(w);
                    Target selected_target = ComboSelectTarget(target);
                    // if the selected target variant was filled with a value
                    if (targetValid(selected_target)) {
                        // reassign the callback to newly selected source
                        S->inputCallbacks()->assign(current_input_, selected_target, callback);
                        // reload
                        ImGui::PopID();
                        break;
                    }

                    // which reactions are possible on this target
                    TargetKind kind(target, S);

                    // Select Reaction
                    ImGui::SameLine(0, IMGUI_SAME_LINE);
                    ImGui::SetNextItemWidth(w);
                    uint type = ComboSelectCallback( callback->type(), kind.imageprocessing, kind.mediaplayer, kind.kinetic );
                    // analog input (e.g. gamepad axis) acting proportionally
                    if (ImGui::IsItemHovered() && Control::inputAnalog(current_input_) && callback->proportional() && !kind.kinetic)
                        ImGuiToolkit::ToolTip("Variable input\nValue is multiplied by the input strength (e.g., gamepad axis)");
                    if (type == SourceCallback::CALLBACK_INVALID) {
                        // remove previous callback
                        S->inputCallbacks()->remove(callback);
                        // offer to create a new one instead
                        temp_new_input = true;
                        temp_new_target = target;
                        // reload
                        ImGui::PopID();
                        break;
                    }
                    if (type > 0) {
                        // remove previous callback
                        S->inputCallbacks()->remove(callback);
                        // assign callback
                        S->inputCallbacks()->assign(current_input_, target, SourceCallback::create((SourceCallback::CallbackType)type) );
                        // reload
                        ImGui::PopID();
                        break;
                    }

                    // Adjust parameters
                    ImGui::SameLine(0, IMGUI_SAME_LINE);
                    if (callback)
                        SliderParametersCallback( callback, target );

                    ImGui::PopID();

                }

            }
            // 3. No callbacks assigned to this input
            else if (nested.empty()) {
                ImGuiToolkit::PushFont(ImGuiToolkit::FONT_ITALIC);
                ImGui::TextDisabled("No action mapped to this input. Add one with +.");
                ImGui::PopFont();
            }

            ///
            /// Add a new interface
            ///

            // step 1 : press '+'
            if (temp_new_input) {
                if (ImGuiToolkit::IconButton(ICON_FA_TIMES, "Cancel") ){
                    temp_new_target = target::Unset{};
                    temp_new_callback = 0;
                    temp_new_input = false;
                }
                ImGui::SameLine(0, IMGUI_SAME_LINE + ImGui::GetFontSize() * 0.15f);
            }
            else {
                if (ImGuiToolkit::IconButton(ICON_FA_PLUS, "Add mapping") )
                    temp_new_input = true;
                ImGui::SameLine(0, IMGUI_SAME_LINE);
            }

            if (temp_new_input) {
                // step 2 : Get input for source
                ImGui::SetNextItemWidth(w);

                Target selected_target = ComboSelectTarget(temp_new_target);
                // if the selected target variant was filled with a value
                if (targetValid(selected_target)) {
                    temp_new_target = selected_target;
                    temp_new_callback = 0;
                }
                // possible new target
                if (targetValid(temp_new_target)) {
                    // which reactions are possible on this target
                    TargetKind kind(temp_new_target, S);
                    // step 3: Get input for callback type
                    ImGui::SameLine(0, IMGUI_SAME_LINE);
                    ImGui::SetNextItemWidth(w);
                    temp_new_callback = ComboSelectCallback( temp_new_callback, kind.imageprocessing, kind.mediaplayer, kind.kinetic );
                    // user selected a callback type
                    if (temp_new_callback > 0 && temp_new_callback != SourceCallback::CALLBACK_INVALID) {
                        // step 4 : create new callback and add it to source
                        S->inputCallbacks()->assign(current_input_, temp_new_target, SourceCallback::create((SourceCallback::CallbackType)temp_new_callback) );
                        // done
                        temp_new_target = target::Unset{};
                        temp_new_callback = 0;
                        temp_new_input = false;
                    }
                }
            }
        }
        else {
            ImGuiToolkit::PushFont(ImGuiToolkit::FONT_ITALIC);
            ImGui::TextDisabled("No source to perform an action.");
            ImGui::PopFont();
        }

        ///
        /// Sync info lower right corner
        ///
        Metronome::Synchronicity sync = S->inputCallbacks()->synchrony(current_input_);
        if ( sync > Metronome::SYNC_NONE) {
            ImGui::SetCursorPos(ImGui::GetWindowSize() - ImVec2(50, 50));
            ImGuiToolkit::Icon( sync > Metronome::SYNC_BEAT ? 7 : 6, 13);
        }

        // close child window
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }


    ImGui::End();
}

void InputMappingWindow::RenderAllInputs(Session *S)
{
    const ImGuiContext& g = *GImGui;

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.f, g.Style.ItemSpacing.y * 2.f) );
    ImGui::BeginChild("InputsMappingAllPanel", ImVec2(0, 0), false, ImGuiWindowFlags_NoNavInputs);

    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const float w_in = ImGui::GetWindowWidth() * 0.16f;
    const float w = ImGui::GetWindowWidth() * 0.2f;
    char text_buf[1024];

    // list of the mapping changed: stop listing for this frame
    bool modified = false;
    bool listed = false;

    for (uint input = INPUT_KEYBOARD_FIRST; input <= INPUT_GAMEPAD_2_LAST && !modified; ++input) {

        if (!S->inputCallbacks()->assignedAnywhere(input))
            continue;
        listed = true;

        ImGui::PushID( (int) input );

        // first row of an input shows its label; following rows leave the column empty
        bool first_row = true;
        const float sync_icon_size = ImGui::GetTextLineHeightWithSpacing();
        auto inputColumn = [&]() {
            if (first_row) {
                // metronome synchronization of this input
                Metronome::Synchronicity sync = S->inputCallbacks()->synchrony(input);
                if ( sync > Metronome::SYNC_NONE)
                    ImGuiToolkit::Icon( sync > Metronome::SYNC_BEAT ? 7 : 6, 13);
                else
                    ImGui::Dummy( ImVec2(sync_icon_size, sync_icon_size) );
                ImGui::SameLine(0, IMGUI_SAME_LINE);

                const std::string label = inputDisplayLabel(input);
                if ( Control::manager().inputActive(input) ) {
                    const ImVec2 pos = ImGui::GetCursorScreenPos();
                    draw_list->AddRectFilled(pos, pos + ImVec2(w_in, ImGui::GetFrameHeight()),
                                             ImGui::GetColorU32(ImGuiCol_Border), 6.f);
                }
                const ImVec2 pos = ImGui::GetCursorScreenPos();
                const ImVec2 size = ImVec2(w_in, ImGui::GetFrameHeight());

                // same appearance as the keys in the modes
                ImVec4 color = ImGui::GetStyle().Colors[ImGuiCol_Header];
                color.w /= Settings::application.mapping.disabled ? 2.f : 0.9f;
                ImGui::PushStyleColor(ImGuiCol_Header, color);
                color = ImGui::GetStyle().Colors[ImGuiCol_Text];
                color.w /= Settings::application.mapping.disabled ? 2.f : 1.0f;
                ImGui::PushStyleColor(ImGuiCol_Text, color);
                ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetColorU32(ImGuiCol_Header, 0.f));
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImGui::GetColorU32(ImGuiCol_HeaderHovered, 0.1f));
                ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.5f));

                // clic on input label: show this input in its mode
                if (ImGui::Selectable( label.c_str(), true, 0, size )) {
                    Settings::application.mapping.mode = inputMode(input);
                    current_input_ = input;
                    show_all_inputs_ = false;
                }

                ImGui::PopStyleVar();
                ImGui::PopStyleColor(4);

                // draw frame
                draw_list->AddRect(pos, pos + size, ImGui::GetColorU32(ImGuiCol_Text), 6.f, ImDrawCornerFlags_All, 1.0f);

                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Show %s", input_mode[inputMode(input)].c_str());
                first_row = false;
            }
            else
                ImGui::Dummy( ImVec2(sync_icon_size + IMGUI_SAME_LINE + w_in, ImGui::GetFrameHeight()) );
            ImGui::SameLine(0, IMGUI_SAME_LINE + sync_icon_size);
        };

        // 1. Callbacks inside Session Sources (e.g., Bundles): locked
        std::list<InputCallbacks::Nested> nested = S->inputCallbacks()->nested(input);
        for (auto nit = nested.cbegin(); nit != nested.cend(); ++nit) {

            ImGui::PushID( (void*) nit->callback );
            inputColumn();

            ImGuiToolkit::Indication("This action is mapped inside a bundle and cannot be modified here",ICON_FA_LOCK);

            const std::string label = targetLabel( nit->target, nit->session );
            const std::string value = callbackValueString( nit->callback );

            // where it is, and on what
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s%s", nit->path.c_str(), label.c_str());
            ImGuiToolkit::ButtonDisabled ( text_buf, ImVec2(w, 0) );

            // what it does
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "%s", callbackName( nit->callback->type() ));
            ImGuiToolkit::ButtonDisabled ( text_buf, ImVec2(w, 0) );

            // action description icons
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            std::list< std::pair<int, int> > icons = callbackIcons( nit->callback );
            for (auto ics = icons.cbegin(); ics != icons.cend(); ++ics) {
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                ImGuiToolkit::Icon( ics->first, ics->second, false );
            }

            // target value
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            ImVec2 size = ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight(), 0.0f);
            ImGuiToolkit::ButtonDisabled ( value.c_str(), size );

            // Test button: apply this callback to its target
            ImGui::SameLine(0, IMGUI_SAME_LINE / 2.f);
            if (std::holds_alternative<target::Current>(nit->target)) {
                ImGuiToolkit::Indication("Unavailable in this context",ICON_FA_BAN);
            }
            else {
                ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "Set %s of  '%s'  to %s",
                               callbackName( nit->callback->type() ), label.c_str(), value.c_str());
                testButton( nit->callback, nit->target, text_buf, ICON_VI_EXECUTE, nit->session );
            }
            ImGui::PopID();
        }

        // 2. Callbacks directly assigned to the input in this session: editable, not removable
        auto result = S->inputCallbacks()->at(input);
        for (auto kit = result.cbegin(); kit != result.cend() && !modified; ++kit) {

            Target target = kit->first;
            SourceCallback *callback = kit->second;

            ImGui::PushID( (void*) callback);
            inputColumn();

            // Select Target
            ImGui::SetNextItemWidth(w);
            Target selected_target = ComboSelectTarget(target);
            if (targetValid(selected_target)) {
                // reassign the callback to newly selected source
                S->inputCallbacks()->assign(input, selected_target, callback);
                modified = true;
                ImGui::PopID();
                break;
            }

            // which reactions are possible on this target
            TargetKind kind(target, S);

            // Select Reaction
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            ImGui::SetNextItemWidth(w);
            uint type = ComboSelectCallback( callback->type(), kind.imageprocessing, kind.mediaplayer, kind.kinetic );
            if (type == SourceCallback::CALLBACK_INVALID) {
                // reaction not supported by target: show it, but cannot remove it here
                ImGuiToolkit::ButtonDisabled( callbackName( callback->type() ), ImVec2(w, 0) );
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                ImGuiToolkit::Indication("This action is not available for this target", ICON_FA_EXCLAMATION_TRIANGLE);
                ImGui::PopID();
                continue;
            }
            if (type > 0) {
                // replace callback by one of the new type
                S->inputCallbacks()->remove(callback);
                S->inputCallbacks()->assign(input, target, SourceCallback::create((SourceCallback::CallbackType)type) );
                modified = true;
                ImGui::PopID();
                break;
            }

            // Adjust parameters
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            SliderParametersCallback( callback, target );

            ImGui::PopID();
        }

        ImGui::PopID();
    }

    if (!listed && !modified)
        ImGui::Text("No input mapped in this session.");

    ImGui::EndChild();
    ImGui::PopStyleVar();
}
