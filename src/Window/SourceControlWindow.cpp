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

#include <glib.h>
#include <iostream>
#include <iomanip>
#include <algorithm>

#include <gst/gst.h>

// ImGui
#include "IconsFontAwesome5.h"
#include "Toolkit/ImGuiToolkit.h"
#include "Timeline.h"
#include "gst/gstclock.h"
#include "imgui.h"
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnontrivial-memcall"
#endif
#include "imgui_internal.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#include "defines.h"
#include "IconsVimixImage.h"
#include "Log.h"
#include "Settings.h"
#include "Toolkit/SystemToolkit.h"
#include "Toolkit/BaseToolkit.h"
#include "Toolkit/DialogToolkit.h"
#include "Toolkit/GstToolkit.h"

#include "Navigator/NavigatorCodec.h"
#include "Source/StreamSource.h"
#include "Source/MediaSource.h"
#include "Source/SourceCallback.h"
#include "Player/MediaPlayer.h"
#include "Player/SplitMediaPlayer.h"
#include "Player/AudioPlayer.h"
#include "Player/MultiFilePlayer.h"
#include "ActionManager.h"
#include "UserInterfaceManager.h"
#include "Transcoder.h"
#include "MediaAnalysis.h"
#include "Mixer.h"

#include "SourceControlWindow.h"

typedef struct payload
{
    enum Action {
        FADE_IN,
        FADE_OUT,
        FADE_IN_OUT,
        FADE_OUT_IN,
        CUT,
        CUT_MERGE,
        CUT_ERASE,
        FLAG_ADD,
        FLAG_REMOVE
    };
    Action  action;
    guint64 drop_time;
    guint64 timing;
    int argument;

    payload()
    {
        action = FADE_IN;
        drop_time = GST_CLOCK_TIME_NONE;
        timing = GST_CLOCK_TIME_NONE;
        argument = 0;
    }

    payload(payload const &pl)
        : action(pl.action)
        , drop_time(pl.drop_time)
        , timing(pl.timing)
        , argument(pl.argument){
          }

    payload(Action a, guint64 t, int arg)
        : action(a), timing(t), argument(arg)
    {
        drop_time = GST_CLOCK_TIME_NONE;
    }

} TimelinePayload;

SourceControlWindow::SourceControlWindow() : WorkspaceWindow("SourceController"),
    min_width_(0.f), h_space_(0.f), v_space_(0.f), scrollbar_(0.f),
    timeline_height_(0.f),  mediaplayer_height_(0.f), buttons_width_(0.f), buttons_height_(0.f),
    play_toggle_request_(false), replay_request_(false), pending_(false),
    active_label_(LABEL_PLAYER_SELECTION), active_selection_(-1),
    selection_context_menu_(false), selection_mediaplayer_(nullptr), selection_target_slower_(0), selection_target_faster_(0),
    over_navigation_(false), over_navigation_next_(false), mediaplayer_active_(nullptr), mediaplayer_edit_fading_(false), mediaplayer_set_duration_(0), mediaplayer_export_sections_(false), mediaplayer_find_cuts_loops_(false),
    mediaplayer_edit_pipeline_(false), mediaplayer_mode_(false), mediaplayer_slider_pressed_(false), mediaplayer_timeline_zoom_(1.f), mediaplayer_timeline_zoom_changed_(false),
    mediaplayer_edit_panel_(false), magnifying_glass(false)
{
    info_.setExtendedStringMode();

    captureFolderDialog = new DialogToolkit::OpenFolderDialog("Capture frame Location");
}


void SourceControlWindow::resetActiveSelection()
{
    info_.reset();
    active_selection_ = -1;
    active_label_ = LABEL_PLAYER_SELECTION;
    play_toggle_request_ = false;
    replay_request_ = false;
    capture_request_ = false;
}

void SourceControlWindow::setVisible(bool on)
{
    magnifying_glass = false;

    // restore workspace to show the window
    if (WorkspaceWindow::clear_workspace_enabled) {
        WorkspaceWindow::restoreWorkspace(on);
        // do not change status if ask to hide (consider user asked to toggle because the window was not visible)
        if (!on)  return;
    }

    if (Settings::application.widget.media_player_view > 0 && Settings::application.widget.media_player_view != Settings::application.current_view) {
        Settings::application.widget.media_player_view = -1;
        on = true;
    }

    // if no selection in the player and in the source selection, show all sources
    if (on && selection_.empty() && Mixer::selection().empty() )
        selection_ = valid_only( Mixer::manager().session()->getOrderedList() );

    Settings::application.widget.media_player = on;
}

bool SourceControlWindow::Visible() const
{
    return ( Settings::application.widget.media_player
             && (Settings::application.widget.media_player_view < 0 || Settings::application.widget.media_player_view == Settings::application.current_view )
             );
}

void SourceControlWindow::Update()
{
    WorkspaceWindow::Update();

    SourceList selectedsources;

    if (Settings::application.widget.media_player == false)
        selection_.clear();

    // get new selection or validate previous list if selection was not updated
    selectedsources = Mixer::manager().validate(selection_);
    if (selectedsources.empty() && !Mixer::selection().empty())
        selectedsources = valid_only(Mixer::manager().session()->getOrderedList(Mixer::selection().getCopy()));

    // compute number of source selected and playable
    size_t n_source = selectedsources.size();
    size_t n_play = 0;
    for (auto source = selectedsources.begin(); source != selectedsources.end(); ++source){
        if ( (*source)->active() && (*source)->playing() )
            n_play++;
    }

    //
    // Play button or keyboard [Space] was pressed
    //
    if ( play_toggle_request_ && !selectedsources.empty()) {

        for (auto source = selectedsources.begin(); source != selectedsources.end(); ++source)
            (*source)->play( n_play == 0 );
        Action::manager().store( std::string(n_play == 0 ?  "Play " : "Pause ") +
                                 std::to_string(n_play == 0 ?  selectedsources.size() : n_play) +
                                " sources");

        play_toggle_request_ = false;
    }

    //
    // Replay / rewind button or keyboard [CTRL+Space] was pressed
    //
    if ( replay_request_ ) {

        for (auto source = selectedsources.begin(); source != selectedsources.end(); ++source)
            (*source)->replay();

        replay_request_ = false;
    }

    //
    // return from thread for selecting capture folder
    //
    if (captureFolderDialog->closed() && !captureFolderDialog->path().empty())
        // get the folder from this file dialog
        Settings::application.source.capture_path = captureFolderDialog->path();

    //
    // Capture frame on all sources of current selection
    //
    // back from capture of FBOs: can save files
    if ( !captures_.empty() ) {
        // image format of capture (PNG if its encoder is not available)
        GstToolkit::Image format = (GstToolkit::Image) Settings::application.source.capture_format;
        if ( GstToolkit::getImageEncodingPipeline(format).empty() )
            format = GstToolkit::IMAGE_PNG;
        const char *ext = GstToolkit::imageFileExtension(format);
        std::string filename;
        int n = 0;
        for (auto c = captures_.begin(); c != captures_.end(); c = captures_.erase(c)) {
            if ( c->second->isFull() ){
                // if sequencial naming of file is selected
                if (Settings::application.source.capture_naming == 0 )
                    filename = SystemToolkit::filename_sequential(Settings::application.source.capture_path, c->first, ext);
                else
                    filename = SystemToolkit::filename_dateprefix(Settings::application.source.capture_path, c->first, ext);
                // save capture
                if ( c->second->save( filename, format ) )
                    ++n;
            }
            delete c->second;
        }
        // inform user
        if ( n == 1 )
            Log::Notify("Frame saved in %s", filename.c_str() );
        else if ( n > 1 )
            Log::Notify("%d frames saved in %s", n, Settings::application.source.capture_path.c_str() );
    }
    // request capture : initiate capture of FBO of each source
    if ( capture_request_ ) {
        SourceList tocapture = Mixer::manager().validate(selection_);
        for (auto s = tocapture.begin(); s != tocapture.end(); ++s) {
            Screenshot *shot = new Screenshot;
            shot->captureFramebuffer( (*s)->frame() );
            captures_.emplace_back( (*s)->name(), shot );
        }
        capture_request_ = false;
    }

    // reset on session change
    static Session *__session = nullptr;
    if ( Mixer::manager().session() != __session ) {
        __session = Mixer::manager().session();
        resetActiveSelection();
    }
}


FrameBuffer *SourceControlWindow::renderedFramebuffer() const
{
    if (selection_.size() == 1)
        return selection_.front()->frame();
    return nullptr;
}

// true if there is another source to navigate to with Previous / Next buttons:
// more than one source in shown ViewSpaces (as Mixer::setCurrentNext and setCurrentPrevious)
static bool canNavigate()
{
    Session *se = Mixer::manager().session();
    return std::count_if(se->begin(), se->end(), [](const Source *s) {
        return Mixer::manager().viewSpaceShown( s->viewSpace() ); }) > 1;
}

void SourceControlWindow::Render()
{
    // the area of Previous / Next buttons is set again if the buttons are drawn in this frame
    over_navigation_ = over_navigation_next_;
    over_navigation_next_ = false;

    // estimate window size
    const ImGuiContext& g = *GImGui;
    h_space_ = g.Style.ItemInnerSpacing.x;
    v_space_ = g.Style.FramePadding.y;
    buttons_height_  = g.FontSize + v_space_ * 4.0f ;
    buttons_width_  = g.FontSize * 8.0f ;
    min_width_ = 6.f * buttons_height_;
    timeline_height_ = (g.FontSize + v_space_) * 2.0f ; // double line for each timeline
    scrollbar_ = g.Style.ScrollbarSize;
    // all together: 1 title bar + spacing + 1 toolbar + spacing + 2 timelines + scrollbar
    mediaplayer_height_ = buttons_height_ + 2.f * timeline_height_ + 2.f * scrollbar_;

    // constraint size
    ImGui::SetNextWindowSizeConstraints(ImVec2(min_width_, 2.f * mediaplayer_height_), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::SetNextWindowPos(ImVec2(1265, 375), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(640, 470), ImGuiCond_FirstUseEver);

    // Window named "SourceController" at instanciation
    if ( !ImGui::Begin(name_, &Settings::application.widget.media_player,
                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoTitleBar |  ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoNavInputs ))
    {
        ImGui::End();
        return;
    }

    // menu (no title bar)
    if (ImGui::BeginMenuBar())
    {
        if (ImGuiToolkit::IconButton(ICON_VI_CLOSE_WIDGET)){
            Settings::application.widget.media_player = false;
        }
        if (ImGui::BeginMenu(IMGUI_TITLE_MEDIAPLAYER))
        {
            // Preview and output menu
            if (ImGuiToolkit::MenuItemIcon(ICON_VI_PREVIEW, MENU_PREVIEW, SHORTCUT_PREVIEW_SRC, false, renderedFramebuffer()!=nullptr) )
                UserInterface::manager().show_preview = UserInterface::PREVIEW_SOURCE;
            //
            // Menu section for play control
            //
            if (ImGui::MenuItem( MENU_PLAY_BEGIN, NULL, nullptr, !selection_.empty()))
                replay_request_ = true;
            if (ImGui::MenuItem( MENU_PLAY_PAUSE, SHORTCUT_PLAY_PAUSE, nullptr, !selection_.empty()))
                play_toggle_request_ = true;

            ImGui::Separator();
            //
            // Menu section for display
            //
            if (ImGui::BeginMenu( ICON_FA_IMAGE "  Displayed image"))
            {
                if (ImGuiToolkit::MenuItemIcon(ICON_VI_SLIDER_RENDER, " Render"))
                    Settings::application.widget.media_player_slider = 0.0;
                if (ImGuiToolkit::MenuItemIcon(ICON_VI_SLIDER_SPLIT, " Split"))
                    Settings::application.widget.media_player_slider = 0.5;
                if (ImGuiToolkit::MenuItemIcon(ICON_VI_SLIDER_INPUT, " Input"))
                    Settings::application.widget.media_player_slider = 1.0;
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem( ICON_FA_TH "  List all")) {
                selection_.clear();
                resetActiveSelection();
                Mixer::manager().unsetCurrentSource();
                Mixer::selection().clear();
                selection_ = valid_only(Mixer::manager().session()->getOrderedList());
            }
            // if (ImGui::MenuItem( ICON_FA_MINUS "  Clear")) {
            //     selection_.clear();
            //     resetActiveSelection();
            //     Mixer::manager().unsetCurrentSource();
            //     Mixer::selection().clear();
            // }
            //
            // Menu section for window management
            //
            ImGui::Separator();
            bool pinned = Settings::application.widget.media_player_view == Settings::application.current_view;
            std::string menutext = std::string( ICON_FA_MAP_PIN "    Stick to ") + Settings::application.views[Settings::application.current_view].name + " view";
            if ( ImGui::MenuItem( menutext.c_str(), nullptr, &pinned) ){
                if (pinned)
                    Settings::application.widget.media_player_view = Settings::application.current_view;
                else
                    Settings::application.widget.media_player_view = -1;
            }
            if ( ImGui::MenuItem( MENU_CLOSE, SHORTCUT_PLAYER) ) {
                Settings::application.widget.media_player = false;
                selection_.clear();
            }

            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu(active_label_.c_str()))
        {
            // info on selection status
            size_t N = Mixer::manager().session()->numBatch();
            bool enabled = !selection_.empty() && active_selection_ < 0;

            // Menu : Dynamic selection
            if (ImGui::MenuItem(LABEL_PLAYER_SELECTION, NULL, active_selection_ < 0))
                resetActiveSelection();
            // Menu : list of selections
            if (N>0) {
                for (size_t i = 0 ; i < N; ++i)
                {
                    std::string label = std::string(LABEL_PLAYER_BATCH) + std::to_string(i);
                    if (ImGui::MenuItem( label.c_str(), NULL, active_selection_ == (int) i ))
                    {
                        active_selection_ = i;
                        active_label_ = label;
                        info_.reset();
                    }
                }
            }
            // Menu : store selection
            ImGui::Separator();
            if (ImGui::MenuItem(ICON_FA_PLUS_CIRCLE LABEL_PLAYER_BATCH_ADD, NULL, false, enabled))
            {
                active_selection_ = N;
                active_label_ = std::string(LABEL_PLAYER_BATCH) + std::to_string(active_selection_);
                Mixer::manager().session()->addBatch( ids(selection_) );
                info_.reset();
            }

            ImGui::EndMenu();
        }

        //
        // Menu for capture frame
        //
        if ( ImGui::BeginMenu(ICON_FA_ARROW_ALT_CIRCLE_DOWN "  Capture", !selection_.empty() ) )
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(IMGUI_COLOR_CAPTURE, 0.8f));
            std::string label = MENU_CAPTUREFRAME;
            if (selection_.size() > 1)
                label = std::string(ICON_FA_CAMERA_RETRO "  Capture ") + std::to_string(selection_.size()) + " frames";
            if (ImGui::MenuItem( label.c_str(), "F10" ))
                capture_request_ = true;
            ImGui::PopStyleColor(1);

            // separator and hack for extending menu width
            ImGui::Separator();
            ImGui::MenuItem("Settings ", nullptr, false, false);
            float combo_width = ImGui::GetTextLineHeightWithSpacing() * 7.f;

            // path menu selection
            static char* name_path[4] = { nullptr };
            if ( name_path[0] == nullptr ) {
                for (int i = 0; i < 4; ++i)
                    name_path[i] = (char *) malloc( 1024 * sizeof(char));
                snprintf( name_path[1], 1024, "%s", ICON_FA_HOME " Home");
                snprintf( name_path[2], 1024, "%s", ICON_FA_FOLDER " File location");
                snprintf( name_path[3], 1024, "%s", ICON_FA_FOLDER_PLUS " Select");
            }
            if (Settings::application.source.capture_path.empty())
                Settings::application.source.capture_path = SystemToolkit::home_path();
            snprintf( name_path[0], 1024, "%s", Settings::application.source.capture_path.c_str());
            int selected_path = 0;
            ImGui::SetNextItemWidth(combo_width);
            ImGui::Combo("##Path", &selected_path, name_path, 4);
            if (selected_path > 2)
                captureFolderDialog->open();
            else if (selected_path > 1) {
                // file location of media player
                if (mediaplayer_active_)
                    Settings::application.source.capture_path = SystemToolkit::path_filename( mediaplayer_active_->filename() );
                // else file location of session
                else
                    Settings::application.source.capture_path = SystemToolkit::path_filename( Mixer::manager().liveSession()->filename() );
            }
            else if (selected_path > 0)
                Settings::application.source.capture_path = SystemToolkit::home_path();
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            if (ImGuiToolkit::TextButton("Path"))
                Settings::application.source.capture_path = SystemToolkit::home_path();

            // offer to open folder location
            ImVec2 draw_pos = ImGui::GetCursorPos();
            ImGui::SetCursorPos(draw_pos + ImVec2(combo_width + 3.f * ImGui::GetTextLineHeight() , -ImGui::GetFrameHeight()) );
            if (ImGuiToolkit::IconButton( ICON_VI_SHOW_IN_FINDER, Settings::application.source.capture_path.c_str()))
                SystemToolkit::open(Settings::application.source.capture_path);
            ImGui::SetCursorPos(draw_pos);

            // Naming menu selection
            static const char* naming_style[2] = { ICON_FA_SORT_NUMERIC_DOWN "  Sequential", ICON_FA_CALENDAR "  Date prefix" };
            ImGui::SetNextItemWidth(combo_width);
            ImGui::Combo("##Filename", &Settings::application.source.capture_naming, naming_style, IM_ARRAYSIZE(naming_style));
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            if (ImGuiToolkit::TextButton("Filename"))
                Settings::application.source.capture_naming = 0;

            // Image format selection (disable formats that cannot hold the largest source)
            int max_width = 0, max_height = 0;
            for (auto s = selection_.begin(); s != selection_.end(); ++s) {
                FrameBuffer *fb = (*s)->frame();
                if (fb) {
                    max_width = MAX(max_width, (int) (fb->width() * fb->projectionSize().x));
                    max_height = MAX(max_height, (int) (fb->height() * fb->projectionSize().y));
                }
            }
            ImGui::SetNextItemWidth(combo_width);
            ComboImageFormat("##Format", &Settings::application.source.capture_format, max_width, max_height);
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            if (ImGuiToolkit::TextButton("Format"))
                Settings::application.source.capture_format = GstToolkit::IMAGE_PNG;

            ImGui::EndMenu();
        }

        //
        // Menu for video Mediaplayer control
        //
        if (ImGui::BeginMenu(ICON_FA_FILM " Timeline", mediaplayer_active_) )
        {
            if (ImGui::MenuItem(ICON_FA_WINDOW_CLOSE "  Reset")){
                mediaplayer_timeline_zoom_ = 1.f;
                mediaplayer_active_->timeline()->clearFading();
                mediaplayer_active_->timeline()->clearGaps();
                mediaplayer_active_->timeline()->clearFlags();
                if (!mediaplayer_active_->videoEffect().empty() && mediaplayer_active_->videoEffectAvailable())
                    mediaplayer_active_->setVideoEffect("");
                std::ostringstream oss;
                oss << BaseToolkit::transliterate( SystemToolkit::base_filename( mediaplayer_active_->filename() ) );
                oss << ": Reset timeline";
                Action::manager().store(oss.str());
            }

            // export the sections between gaps as a sequence of videos
            const bool can_export = !mediaplayer_active_->isImage() &&
                                    dynamic_cast<MultiFilePlayer *>(mediaplayer_active_) == nullptr &&
                                    dynamic_cast<SplitMediaPlayer *>(mediaplayer_active_) == nullptr &&
                                    dynamic_cast<AudioPlayer *>(mediaplayer_active_) == nullptr;
            if (ImGui::MenuItem(ICON_FA_FILE_VIDEO "   Export sections", NULL, false, can_export))
                mediaplayer_export_sections_ = true;

            // find cuts and loops in the sections between gaps
            if (ImGui::MenuItem(ICON_FA_SEARCH_LOCATION "  Find cuts and loops", NULL, false, can_export))
                mediaplayer_find_cuts_loops_ = true;

            if (ImGuiToolkit::BeginMenuIcon(ICON_VI_FADING_CURVE, " Fading curve"))
            {
                bool active = mediaplayer_active_->timelineFadingMode() == MediaPlayer::FADING_COLOR;
                if (ImGui::MenuItem(" Color ", NULL, active))
                    mediaplayer_active_->setTimelineFadingMode(MediaPlayer::FADING_COLOR);
                active = mediaplayer_active_->timelineFadingMode() == MediaPlayer::FADING_ALPHA;
                if (ImGui::MenuItem(" Alpha ", NULL, active))
                    mediaplayer_active_->setTimelineFadingMode(MediaPlayer::FADING_ALPHA);
                ImGui::EndMenu();
            }

            if (ImGuiToolkit::BeginMenuIcon(ICON_VI_METRONOME, " Metronome"))
            {
                Metronome::Synchronicity sync = mediaplayer_active_->syncToMetronome();
                bool active = sync == Metronome::SYNC_NONE;
                if (ImGuiToolkit::MenuItemIcon(ICON_VI_SYNC_NONE, " Not synchronized", NULL, active ))
                    mediaplayer_active_->setSyncToMetronome(Metronome::SYNC_NONE);
                active = sync == Metronome::SYNC_BEAT;
                if (ImGuiToolkit::MenuItemIcon(ICON_VI_SYNC_BEAT, " Sync to beat", NULL, active ))
                    mediaplayer_active_->setSyncToMetronome(Metronome::SYNC_BEAT);
                active = sync == Metronome::SYNC_PHASE;
                if (ImGuiToolkit::MenuItemIcon(ICON_VI_SYNC_PHASE, " Sync to phase", NULL, active ))
                    mediaplayer_active_->setSyncToMetronome(Metronome::SYNC_PHASE);
                ImGui::EndMenu();
            }

            if ( mediaplayer_active_->isImage()) {
                ImGui::Separator();
                if ( ImGuiToolkit::MenuItemIcon(ICON_VI_TIMELINE_REMOVE, " Remove")){
                    // set empty timeline
                    Timeline tl;
                    mediaplayer_active_->setTimeline(tl);
                    mediaplayer_active_->play(false);
                    // re-open the image with NO timeline
                    mediaplayer_active_->reopen();
                }
                if ( ImGui::MenuItem(ICON_FA_CLOCK "  Duration")){
                    mediaplayer_set_duration_ = 1;
                }
            }

            ImGui::EndMenu();
        }

        // button to activate the magnifying glass at top right corner
        ImVec2 p = g.CurrentWindow->Pos;
        p.x += g.CurrentWindow->Size.x - 2.1f * g.FontSize;
        if (g.CurrentWindow->DC.CursorPos.x < p.x)
        {
            bool enabled = (active_selection_ < 0 && selection_.size() == 1);
            ImGui::PushStyleColor(ImGuiCol_Text, enabled ? ImGui::GetColorU32(ImGuiCol_Text) : ImGui::GetColorU32(ImGuiCol_TextDisabled));
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.f, 0.f, 0.f, 0.f));
            ImGui::SetCursorScreenPos(p);
            ImGuiToolkit::ButtonToggle( ICON_FA_SEARCH, &magnifying_glass);
            // FORCE DISABLE IF NOT ENABLED
            if (!enabled)
                magnifying_glass = false;
            ImGui::PopStyleColor(2);
        }

        ImGui::EndMenuBar();
    }

    // disable magnifying glass if window is deactivated
    if ( g.NavWindow != g.CurrentWindow )
        magnifying_glass = false;

    // reset mediaplayer ptr
    mediaplayer_active_ = nullptr;

    // render with appropriate method
    if (active_selection_ > -1)
        RenderSelection(active_selection_);
    else
        RenderSelectedSources();

    ImGui::End();

}

void DrawTimeScale(const char* label, guint64 duration, double width_ratio)
{
    // get window
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return;

    // get style & id
    const ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(label);

    const ImVec2 timeline_size( static_cast<float>( static_cast<double>(duration) * width_ratio ), 2.f * g.FontSize);

    const ImVec2 pos = window->DC.CursorPos;
    const ImVec2 frame_size( timeline_size.x + 2.f * style.FramePadding.x, timeline_size.y + style.FramePadding.y);
    const ImRect bbox(pos, pos + frame_size);
    ImGui::ItemSize(frame_size, style.FramePadding.y);
    if (!ImGui::ItemAdd(bbox, id))
        return;

    const ImVec2 timescale_pos = pos + ImVec2(style.FramePadding.x, 0.f);

    ImGuiToolkit::RenderTimeline(timescale_pos, timescale_pos + timeline_size, 0, duration, 1000, true);

}

bool EditTimeline(const char *label,
                  Timeline *tl,
                  int edit_mode,
                  bool *released,
                  const ImVec2 size)
{
    const float values_min = 0.f;
    const float values_max = 1.f;
    const guint64 begin = tl->begin();
    const guint64 end = tl->end();

    bool cursor_dot = edit_mode == 1;
    int  cursor_flag = -1;
    Timeline _tl;
    bool array_changed = false;
    float *lines_array = tl->fadingArray();
    float *gaps_array = tl->gapsArray();
    float *flags_array = tl->flagsArray();

    // get window
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;

    // capture coordinates before any draw or action
    const ImVec2 canvas_pos = ImGui::GetCursorScreenPos();
    ImVec2 mouse_pos_in_canvas = ImVec2(ImGui::GetIO().MousePos.x - canvas_pos.x, ImGui::GetIO().MousePos.y - canvas_pos.y);

    // get id
    const ImGuiID id = window->GetID(label);

    // add item
    ImVec2 pos = window->DC.CursorPos;
    ImRect bbox(pos, pos + size);
    ImGui::ItemSize(size);
    if (!ImGui::ItemAdd(bbox, id))
        return false;

    *released = false;

    // read user input and activate widget
    const bool mouse_press = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    bool hovered = ImGui::ItemHoverable(bbox, id);
    bool temp_input_is_active = ImGui::TempInputIsActive(id);
    if (!temp_input_is_active)
    {
        const bool focus_requested = ImGui::FocusableItemRegister(window, id);
        if (focus_requested || (hovered && mouse_press) )
        {
            ImGui::SetActiveID(id, window);
            ImGui::SetFocusID(id, window);
            ImGui::FocusWindow(window);
        }
    }
    else
        return false;

    const ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const float _h_space = style.WindowPadding.x;
    ImVec4 bg_color = hovered ? style.Colors[ImGuiCol_FrameBgHovered] : style.Colors[ImGuiCol_FrameBg];

    // prepare index
    double x = (mouse_pos_in_canvas.x - _h_space) / (size.x - 2.f * _h_space);
    size_t index = CLAMP( (int) floor(static_cast<double>(MAX_TIMELINE_ARRAY) * x), 0, MAX_TIMELINE_ARRAY);
    char cursor_text[64];
    guint64 time = begin + (index * end) / static_cast<guint64>(MAX_TIMELINE_ARRAY);
    static guint64 removed_flag_time = 0;
    static int removed_flag_type = -1;

    // enter edit if widget is active
    if (ImGui::GetActiveID() == id) {

        bg_color = style.Colors[ImGuiCol_FrameBgActive];

        // keep active area while mouse is pressed
        static bool active = false;
        static size_t previous_index = UINT32_MAX;
        if (mouse_press)
        {
            float val = mouse_pos_in_canvas.y / bbox.GetHeight();
            val = CLAMP( (val * (values_max-values_min)) + values_min, values_min, values_max);

            if (previous_index == UINT32_MAX)
                previous_index = index;

            const size_t left = MIN(previous_index, index);
            const size_t right = MAX(previous_index, index);

            if (edit_mode == 0) {
                static float target_value = values_min;

                // toggle value histo
                if (!active) {
                    target_value = gaps_array[index] > 0.f ? 0.f : 1.f;
                    active = true;
                }

                for (size_t i = left; i < right; ++i)
                    gaps_array[i] = target_value;
            }
            else if (edit_mode == 1) {
                const float target_value =  values_max - val;

                for (size_t i = left; i < right; ++i)
                    lines_array[i] = target_value;

            }
            else if (edit_mode == 2) {
                if (!active) {
                    // remove flag on mouse press
                    if ( tl->isFlagged(time) ) {
                        removed_flag_time = time;
                        removed_flag_type = tl->flagTypeAt(time);
                        tl->removeFlagAt(time);
                    }
                    // add flag on mouse release
                    else
                        active = true;
                }
                else if ( !tl->isFlagged(time) ) {
                    cursor_flag = tl->flagTypeAt(time);;
                }
            }

            previous_index = index;
            array_changed = true;
        }
        // release active widget on mouse release
        else {
            // add flag on mouse release
            if (edit_mode == 2 && active) {
                // exception: if flag was removed at same time, do not add it back
                if ( removed_flag_time != time ) {
                    if (removed_flag_type >= 0)
                        tl->addFlagAt(time, removed_flag_type);
                    else
                        tl->addFlagAt(time, Settings::application.widget.media_player_timeline_flag);
                }
                removed_flag_time = 0;
                removed_flag_type = -1;
            }

            active = false;
            ImGui::ClearActiveID();
            previous_index = UINT32_MAX;
            *released = true;
        }

    }

    // accept drops on timeline plot-histogram
    else if (ImGui::BeginDragDropTarget()) {
        const ImGuiPayload *tmp = ImGui::GetDragDropPayload();
        if (tmp && tmp->IsDataType("DND_TIMELINE") && tmp->Data != nullptr) {

            // get payload data (tested above)
            TimelinePayload *pl = (TimelinePayload *) tmp->Data;

            // fake mouse hovered
            hovered = true;
            cursor_dot = false;

            // dragged onto the timeline : apply changes on local copy
            switch (pl->action) {
            case TimelinePayload::CUT:
                _tl = *tl;
                _tl.cut(time, (bool) pl->argument);
                gaps_array = _tl.gapsArray();
                break;
            case TimelinePayload::CUT_MERGE:
                _tl = *tl;
                _tl.mergeGapstAt(time);
                gaps_array = _tl.gapsArray();
                break;
            case TimelinePayload::CUT_ERASE:
                _tl = *tl;
                _tl.removeGaptAt(time);
                gaps_array = _tl.gapsArray();
                break;
            case TimelinePayload::FADE_IN:
                _tl = *tl;
                _tl.fadeIn(time, pl->timing, (Timeline::FadingCurve) pl->argument);
                lines_array = _tl.fadingArray();
                break;
            case TimelinePayload::FADE_OUT:
                _tl = *tl;
                _tl.fadeOut(time, pl->timing, (Timeline::FadingCurve) pl->argument);
                lines_array = _tl.fadingArray();
                break;
            case TimelinePayload::FADE_IN_OUT:
                _tl = *tl;
                _tl.fadeInOutRange(time, pl->timing, true, (Timeline::FadingCurve) pl->argument);
                lines_array = _tl.fadingArray();
                break;
            case TimelinePayload::FADE_OUT_IN:
                _tl = *tl;
                _tl.fadeInOutRange(time, pl->timing, false, (Timeline::FadingCurve) pl->argument);
                lines_array = _tl.fadingArray();
                break;
            case TimelinePayload::FLAG_ADD:
                _tl = *tl;
                _tl.addFlagAt(time, pl->argument);
                flags_array = _tl.flagsArray();
                break;
            case TimelinePayload::FLAG_REMOVE:
                _tl = *tl;
                _tl.removeFlagAt(time);
                flags_array = _tl.flagsArray();
                break;
            default:
                break;
            }
        }

        // dropped into the timeline : confirm change to timeline
        if (ImGui::AcceptDragDropPayload("DND_TIMELINE", ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
            // copy temporary timeline into given timeline
            *tl = _tl;
            // like a mouse release
            *released = true;
        }
        ImGui::EndDragDropTarget();
    }
    else {
        if ( edit_mode == 2 && tl->isFlagged(time) ) {
            cursor_flag = tl->flagTypeAt(time);;
        }
    }

    // back to draw
    ImGui::SetCursorScreenPos(canvas_pos);

    // plot gaps (with frame)
    ImGui::PushStyleColor(ImGuiCol_FrameBg, bg_color);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, style.Colors[ImGuiCol_ModalWindowDimBg]); // a dark color
    char buf[128];
    snprintf(buf, 128, "##Histo%s", label);
    ImGui::PlotHistogram(buf, gaps_array, MAX_TIMELINE_ARRAY, 0, NULL, values_min, values_max, size);
    ImGui::PopStyleColor(2);

    // back to draw
    ImGui::SetCursorScreenPos(canvas_pos);

    // plot lines (transparent background)
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0,0,0,0));
    snprintf(buf, 128, "##Lines%s", label);
    ImGui::PlotLines(buf, lines_array, MAX_TIMELINE_ARRAY, 0, NULL, values_min, values_max, size);
    ImGui::PopStyleColor(1);

    // back to draw
    ImGui::SetCursorScreenPos(canvas_pos);

    // plot flags (transparent background)
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, style.Colors[ImGuiCol_TabActive]); // cursor color
    snprintf(buf, 128, "##Flags%s", label);
    ImGui::PlotHistogram(buf, flags_array, MAX_TIMELINE_ARRAY, 0, NULL, values_min, values_max, size);
    ImGui::PopStyleColor(2);

    // draw the cursor
    if (hovered) {

        ImFormatString(cursor_text, IM_ARRAYSIZE(cursor_text), "%s",
                       GstToolkit::time_to_string(time).c_str());

        // prepare color and text
        const ImU32 cur_color = ImGui::GetColorU32(ImGuiCol_CheckMark);
        ImGui::PushStyleColor(ImGuiCol_Text, cur_color);
        ImVec2 label_size = ImGui::CalcTextSize(cursor_text, NULL);

        // render cursor depending on action
        mouse_pos_in_canvas.x = CLAMP(mouse_pos_in_canvas.x, _h_space, size.x - _h_space);
        ImVec2 cursor_pos = canvas_pos;
        if (cursor_dot) {
            cursor_pos = cursor_pos + mouse_pos_in_canvas;
            window->DrawList->AddCircleFilled( cursor_pos, 3.f, cur_color, 8);
        }
        else if (cursor_flag >= 0) {
            cursor_pos = cursor_pos + ImVec2(mouse_pos_in_canvas.x, 12.f);
            window->DrawList->AddLine( cursor_pos, cursor_pos + ImVec2(0.f, size.y - 8.f), cur_color);
            _drawIcon(cursor_pos - ImVec2(2.f, 1.f), 11 + cursor_flag, 6, true, window);
        }
        else {
            cursor_pos = cursor_pos + ImVec2(mouse_pos_in_canvas.x, 4.f);
            window->DrawList->AddLine( cursor_pos, cursor_pos + ImVec2(0.f, size.y - 8.f), cur_color);
        }

        // draw text
        cursor_pos.y = canvas_pos.y + size.y - label_size.y - 1.f;
        if (mouse_pos_in_canvas.x > label_size.x * 1.5f + 2.f * _h_space)
            cursor_pos.x -= label_size.x + _h_space;
        else
            cursor_pos.x += _h_space + style.WindowPadding.x;
        ImGui::RenderTextClipped(cursor_pos, cursor_pos + label_size, cursor_text, NULL, &label_size);

        ImGui::PopStyleColor(1);
    }

    return array_changed;
}

bool TimelineSlider (const char* label, guint64 *time, TimeInterval *flag, Timeline *tl,
                     const std::vector<GstClockTime> &segments, const float width)
{
    // get window
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;

    // get style & id
    const ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const float fontsize = g.FontSize;
    const ImGuiID id = window->GetID(label);

    //
    // PREPARE data structures
    //

    // widget bounding box
    const float height = 2.f * (fontsize + style.FramePadding.y);
    ImVec2 pos = window->DC.CursorPos;
    ImVec2 size = ImVec2(width, height);
    ImRect bbox(pos, pos + size);
    ImGui::ItemSize(size, style.FramePadding.y);
    if (!ImGui::ItemAdd(bbox, id))
        return false;

    // cursor size
    const float cursor_width = 0.5f * fontsize;

    // TIMELINE is inside the bbox, in a slightly smaller bounding box
    ImRect timeline_bbox(bbox);
    timeline_bbox.Expand( ImVec2() - style.FramePadding );

    // SLIDER is inside the timeline
    ImRect slider_bbox( timeline_bbox.GetTL() + ImVec2(-cursor_width + 2.f, cursor_width + 4.f ), timeline_bbox.GetBR() + ImVec2( cursor_width - 2.f, 0.f ) );

    // units conversion: from time to float (calculation made with higher precision first)
    float time_ = static_cast<float> ( static_cast<double>(*time) / static_cast<double>(tl->duration()) );

    //
    // GET INPUT
    //

    // read user input from system
    bool left_mouse_press = false;
    bool hovered = ImGui::ItemHoverable(bbox, id);
    bool temp_input_is_active = ImGui::TempInputIsActive(id);

    if (!temp_input_is_active)
    {
        const bool focus_requested = ImGui::FocusableItemRegister(window, id);
        left_mouse_press = hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (focus_requested || left_mouse_press || g.NavActivateId == id || g.NavInputId == id)
        {
            ImGui::SetActiveID(id, window);
            ImGui::SetFocusID(id, window);
            ImGui::FocusWindow(window);
        }
    }

    //
    // BACKGROUND
    //

    // Render the bounding box
    const ImU32 frame_col = ImGui::GetColorU32(g.ActiveId == id ? ImGuiCol_FrameBgActive : g.HoveredId == id ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    ImGui::RenderFrame(bbox.Min, bbox.Max, frame_col, true, style.FrameRounding);

    // render the timeline
    ImGuiToolkit::RenderTimeline(timeline_bbox.Min, timeline_bbox.Max, tl->begin(), tl->end(), tl->step());

    //
    // SEGMENTS (of split media) : vertical line at the beginning of each segment
    //
    const ImU32 segment_col = IM_COL32(255, 255, 255, 110);
    for (const GstClockTime &segment_time : segments) {
        if (segment_time <= tl->begin() || segment_time >= tl->end())
            continue;
        float segment_pos_ = static_cast<float> ( static_cast<double>(segment_time - tl->begin()) / static_cast<double>(tl->duration()) );
        float x = ImLerp(timeline_bbox.Min.x, timeline_bbox.Max.x, segment_pos_);
        window->DrawList->AddLine(ImVec2(x, timeline_bbox.Min.y), ImVec2(x, timeline_bbox.Max.y), segment_col, 3.f);
    }

    //
    // FLAGS
    //
    int index = 0;
    bool flag_pressed = false;
    const TimeIntervalSet flags = tl->flags();
    for (const auto &flag_Interval : flags) {

        // set position in screen corresponding to flag time
        GstClockTime flag_time = flag_Interval.midpoint();
        float flag_pos_ = static_cast<float> ( static_cast<double>(flag_time - tl->begin()) / static_cast<double>(tl->duration()) );
        ImVec2 draw_pos = ImLerp(timeline_bbox.GetTL(), timeline_bbox.GetTR(), flag_pos_);
        draw_pos -= ImVec2(2.f, -3.f);

        // simulate Button behavior : if mouse hovering flag and mouse pressed
        ImRect bb(draw_pos, draw_pos + ImVec2(ImGui::GetTextLineHeightWithSpacing(), ImGui::GetTextLineHeightWithSpacing()));
        bool hovered = ImGui::ItemHoverable(bb, id);
        if (hovered && left_mouse_press) {
            flag_pressed = true;
            *flag = flag_Interval;
            ImGui::MarkItemEdited(id);
        }

        // icon depends on flag type & color on hovered
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetColorU32(ImGuiCol_NavHighlight) );
        _drawIcon(draw_pos, 11 + flag_Interval.type, 6, hovered, window);
        ImGui::PopStyleColor();

        // show time when hovering
        if (hovered)
            ImGui::SetTooltip(ICON_FA_FLAG " %d (%s)", index, GstToolkit::time_to_string(flag_time).c_str());

        ++index;
    }

    //
    // CURSOR
    //
    bool cursor_pressed = false;
    ImRect grab_slider_bb;
    ImU32 grab_slider_color = ImGui::GetColorU32(ImGuiCol_SliderGrab);

    if (!flag_pressed)
    {
        float time_slider = time_ * 10.f; // x 10 precision on grab
        float time_zero = 0.f;
        float time_end = 10.f;
        cursor_pressed = ImGui::SliderBehavior(slider_bbox, id, ImGuiDataType_Float, &time_slider, &time_zero,
                                                &time_end, "%.2f", 1.f, ImGuiSliderFlags_None, &grab_slider_bb);

        if (cursor_pressed){

            *time = static_cast<guint64> ( 0.1 * static_cast<double>(time_slider) * static_cast<double>(tl->duration()) );
            if (tl->first() != GST_CLOCK_TIME_NONE)
                *time -= tl->first();
            grab_slider_color = ImGui::GetColorU32(ImGuiCol_SliderGrabActive);

            ImGui::MarkItemEdited(id);
        }

    }

    // draw slider grab handle
    if (grab_slider_bb.Max.x > grab_slider_bb.Min.x) {
        window->DrawList->AddRectFilled(grab_slider_bb.Min, grab_slider_bb.Max, grab_slider_color, style.GrabRounding);
    }

    // draw the cursor
    pos = ImLerp(timeline_bbox.GetTL(), timeline_bbox.GetTR(), time_) - ImVec2(cursor_width, 2.f);
    ImGui::RenderArrow(window->DrawList, pos, ImGui::GetColorU32(ImGuiCol_SliderGrab), ImGuiDir_Up);

    return cursor_pressed;
}


std::list< std::pair<float, guint64> > DrawTimeline(const char* label, Timeline *timeline, guint64 time,
                                                    double width_ratio, float height)
{
    std::list< std::pair<float, guint64> > ret;

    // get window
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return ret;

    // get style & id
    const ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const float fontsize = g.FontSize;
    const ImGuiID id = window->GetID(label);

    //
    // FIRST PREPARE ALL data structures
    //

    // fixed elements of timeline
    float *lines_array = timeline->fadingArray();
    float *flags_array = timeline->flagsArray();
    const guint64 duration = timeline->sectionsDuration();
    TimeIntervalSet se = timeline->sections();
    const ImVec2 timeline_size( static_cast<float>( static_cast<double>(duration) * width_ratio ), 2.f * fontsize);

    // widget bounding box
    const ImVec2 frame_pos = window->DC.CursorPos;
    const ImVec2 frame_size( timeline_size.x + 2.f * style.FramePadding.x, height);
    const ImRect bbox(frame_pos, frame_pos + frame_size);
    ImGui::ItemSize(frame_size, style.FramePadding.y);
    if (!ImGui::ItemAdd(bbox, id))
        return ret;

    // capture hover to avoid tooltip on plotlines
    ImGui::ItemHoverable(bbox, id);

    // cursor size
    const float cursor_width = 0.5f * fontsize;

    // TIMELINE is inside the bbox, at the bottom
    const ImVec2 timeline_pos = frame_pos + ImVec2(style.FramePadding.x, frame_size.y - timeline_size.y -style.FramePadding.y);
    const ImRect timeline_bbox( timeline_pos, timeline_pos + timeline_size);

    // PLOT of opacity is inside the bbox, at the top
    const ImVec2 plot_pos = frame_pos + style.FramePadding;
    const ImRect plot_bbox( plot_pos, plot_pos + ImVec2(timeline_size.x, frame_size.y - 4.f * style.FramePadding.y - timeline_size.y -1));

    //
    // THIRD RENDER
    //

    // Render the bounding box frame
    ImGui::RenderFrame(bbox.Min, bbox.Max, ImGui::GetColorU32(ImGuiCol_FrameBgActive), true, style.FrameRounding);

    // loop over sections of sources' timelines
    guint64 d = 0;
    guint64 e = 0;
    ImVec2 section_bbox_min = timeline_bbox.Min;
    for (auto section = se.begin(); section != se.end(); ++section) {

        // increment duration to adjust horizontal position
        d += section->duration();
        e = section->end;
        const float percent = static_cast<float>(d) / static_cast<float>(duration) ;
        ImVec2 section_bbox_max = ImLerp(timeline_bbox.GetBL(), timeline_bbox.GetBR(), percent);

        // adjust bbox of section and render a timeline
        ImRect section_bbox(section_bbox_min, section_bbox_max);
        // render the timeline
        ImGuiToolkit::RenderTimeline(section_bbox_min, section_bbox_max,
            section->begin, section->end, timeline->step());

        //
        // FLAGS
        //
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 0.f));
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetColorU32(ImGuiCol_Button) );
        const TimeIntervalSet flags = timeline->flags();
        for (const auto &flag_Interval : flags) {

            // set position in screen corresponding to flag time
            GstClockTime flag_time = flag_Interval.midpoint();
            float flag_pos_ = static_cast<float> ( static_cast<double>(flag_time - timeline->begin()) / static_cast<double>(timeline->duration()) );
            ImVec2 draw_pos = ImLerp(timeline_bbox.GetTL(), timeline_bbox.GetTR(), flag_pos_);
            draw_pos -= ImVec2(2.f, -3.f);

            // icon depends on flag type & color on hovered
            _drawIcon(draw_pos, 11 + flag_Interval.type, 6, true, window);
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(1);

        // draw the cursor
        float time_ = static_cast<float> ( static_cast<double>(time - section->begin) / static_cast<double>(section->duration()) );
        if ( time_ > -FLT_EPSILON && time_ < 1.f ) {
            ImVec2 pos = ImLerp(section_bbox.GetTL(), section_bbox.GetTR(), time_) - ImVec2(cursor_width, 2.f);
            ImGui::RenderArrow(window->DrawList, pos, ImGui::GetColorU32(ImGuiCol_SliderGrab), ImGuiDir_Up);
        }

        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.f, 0.f));

        // draw plot of lines
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0,0,0,0));
        ImGui::SetCursorScreenPos(ImVec2(section_bbox_min.x, plot_bbox.Min.y));
        // find the index in timeline array of the section start time
        size_t i = timeline->fadingIndexAt(section->begin);
        // number of values is the index after end time of section (+1), minus the start index
        size_t values_count = 1 + timeline->fadingIndexAt(section->end) - i;
        ImGui::PlotLines("##linessection", lines_array + i, values_count,
            0, NULL, 0.f, 1.f,
            ImVec2(section_bbox.GetWidth(), plot_bbox.GetHeight()));
        ImGui::PopStyleColor(1);

        // back to draw
        ImGui::SetCursorScreenPos(ImVec2(section_bbox_min.x, plot_bbox.Min.y));

        // plot flags (transparent background)
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0,0,0,0));
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, style.Colors[ImGuiCol_TabActive]); // cursor color
        ImGui::PlotHistogram("##flagssection", flags_array, MAX_TIMELINE_ARRAY,
            0, NULL, 0.f, 1.f,
            ImVec2(section_bbox.GetWidth(), plot_bbox.GetHeight()));
        ImGui::PopStyleColor(2);

        ImGui::PopStyleVar(1);

        // detect if there was a gap before
        if (i > 0)
            window->DrawList->AddRectFilled(ImVec2(section_bbox_min.x -2.f, plot_bbox.Min.y), ImVec2(section_bbox_min.x + 2.f, plot_bbox.Max.y), ImGui::GetColorU32(ImGuiCol_TitleBg));

        ret.push_back( std::pair<float, guint64>(section_bbox_min.x,section->begin ) );
        ret.push_back( std::pair<float, guint64>(section_bbox_max.x,section->end ) );

        // iterate: next bbox of section starts at end of current
        section_bbox_min.x = section_bbox_max.x;
    }

    // detect if there is a gap after
    if (e < timeline->duration())
        window->DrawList->AddRectFilled(ImVec2(section_bbox_min.x -2.f, plot_bbox.Min.y), ImVec2(section_bbox_min.x + 2.f, plot_bbox.Max.y), ImGui::GetColorU32(ImGuiCol_TitleBg));

    return ret;
}

void SourceControlWindow::RenderSelection(size_t i)
{
    ImVec2 top = ImGui::GetCursorScreenPos();
    ImVec2 rendersize = ImGui::GetContentRegionAvail() - ImVec2(0, buttons_height_ + scrollbar_);
    ImVec2 bottom = ImVec2(top.x, top.y + rendersize.y + v_space_);

    selection_ = Mixer::manager().session()->getOrderedList(Mixer::manager().session()->getBatch(i));
    int numsources = selection_.size();

    // no source selected
    if (numsources < 1)
    {
        ///
        /// Centered text
        ///
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.6, 0.6, 0.6, 0.5f));
        ImVec2 center = rendersize * ImVec2(0.5f, 0.5f);
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_ITALIC);
        center.x -= ImGui::GetTextLineHeight() * 2.f;
        ImGui::SetCursorScreenPos(top + center);
        ImGui::Text("Empty selection");
        ImGui::PopFont();
        ImGui::PopStyleColor(1);
    }
    else {
        ///
        /// Sources LIST
        ///
        ///

        // get max duration and max frame width
        GstClockTime maxduration = 0;
        std::list<guint64> durations;
        float maxframewidth = 0.f;
        for (auto source = selection_.begin(); source != selection_.end(); ++source) {
            // collect durations of all media sources
            MediaSource *ms = dynamic_cast<MediaSource *>(*source);
            if (ms != nullptr && !ms->mediaplayer()->singleFrame())
                durations.push_back(static_cast<guint64>(static_cast<double>(ms->mediaplayer()->timeline()->sectionsDuration()) / fabs(ms->mediaplayer()->playSpeed())));
            // compute the displayed width of frames of this source, and keep the max to align afterwards
            float w = 1.5f * timeline_height_ * (*source)->frame()->aspectRatio();
            if ( w > maxframewidth)
                maxframewidth = w;
        }
        if (durations.size()>0) {
            durations.sort();
            durations.unique();
            maxduration = durations.back();
        }

        // compute the ratio for timeline rendering : width (pixel) per time unit (ms)
        const float w = rendersize.x -maxframewidth - 3.f * h_space_ - scrollbar_;
        const double width_ratio = static_cast<double>(w) / static_cast<double>(maxduration);

        // draw list in a scroll area
        ImGui::BeginChild("##v_scroll2", rendersize, false);
        {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, v_space_));

            // draw play time scale if a duration is set
            if (maxduration > 0) {
                ImGui::SetCursorPos(ImGui::GetCursorPos() + ImVec2( maxframewidth + h_space_, 0));
                DrawTimeScale("##timescale", maxduration, width_ratio);
            }

            // loop over all sources
            SourceList selection_sources = selection_;
            ///
            /// First pass: loop over media sources only (with timeline)
            ///
            for (auto source = selection_sources.begin(); source != selection_sources.end();  ) {

                // get media source
                MediaSource *ms = dynamic_cast<MediaSource *>(*source);
                if (ms == nullptr || ms->mediaplayer()->singleFrame()) {
                    // leave the source in the list and continue
                    ++source;
                    continue;
                }

                // ok, get the media player of the media source
                MediaPlayer *mp = ms->mediaplayer();

                ///
                /// Source Image Button
                ///
                ImVec2 image_top = ImGui::GetCursorPos();
                const ImVec2 framesize(1.5f * timeline_height_ * (*source)->frame()->aspectRatio(), 1.5f * timeline_height_);
                int action = SourceButton(*source, framesize);
                if (action > 1) {
                    (*source)->play( ! (*source)->playing() );
                    Action::manager().store((*source)->playing() ? "Source Play" : "Source Pause" );
                }
                else if (action > 0)
                    UserInterface::manager().showSourceEditor(*source);

                // icon and text below thumbnail
                ImGuiToolkit::PushFont(ImGuiToolkit::FONT_MONO);
                ImGuiToolkit::Icon( (*source)->icon().x, (*source)->icon().y);
                if ((*source)->playable()) {
                    ImGui::SameLine(ImGui::GetTextLineHeight(), 0);
                    ImGui::Text(" %s", GstToolkit::time_to_string((*source)->playtime()).c_str() );
                    ImGui::SameLine(framesize.x - ImGui::GetTextLineHeightWithSpacing());
                    if ( mp->syncToMetronome() > Metronome::SYNC_NONE )
                        ImGuiToolkit::Icon( mp->syncToMetronome() > Metronome::SYNC_BEAT ? 7 : 6, 13);

                }
                ImGui::PopFont();

                // start to draw timeline aligned at maximum frame width + horizontal space
                ImVec2 pos = image_top + ImVec2( maxframewidth + h_space_, 0);
                ImGui::SetCursorPos(pos);

                // draw the mediaplayer's timeline, with the indication of cursor position
                // NB: use the same width/time ratio for all to ensure timing vertical correspondance

                // TODO : if (mp->syncToMetronome() > Metronome::SYNC_NONE)
                DrawTimeline("##timeline_mediaplayer", mp->timeline(), mp->position(),
                             width_ratio / fabs(mp->playSpeed()), framesize.y);

                if ( w > maxframewidth ) {

                    // next icon buttons are small
                    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(3.f, 3.f));

                    // next buttons sub id
                    ImGui::PushID( static_cast<int>(mp->id()));

                    // display play speed
                    ImGui::SetCursorPos(pos + ImVec2( 0.f, framesize.y + v_space_));
                    ImGui::Text(UNICODE_MULTIPLY " %.2f", mp->playSpeed());
                    // if not 1x speed, offer to reset
                    if ( fabs( fabs(mp->playSpeed()) - 1.0 ) > EPSILON ) {
                        ImGui::SameLine(0,h_space_);
                        if (ImGuiToolkit::ButtonIcon(ICON_VI_SPEED_RESET, "Reset speed"))
                            mp->setPlaySpeed( 1.0 );
                    }

                    // if more than one duration of media players, add buttons to adjust
                    if (durations.size() > 1)
                    {
                        for (auto d = durations.crbegin(); d != durations.crend(); ++d) {

                            // next buttons sub id
                            ImGui::PushID( static_cast<int>(*d));

                            // calculate position of icons
                            double x = static_cast<double>(*d) * width_ratio;
                            ImGui::SetCursorPos(pos + ImVec2( static_cast<float>(x) - 2.f, framesize.y + v_space_) );
                            // depending on position relative to media play duration, offer corresponding action
                            double secdur = static_cast<double>(mp->timeline()->sectionsDuration());
                            guint64 playdur = static_cast<guint64>( secdur / fabs(mp->playSpeed()) );
                            // last icon in the timeline
                            if ( playdur == (*d) ) {
                                // not the minimum duration :
                                if (playdur > durations.front() ) {
                                    // offer to speed up or slow down [<>]
                                    if (playdur < durations.back() ) {
                                        if ( ImGuiToolkit::ButtonIcon(ICON_VI_DURATION_FASTER_SLOWER, "Adjust duration") ) {
                                            auto prev = d;
                                            prev--;
                                            selection_target_slower_ = SIGN(mp->playSpeed()) * secdur / static_cast<double>(*prev);
                                            auto next = d;
                                            next++;
                                            selection_target_faster_ = SIGN(mp->playSpeed()) * secdur / static_cast<double>(*next);
                                            selection_mediaplayer_ = mp;
                                            selection_context_menu_ = true;
                                        }
                                    }
                                    // offer to speed up [< ]
                                    else if ( ImGuiToolkit::ButtonIcon(ICON_VI_DURATION_FASTER, "Adjust duration") ) {
                                        auto next = d;
                                        next++;
                                        selection_target_faster_ = SIGN(mp->playSpeed()) * secdur / static_cast<double>(*next);
                                        selection_target_slower_ = 0.0;
                                        selection_mediaplayer_ = mp;
                                        selection_context_menu_ = true;
                                    }
                                }
                                // minimum duration : offer to slow down [ >]
                                else if ( ImGuiToolkit::ButtonIcon(ICON_VI_DURATION_SLOWER, "Adjust duration") ) {
                                    selection_target_faster_ = 0.0;
                                    auto prev = d;
                                    prev--;
                                    selection_target_slower_ = SIGN(mp->playSpeed()) * secdur / static_cast<double>(*prev);
                                    selection_mediaplayer_ = mp;
                                    selection_context_menu_ = true;
                                }
                            }
                            // middle buttons : offer to cut at this position
                            else if ( playdur > (*d) ) {
                                char text_buf[256];
                                GstClockTime cutposition = mp->timeline()->sectionsTimeAt( (*d) * fabs(mp->playSpeed()) );
                                ImFormatString(text_buf, IM_ARRAYSIZE(text_buf), "Cut at %s",
                                               GstToolkit::time_to_string(cutposition, GstToolkit::TIME_STRING_MINIMAL).c_str());

                                if ( ImGuiToolkit::ButtonIcon(ICON_VI_TIMELINE_CUT, text_buf) ) {
                                    if ( mp->timeline()->cut(cutposition, false, true) ) {
                                        std::ostringstream info;
                                        info << BaseToolkit::transliterate( SystemToolkit::base_filename( mp->filename() ) ) << ": Timeline " <<text_buf;
                                        Action::manager().store(info.str());
                                    }
                                }
                            }

                            ImGui::PopID();
                        }
                    }
                    // special case when all media players are (cut to) the same size
                    else if ( durations.size() > 0) {

                        // calculate position of icon
                        double x = static_cast<double>(durations.front()) * width_ratio;
                        ImGui::SetCursorPos(pos + ImVec2( static_cast<float>(x) - 2.f, framesize.y + v_space_) );

                        // offer only to adjust size by removing ending gap
                        if ( mp->timeline()->gapAt( mp->timeline()->end() ) ) {
                            if ( ImGuiToolkit::ButtonIcon(ICON_VI_GAP_REMOVE_END, "Remove end gap" )){
                                if ( mp->timeline()->removeGaptAt(mp->timeline()->end()) ) {
                                    std::ostringstream info;
                                    info << BaseToolkit::transliterate( SystemToolkit::base_filename( mp->filename() ) ) << ": Timeline Remove end gap";
                                    Action::manager().store(info.str());
                                }
                            }
                        }
                    }

                    ImGui::PopStyleVar();
                    ImGui::PopID();
                }

                // next line position
                ImGui::SetCursorPos(image_top + ImVec2(0, 2.0f * timeline_height_ + 2.f * v_space_));

                // next source
                source = selection_sources.erase(source);
            }

            ImGui::Spacing();

            ///
            /// Second pass: loop over remaining sources (no timeline)
            ///
            ImGui::Columns( MAX( 1, MIN( int(ceil(w / 250.f)), (int)selection_sources.size()) ), "##selectioncolumns", false);
            for (auto source = selection_sources.begin(); source != selection_sources.end(); ++source) {
                ///
                /// Source Image Button
                ///
                const ImVec2 framesize(1.5f * timeline_height_ * (*source)->frame()->aspectRatio(), 1.5f * timeline_height_);
                int action = SourceButton(*source, framesize);
                if (action > 1) {
                    (*source)->play( ! (*source)->playing() );
                    Action::manager().store((*source)->playing() ? "Source Play" : "Source Pause" );
                }
                else if (action > 0)
                    UserInterface::manager().showSourceEditor(*source);

                // icon and text below thumbnail
                ImGuiToolkit::PushFont(ImGuiToolkit::FONT_MONO);
                ImGuiToolkit::Icon( (*source)->icon().x, (*source)->icon().y);
                if ((*source)->playable()) {
                    ImGui::SameLine(ImGui::GetTextLineHeight(), 0);
                    ImGui::Text(" %s", GstToolkit::time_to_string((*source)->playtime()).c_str() );
                }
                ImGui::PopFont();

                // next line position
                ImGui::Spacing();
                ImGui::NextColumn();
            }
            ImGui::Columns(1);

            ImGui::PopStyleVar();
        }
        ImGui::EndChild();

    }

    ///
    /// context menu from actions above
    ///
    RenderSelectionContextMenu();

    ///
    /// Play button bar
    ///
    DrawButtonBar(bottom, rendersize.x);

    ///
    /// Selection of sources
    ///
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.00f, 0.00f, 0.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.14f, 0.14f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.00f, 0.00f, 0.00f, 0.00f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.14f, 0.14f, 0.14f, 0.7f));

    float width_combo = ImGui::GetContentRegionAvail().x - buttons_height_;
    if (width_combo > buttons_width_)
    {
        ImGui::SameLine(0, width_combo -buttons_width_ );
        ImGui::SetNextItemWidth(buttons_width_);
        std::string label = std::string(ICON_FA_CHECK_CIRCLE "  ") + std::to_string(numsources) + ( numsources > 1 ? " sources" : " source");
        if (ImGui::BeginCombo("##SelectionImport", label.c_str()))
        {
            // select all playable sources
            for (auto s = Mixer::manager().session()->begin(); s != Mixer::manager().session()->end(); ++s) {
                if ( !(*s)->failed() ) {
                    std::string label = std::string((*s)->initials()) + " - " + (*s)->name();
                    if (std::find(selection_.begin(),selection_.end(),*s) == selection_.end()) {
                        if (ImGui::MenuItem( label.c_str() , 0, false ))
                            Mixer::manager().session()->addSourceToBatch(*s, i);
                    }
                    else {
                        if (ImGui::MenuItem( label.c_str(), 0, true ))
                            Mixer::manager().session()->removeSourceFromBatch(*s, i);
                    }
                }
            }
            ImGui::EndCombo();
        }
    }

    ImGui::SameLine();
    ImGui::SetCursorPosX(rendersize.x - buttons_height_ / 1.3f);
    if (ImGui::Button(ICON_FA_TRASH)) {
        resetActiveSelection();
        Mixer::manager().session()->deleteBatch(i);
    }
    if (ImGui::IsItemHovered())
        ImGuiToolkit::ToolTip("Delete");

    ImGui::PopStyleColor(4);
}

void SourceControlWindow::RenderSelectionContextMenu()
{
    if (selection_mediaplayer_ == nullptr)
        return;

    if (selection_context_menu_) {
        ImGui::OpenPopup("source_controller_selection_context_menu");
        selection_context_menu_ = false;
    }
    if (ImGui::BeginPopup("source_controller_selection_context_menu"))
    {
        std::ostringstream info;
        info << BaseToolkit::transliterate( SystemToolkit::base_filename( selection_mediaplayer_->filename() ) );

        if ( ImGuiToolkit::MenuItemIcon(ICON_VI_SPEED_ACCELERATE,  ICON_FA_CARET_LEFT " Accelerate", NULL, false, fabs(selection_target_faster_) > 0 )){
            selection_mediaplayer_->setPlaySpeed( selection_target_faster_ );
            info << ": Speed x" << std::setprecision(3) << selection_target_faster_;
            Action::manager().store(info.str());
        }
        if ( ImGuiToolkit::MenuItemIcon(ICON_VI_SPEED_SLOWDOWN,  "Slow down " ICON_FA_CARET_RIGHT, NULL, false, fabs(selection_target_slower_) > 0 )){
            selection_mediaplayer_->setPlaySpeed( selection_target_slower_ );
            info << ": Speed x" << std::setprecision(3) << selection_target_slower_;
            Action::manager().store(info.str());
        }
        if ( selection_mediaplayer_->timeline()->gapAt( selection_mediaplayer_->timeline()->end()) ) {

            if ( ImGuiToolkit::MenuItemIcon(ICON_VI_GAP_REMOVE_END, "Restore ending" )){
                info << ": Restore ending";
                if ( selection_mediaplayer_->timeline()->removeGaptAt(selection_mediaplayer_->timeline()->end()) )
                    Action::manager().store(info.str());
            }

        }
        ImGui::EndPopup();
    }

}

void DrawInspector(uint texture, ImVec2 texturesize, ImVec2 cropsize, ImVec2 origin)
{
    if (Settings::application.source.inspector_zoom > 0 && ImGui::IsWindowFocused())
    {
        // region size is computed with zoom factor from settings
        float region_sz = texturesize.x / Settings::application.source.inspector_zoom;

        // get coordinates of area to zoom at mouse position
        const ImGuiIO& io = ImGui::GetIO();
        float region_x = io.MousePos.x - origin.x - region_sz * 0.5f;
        if (region_x < 0.f)
            region_x = 0.f;
        else if (region_x > texturesize.x - region_sz)
            region_x = texturesize.x - region_sz;

        float region_y = io.MousePos.y - origin.y - region_sz * 0.5f;
        if (region_y < 0.f)
            region_y = 0.f;
        else if (region_y > texturesize.y - region_sz)
            region_y = texturesize.y - region_sz;

        // Tooltip without border and 100% opaque
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f) );
        ImGui::BeginTooltip();

        // compute UV and display image in tooltip
        ImVec2 uv0 = ImVec2((region_x) / cropsize.x, (region_y) / cropsize.y);
        ImVec2 uv1 = ImVec2((region_x + region_sz) / cropsize.x, (region_y + region_sz) / cropsize.y);
        ImVec2 uv2 = ImClamp( uv1, ImVec2(0.f, 0.f), ImVec2(1.f, 1.f));
        uv0 += (uv2-uv1);
        ImGui::Image((void*)(intptr_t)texture, ImVec2(texturesize.x / 3.f, texturesize.x / 3.f), uv0, uv2, ImVec4(1.0f, 1.0f, 1.0f, 1.0f), ImVec4(1.0f, 1.0f, 1.0f, 0.5f));

        ImGui::EndTooltip();
        ImGui::PopStyleVar(3);
    }
}

void SourceControlWindow::DrawSource(Source *s, ImVec2 framesize, ImVec2 top_image, bool withslider, bool withinspector)
{
    if (!s)
        return;

    // 100% opacity for the image (ensure true colors)
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 1.f);

    // pre-draw background with checkerboard pattern
    ImGui::Image((void*)(uintptr_t) UserInterface::manager().checkerboard(), framesize,
                 ImVec2(0,0), ImVec2(framesize.x/CHECKER_RESOLUTION, framesize.y/CHECKER_RESOLUTION));
    // get back to top image corner after draw
    ImGui::SetCursorScreenPos(top_image);

    // pre-calculate cropping areas of source and cropped rendering area
    const glm::vec4 _crop = s->frame()->projectionArea();
    const ImVec2 _cropsize = framesize * ImVec2(0.5f * (_crop[1] - _crop[0]),
                                          0.5f * (_crop[2] - _crop[3]));
    const ImVec2 _croptop = framesize * ImVec2(0.5f * (1.f + _crop[0]),
                                         0.5f * (1.f - _crop[2]) );

    // pre-calculate slider coordinates in rendering area
    ImVec2 slider = framesize * ImVec2(Settings::application.widget.media_player_slider,1.f);

    // draw pre and post-processed parts if necessary
    if ( s->texturePostProcessed() )
    {
        //
        // LEFT of slider  : original texture
        //
        ImGui::Image((void*)(uintptr_t) s->texture(), slider, ImVec2(0.f,0.f), ImVec2(Settings::application.widget.media_player_slider,1.f));

        //
        // RIGHT of slider : post-processed image (after crop and color correction)
        //
        // no overlap of slider with cropped area
        if (slider.x < _croptop.x) {
            // draw cropped area
            ImGui::SetCursorScreenPos( top_image + _croptop );
            ImGui::Image((void*)(uintptr_t) s->frame()->texture(), _cropsize, ImVec2(0.f, 0.f), ImVec2(1.f,1.f));
        }
        // overlap of slider with cropped area (horizontally)
        else if (slider.x < _croptop.x + _cropsize.x ) {
            // compute slider ratio of cropped area
            float cropped_slider = (slider.x - _croptop.x) / _cropsize.x;
            // top x moves with slider
            ImGui::SetCursorScreenPos( top_image + ImVec2(slider.x, _croptop.y) );
            // size is reduced by slider
            ImGui::Image((void*)(uintptr_t) s->frame()->texture(), _cropsize * ImVec2(1.f -cropped_slider, 1.f), ImVec2(cropped_slider, 0.f), ImVec2(1.f,1.f));
        }
        // else : no render of cropped area

        //
        // SLIDER
        //
        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        ImU32 slider_color = ImGui::GetColorU32(ImGuiCol_NavWindowingHighlight);
        if (withslider && !withinspector)
        {
            // user input : move slider horizontally
            ImGui::SetCursorScreenPos(top_image + ImVec2(- 20.f, 0.5f * framesize.y - 20.0f));
            ImGuiToolkit::InvisibleSliderFloat("#media_player_slider2", &Settings::application.widget.media_player_slider, 0.f, 1.f, ImVec2(framesize.x + 40.f, 40.0f) );
            // affordance: cursor change to horizontal arrows
            if (ImGui::IsItemHovered() || ImGui::IsItemFocused()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                slider_color = ImGui::GetColorU32(ImGuiCol_Text);
            }
            // graphical indication of slider
            draw_list->AddCircleFilled(top_image + slider * ImVec2(1.f, 0.5f), 20.f, slider_color, 26);
        }
        // graphical indication of separator (vertical line)
        draw_list->AddLine(top_image + slider * ImVec2(1.f,0.0f), top_image + slider, slider_color, 1);
    }
    // no post-processed to show: draw simple texture
    else {
        ImGui::Image((void *) (uintptr_t) s->frame()->texture(), framesize);
        slider = framesize;
    }

    //
    // Handle mouse clic and hovering on image
    //
    const ImRect bb(top_image, top_image + framesize);
    const ImGuiID id = ImGui::GetCurrentWindow()->GetID("##source-texture");
    bool hovered = false, held = false, pressed = false;
    // the image ignores the mouse over the Previous / Next buttons drawn on top of it
    if (!over_navigation_)
        pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
    // toggle preview on double clic
    if (pressed) {
        // trigger to show preview (will be ignored if not double clic)
        UserInterface::manager().show_preview = UserInterface::PREVIEW_SOURCE;
        // cancel the button behavior to let window move on drag
        ImGui::SetActiveID(0, ImGui::GetCurrentWindow());
        ImGui::SetHoveredID(0);
    }
    // show magnifying glass if hovering and inspector is active
    else if (hovered && withinspector) {
        // different texture to show depending on mouse position of slider
        if (ImGui::IsMouseHoveringRect(top_image, top_image + slider))
            // inspector over left side of slider
            DrawInspector(s->texture(), framesize, framesize, top_image);
        else
            // inspector over right side of slider
            DrawInspector(s->frame()->texture(), framesize, _cropsize, top_image + _croptop);
    }

    // pop ImGuiStyleVar_Alpha
    ImGui::PopStyleVar();
}

ImRect SourceControlWindow::DrawSourceWithSlider(Source *s, ImVec2 top, ImVec2 rendersize, bool with_inspector)
{
    ///
    /// Centered frame
    ///
    FrameBuffer *frame = s->frame();
    ImVec2 framesize = rendersize;
    ImVec2 corner(0.f, 0.f);
    ImVec2 tmp = ImVec2(framesize.y * frame->aspectRatio(), framesize.x / frame->aspectRatio());
    if (tmp.x > framesize.x) {
        //vertically centered, modulo height of font for display of info under frame
        corner.y = MAX( (framesize.y - tmp.y) / 2.f - ImGui::GetStyle().IndentSpacing, 0.f);
        framesize.y = tmp.y;
    }
    else {
        // horizontally centered
        //        corner.x = (framesize.x - tmp.x) - MAX( (framesize.x - tmp.x) / 2.f - ImGui::GetStyle().IndentSpacing, 0.f);
        corner.x = (framesize.x - tmp.x) / 2.f;
        framesize.x = tmp.x;
    }

    ///
    /// Image
    ///
    const ImVec2 top_image = top + corner;
    ImGui::SetCursorScreenPos(top_image);

    // // pre-draw background with checkerboard pattern
    // ImGui::Image((void*)(uintptr_t) UserInterface::manager().checkerboard(), framesize,
    //              ImVec2(0,0), ImVec2(framesize.x/CHECKER_RESOLUTION, framesize.y/CHECKER_RESOLUTION));

    // draw source
    if (s->ready()) {
        ImGui::SetCursorScreenPos(top_image);
        DrawSource(s, framesize, top_image, true, with_inspector);
    }

    return ImRect( top_image, top_image + framesize);
}


int SourceControlWindow::SourceButton(Source *s, ImVec2 framesize)
{
    // returns > 0 if clicked, >1 if clicked on center play/pause button
    int ret = 0;

    // all subsequent buttons are identified under a unique source id
    ImGui::PushID(s->id());

    // Adjust size of font to frame size
    ImGuiToolkit::PushFont(framesize.x > 350.f ? ImGuiToolkit::FONT_LARGE : ImGuiToolkit::FONT_MONO);

    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const float H = ImGui::GetTextLineHeight();
    const ImVec2 frame_top = ImGui::GetCursorScreenPos();
    const ImVec2 frame_center = frame_top +  ImVec2((framesize.x  - H) / 2.f, (framesize.y  - H) / 2.f);
    ImU32 frame_color = ImGui::GetColorU32(ImGuiCol_Text);
    ImU32 icon_color = ImGui::GetColorU32(ImGuiCol_NavWindowingHighlight);

    // 1. draw texture of source
    if (s->ready())
        DrawSource(s, framesize, frame_top);

    // 2. interactive centered button Play / Pause
    if (s->active() && s->playable()) {
        //draw_list->AddText(frame_center, ImGui::GetColorU32(ImGuiCol_Text), SourcePlayIcon(s));
        ImGui::SetCursorScreenPos(frame_center - ImVec2(H * 0.2f, H * 0.2f));
        ImGui::InvisibleButton("##sourcebutton_icon", ImVec2(H * 1.2f, H * 1.2f));
        if (ImGui::IsItemHovered() || ImGui::IsItemActive()){
            frame_color = ImGui::GetColorU32(ImGuiCol_NavWindowingHighlight);
            icon_color  = ImGui::GetColorU32(ImGuiCol_Text);
        }
        if (ImGui::IsItemClicked()) {
            ret = 2;
        }
    }

    // back to draw overlay
    ImGui::SetCursorScreenPos(frame_top + ImVec2(1.f, 0.f) );

    // 3. draw initials in up-left corner
    draw_list->AddText(frame_top + ImVec2(H * 0.2f, H * 0.1f), ImGui::GetColorU32(ImGuiCol_Text), s->initials());

    // 4. interactive surface on whole texture with frame overlay on mouse over
    ImGui::InvisibleButton("##sourcebutton", framesize);
    if (ImGui::IsItemHovered() || ImGui::IsItemClicked())
    {
        // border
        draw_list->AddRect(frame_top, frame_top + framesize - ImVec2(1.f, 0.f), frame_color, 0, 0, 3.f);
        // centered icon in front of dark background
        if (s->active() && s->playable()) {
            draw_list->AddRectFilled(frame_center - ImVec2(H * 0.3f, H * 0.2f),
                                     frame_center + ImVec2(H * 1.1f, H * 1.15f), ImGui::GetColorU32(ImGuiCol_TitleBgCollapsed), 6.f);
            draw_list->AddText(frame_center, icon_color, s->playing() ? ICON_FA_PAUSE : ICON_FA_PLAY);
        }
    }
    if (ImGui::IsItemClicked()) {
        ret = 1;
    }

    // pops
    ImGui::PopFont();
    ImGui::PopID();

    return ret;
}

void SourceControlWindow::RenderSelectedSources()
{
    ImVec2 top = ImGui::GetCursorScreenPos();
    ImVec2 rendersize = ImGui::GetContentRegionAvail() - ImVec2(0, buttons_height_ + scrollbar_);
    ImVec2 bottom = ImVec2(top.x, top.y + rendersize.y + v_space_);

    // get new selection or validate previous list if selection was not updated
    if (Mixer::selection().empty()) {
        if (selection_.empty())
            selection_ = valid_only(Mixer::manager().session()->getOrderedList());
        else
            selection_ = valid_only(Mixer::manager().validate(selection_));
    }
    else
        selection_ = valid_only(Mixer::manager().session()->getOrderedList(Mixer::selection().getCopy()));
    int numsources = selection_.size();

    // no source selected
    if (numsources < 1)
    {
        ///
        /// Centered text
        ///
        ImVec2 center = rendersize * ImVec2(0.5f, 0.5f);
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_ITALIC);
        center.x -= ImGui::GetTextLineHeight() * 2.f;
        ImGui::SetCursorScreenPos(top + center);
        ImGui::TextDisabled("No source to play.");
        ImGui::PopFont();

        ///
        /// Play button bar (automatically disabled)
        ///
        DrawButtonBar(bottom, rendersize.x);

    }
    // single source selected
    else if (numsources < 2)
    {
        ///
        /// Single Source display
        ///
        RenderSingleSource( selection_.front() );
    }
    // Several sources selected
    else {
        ///
        /// Sources grid
        ///
        ImGui::BeginChild("##v_scroll", rendersize, false);
        {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 2.f * v_space_));

            // area horizontal
            rendersize.y -= buttons_height_ + 2.f * v_space_;
            int numcolumns = CLAMP( int(ceil(rendersize.x / rendersize.y)), 1, numsources );
            ImGui::Columns( numcolumns, "##selectiongrid", false);
            float widthcolumn = rendersize.x / static_cast<float>(numcolumns);
            widthcolumn -= scrollbar_;

            // loop over sources in grid
            for (auto source = selection_.begin(); source != selection_.end(); ++source) {
                ///
                /// Source Image Button
                ///
                ImVec2 image_top = ImGui::GetCursorPos();
                ImVec2 framesize(widthcolumn, widthcolumn / (*source)->frame()->aspectRatio());
                int action = SourceButton(*source, framesize);
                if (action > 1) {
                    (*source)->play( ! (*source)->playing() );
                    Action::manager().store((*source)->playing() ? "Source Play" : "Source Pause" );
                }
                else if (action > 0)
                    UserInterface::manager().showSourceEditor(*source);

                // source icon lower left corner
                ImGuiToolkit::PushFont(framesize.x > 350.f ? ImGuiToolkit::FONT_LARGE : ImGuiToolkit::FONT_MONO);
                float h = ImGui::GetTextLineHeightWithSpacing();
                ImGui::SetCursorPos(image_top + ImVec2( h_space_, framesize.y -v_space_ - h ));
                ImGuiToolkit::Icon( (*source)->icon().x, (*source)->icon().y);
                if ((*source)->playable()) {
                    ImGui::SameLine();
                    ImGui::Text(" %s", GstToolkit::time_to_string((*source)->playtime()).c_str() );
                }
                ImGui::PopFont();

                ImGui::Spacing();
                ImGui::NextColumn();
            }

            ImGui::Columns(1);
            ImGui::PopStyleVar();
        }
        ImGui::EndChild();

        ///
        /// Play button bar
        ///
        DrawButtonBar(bottom, rendersize.x);

        ///
        /// Menu to store Selection from current sources
        ///
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.00f, 0.00f, 0.00f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.14f, 0.14f, 0.5f));

        float space = ImGui::GetContentRegionAvail().x;
        float width = buttons_height_;
        std::string label(ICON_FA_PLUS_CIRCLE);
        if (space > buttons_width_) { // enough space to show full button with label text
            label += LABEL_PLAYER_BATCH_ADD;
            width = buttons_width_ - ImGui::GetTextLineHeightWithSpacing();
        }
        ImGui::SameLine(0, space -width);
        ImGui::SetNextItemWidth(width);
        if (ImGui::Button( label.c_str() )) {
            active_selection_ = Mixer::manager().session()->numBatch();
            active_label_ = std::string("Batch #") + std::to_string(active_selection_);
            Mixer::manager().session()->addBatch( ids(selection_) );
        }
        if (space < buttons_width_ && ImGui::IsItemHovered())
            ImGuiToolkit::ToolTip(LABEL_PLAYER_BATCH_ADD);

        ImGui::PopStyleColor(2);
    }

}

void SourceControlWindow::RenderSingleSource(Source *s)
{
    static bool show_overlay_info = false;

    if ( s == nullptr)
        return;

    // in case of a MediaSource
    MediaSource *ms = dynamic_cast<MediaSource *>(s);
    if ( ms != nullptr && ms->playable() ) {
        RenderMediaPlayer( ms );
    }
    else
    {
        ///
        /// Draw centered Image
        ///
        ImVec2 top = ImGui::GetCursorScreenPos();
        ImVec2 rendersize = ImGui::GetContentRegionAvail() - ImVec2(0, buttons_height_ + scrollbar_);
        ImVec2 bottom = ImVec2(top.x, top.y + rendersize.y + v_space_);

        ImRect imgarea = DrawSourceWithSlider(s, top, rendersize, magnifying_glass);

        ///
        /// Info overlays
        ///
        if (!show_overlay_info){
            ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);

            // shadow
            ImGuiContext& g = *GImGui;
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.f, 0.f, 0.f, 0.8f));
            ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(h_space_-1.f, v_space_-1.f + g.Style.FramePadding.y));
            ImGui::Text("%s", s->initials());
            ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(h_space_+1.f, v_space_+1.f + g.Style.FramePadding.y));
            ImGui::Text("%s", s->initials());
            ImGui::PopStyleColor(1);

            // clickable initials
            ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(h_space_, v_space_));
            if (ImGuiToolkit::IconButton(s->initials())){
                Mixer::manager().setCurrentSource(s);
                UserInterface::manager().showPannel(Mixer::manager().indexCurrentSource());
                UserInterface::manager().setSourceInPanel(Mixer::manager().currentSource());
            }
            ImGui::PopFont();
        }
        if (!magnifying_glass) {

            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.f, 0.f, 0.f, 0.8f));
            ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(imgarea.GetWidth() - ImGui::GetTextLineHeightWithSpacing(), v_space_));
            ImGui::Text(ICON_FA_CIRCLE);
            ImGui::PopStyleColor(1);

            ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(imgarea.GetWidth() - ImGui::GetTextLineHeightWithSpacing(), v_space_));
            ImGui::Text(ICON_FA_INFO_CIRCLE);
            show_overlay_info = ImGui::IsItemHovered();
            if (show_overlay_info){
                // fill info string
                s->accept(info_);
                // draw overlay frame and text
                float tooltip_height = 3.f * ImGui::GetTextLineHeightWithSpacing();
                ImGui::GetWindowDrawList()->AddRectFilled(imgarea.GetTL(), imgarea.GetTL() + ImVec2(imgarea.GetWidth(), tooltip_height), IMGUI_COLOR_OVERLAY);
                ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(h_space_, v_space_));
                ImGui::Text("%s", info_.str().c_str());
                // special case Streams: print framerate
                StreamSource *sts = dynamic_cast<StreamSource*>(s);
                if (sts && s->playing()) {
                    ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(imgarea.GetWidth() - 1.5f * buttons_height_, 0.5f * tooltip_height));
                    ImGui::Text("%.1f Hz", sts->stream()->updateFrameRate());
                }
            }
            else
                // make sure next ItemHovered refreshes the info_
                info_.reset();
        }

        ///
        /// icon & timing in lower left corner
        ///
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);
        ImGui::SetCursorScreenPos(bottom + ImVec2(h_space_, -ImGui::GetTextLineHeightWithSpacing() - h_space_ ));
        ImGuiToolkit::Icon( s->icon().x, s->icon().y);
        ImGui::SameLine();
        ImGui::Text("%s", s->playable() ? GstToolkit::time_to_string(s->playtime()).c_str() : " " );
        ImGui::PopFont();

        ///
        /// Next / Previous buttons
        ///
        // only if there is somewhere to navigate
        if (canNavigate()) {
            ImGui::SetCursorScreenPos(bottom +
                ImVec2(rendersize.x -2.f * ImGui::GetTextLineHeightWithSpacing() - h_space_,
                    -ImGui::GetTextLineHeightWithSpacing() - 2.f * h_space_ ));
            const ImVec2 nav_min = ImGui::GetCursorScreenPos();
            if ( ImGuiToolkit::IconButton( 9, 0 , "Previous", "Shift+Tab") )
                Mixer::manager().setCurrentPrevious();
            ImGui::SameLine(0, 0);
            if ( ImGuiToolkit::IconButton( 8, 0 , "Next", "Tab") )
                Mixer::manager().setCurrentNext();
            over_navigation_next_ = ImGui::IsMouseHoveringRect(nav_min, ImGui::GetItemRectMax(), false);
        }

        ///
        /// Play button bar
        ///
        DrawButtonBar(bottom, rendersize.x);

        ///
        /// Special possibly : selected a media source that is not playable
        /// then offer to make it playable by adding a timeline
        ///
        if ( ms != nullptr )
        {
            if (ms->mediaplayer()->isImage()) {

                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.00f, 0.00f, 0.00f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.14f, 0.14f, 0.5f));

                float space = ImGui::GetContentRegionAvail().x;
                float width = buttons_height_ ;
                if (space > buttons_width_)
                    width = buttons_width_ - ImGui::GetTextLineHeightWithSpacing();
                ImGui::SameLine(0, space -width);
                ImGui::SetNextItemWidth(width);
                if (ImGuiToolkit::ButtonIcon( ICON_VI_TIMELINE_ADD, LABEL_PLAYER_TIMELINE_ADD, true, space > buttons_width_ )) {

                    // activate mediaplayer
                    mediaplayer_active_ = ms->mediaplayer();

                    // set timeline to default 1 second
                    Timeline tl;
                    TimeInterval interval(0, GST_SECOND);
                    // set fixed framerate to 25 FPS
                    tl.setTiming( interval, 40 * GST_MSECOND);
                    mediaplayer_active_->setTimeline(tl);

                    // set to play
                    mediaplayer_active_->play(true);

                    // re-open the image with a timeline
                    mediaplayer_active_->reopen();

                    // open dialog to set duration
                    mediaplayer_set_duration_ = 2;
                }

                ImGui::PopStyleColor(2);
            }
        }
        ///
        ///  Not a media source, but playable source
        ///  Offer context menu if it is a Stream source
        ///
        else if ( s->active() && s->playable() ) {

            static uint counter_menu_timeout = 0;

            ImGui::SameLine();
            ImGui::SetCursorPosX(rendersize.x - buttons_height_ / 1.4f);
            if (ImGuiToolkit::IconButton(ICON_VI_MENU_OPTIONS) || ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
                counter_menu_timeout=0;
                ImGui::OpenPopup( "MenuStreamOptions" );
            }

            if (ImGui::BeginPopup( "MenuStreamOptions" ))
            {
                if (ImGui::MenuItem(ICON_FA_REDO_ALT "  Reload"))
                    s->reload();
                // NB: ss is playable (tested above), and thus ss->stream() is not null
                bool option = s->replayOnDeactivate();
                if (ImGui::MenuItem(ICON_FA_SNOWFLAKE "  Restart on deactivation", NULL, &option ))
                    s->setReplayOnDeactivate(option);
                if (ImGui::IsWindowHovered())
                    counter_menu_timeout=0;
                else if (++counter_menu_timeout > 10)
                    ImGui::CloseCurrentPopup();

                ImGui::EndPopup();
            }
        }
    }
}


void DragButtonIcon(int i, int j, const char *tooltip, TimelinePayload payload)
{
    ImGuiToolkit::ButtonIcon(i, j, tooltip);
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
        // _payload.action = TimelinePayload::FADE_OUT_IN;
        // _payload.timing = d * GST_MSECOND;
        // _payload.argument = Timeline::FADING_SMOOTH;
        ImGui::SetDragDropPayload("DND_TIMELINE", &payload, sizeof(TimelinePayload));
        ImGuiToolkit::Icon(i, j);
        ImGui::EndDragDropSource();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetMouseCursor(7);   // ImGuiMouseCursor_Hand
}

void SourceControlWindow::RenderMediaPlayer(MediaSource *ms)
{
    ImGuiContext& g = *GImGui;
    static bool show_overlay_info = false;
    static std::vector< std::pair<int,int> > editmode_icon = { {ICON_VI_TOOL_CUT}, {ICON_VI_TOOL_FADE}, {ICON_VI_FLAG_STOP} };
    editmode_icon[2] = { Settings::application.widget.media_player_timeline_flag + 11, 6 };
    static std::vector< std::string > editmode_tooltip = { "Cutting tool", "Fading tool", "Flag tool" };

    mediaplayer_active_ = ms->mediaplayer();

    // for action manager
    std::ostringstream oss;
    oss << BaseToolkit::transliterate( SystemToolkit::base_filename( mediaplayer_active_->filename() ) );

    // for draw
    const float slider_zoom_width = timeline_height_ / 2.f;
    ImDrawList* draw_list = ImGui::GetWindowDrawList();

    ///
    /// Draw centered Image
    ///
    const ImVec2 top = ImGui::GetCursorScreenPos();
    const ImVec2 rendersize = ImGui::GetContentRegionAvail() - ImVec2(0, mediaplayer_height_);
    ImVec2 bottom = ImVec2(top.x, top.y + rendersize.y + 2.f * v_space_ - 0.5f * scrollbar_);

    ImRect imgarea = DrawSourceWithSlider(ms, top, rendersize, magnifying_glass);

    ///
    /// Info overlays
    ///
    if (!show_overlay_info){
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);

        // shadow
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.f, 0.f, 0.f, 0.8f));
        ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(h_space_-1.f, v_space_-1.f + g.Style.FramePadding.y));
        ImGui::Text("%s", ms->initials());
        ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(h_space_+1.f, v_space_+1.f + g.Style.FramePadding.y));
        ImGui::Text("%s", ms->initials());
        ImGui::PopStyleColor(1);

        // clickable initials
        ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(h_space_, v_space_));
        if (ImGuiToolkit::IconButton(ms->initials())){
            Mixer::manager().setCurrentSource(ms);
            UserInterface::manager().showPannel(Mixer::manager().indexCurrentSource());
            UserInterface::manager().setSourceInPanel(Mixer::manager().currentSource());
        }
        ImGui::PopFont();
    }
    if (!magnifying_glass) {

        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.f, 0.f, 0.f, 0.8f));
        ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(imgarea.GetWidth() - ImGui::GetTextLineHeightWithSpacing(), v_space_));
        ImGui::Text(ICON_FA_CIRCLE);
        ImGui::PopStyleColor(1);

        ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(imgarea.GetWidth() - ImGui::GetTextLineHeightWithSpacing(), v_space_));
        ImGui::Text(ICON_FA_INFO_CIRCLE);
        show_overlay_info = ImGui::IsItemHovered();
        if (show_overlay_info){
            // information visitor
            ms->accept(info_);
            float tooltip_height = 3.f * ImGui::GetTextLineHeightWithSpacing();
            draw_list->AddRectFilled(imgarea.GetTL(), imgarea.GetTL() + ImVec2(imgarea.GetWidth(), tooltip_height), IMGUI_COLOR_OVERLAY);
            ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2(h_space_, v_space_));
            ImGui::Text("%s", info_.str().c_str());

            // Icon to inform audio decoding
            if ( ms->audioFlags() & Source::Audio_enabled ) {
                ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2( imgarea.GetWidth() - 2.f * ImGui::GetTextLineHeightWithSpacing(), 0.35f * tooltip_height));
                ImGui::Text(ICON_FA_VOLUME_UP);
            }

            // Icon to inform hardware decoding
            if ( mediaplayer_active_->decoderName().compare("software") != 0) {
                ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2( imgarea.GetWidth() - ImGui::GetTextLineHeightWithSpacing(), 0.35f * tooltip_height));
                ImGui::Text(ICON_FA_MICROCHIP);
            }

            // refresh frequency
            if ( mediaplayer_active_->isPlaying()) {
                ImGui::SetCursorScreenPos(imgarea.GetTL() + ImVec2( imgarea.GetWidth() - 1.5f * buttons_height_, 0.667f * tooltip_height));
                ImGui::Text("%.1f Hz", mediaplayer_active_->updateFrameRate());
            }
        }
    }

    ///
    /// icon & timing in lower left corner
    ///
    ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);
    ImVec2 S (h_space_, -ImGui::GetTextLineHeightWithSpacing() - h_space_ );
    ImGui::SetCursorScreenPos(bottom + S);
    ImGuiToolkit::Icon( ms->icon().x, ms->icon().y);
    ImGui::SameLine();
    ImGui::Text( "%s", GstToolkit::time_to_string(mediaplayer_active_->position()).c_str() );

    ///
    /// Sync info lower right corner
    ///
    Metronome::Synchronicity sync = mediaplayer_active_->syncToMetronome();
    if ( sync > Metronome::SYNC_NONE) {
        static bool show = true;
        if (mediaplayer_active_->pending())
            show = !show;
        else
            show = true;
        if (show) {
            ImGui::SameLine();
            ImGuiToolkit::Icon( sync > Metronome::SYNC_BEAT ? 7 : 6, 13);
        }
    }

    ImGui::PopFont();


    ///
    /// Next / Previous buttons
    ///

    // only if there is somewhere to navigate
    if (canNavigate()) {
        S.x = rendersize.x -2.f * ImGui::GetTextLineHeightWithSpacing() - h_space_;
        ImGui::SetCursorScreenPos(bottom + S);
        const ImVec2 nav_min = ImGui::GetCursorScreenPos();
        if ( ImGuiToolkit::IconButton( 9, 0 , "Previous", "Shift+Tab") )
            Mixer::manager().setCurrentPrevious();
        ImGui::SameLine(0, 0);
        if ( ImGuiToolkit::IconButton( 8, 0 , "Next", "Tab") )
            Mixer::manager().setCurrentNext();
        over_navigation_next_ = ImGui::IsMouseHoveringRect(nav_min, ImGui::GetItemRectMax(), false);
    }

    ///
    /// media player timelines
    ///
    static std::vector< std::pair<int, int> > icons_loop = { {ICON_VI_LOOP_STOP}, {ICON_VI_LOOP_RESTART}, {ICON_VI_LOOP_BOUNCE}, {ICON_VI_LOOP_BLACKOUT} };
    static std::vector< std::string > tooltips_loop = { "Stop at end", "Loop to start", "Bounce (reverse speed)", "Stop and blackout at end" };
    static std::vector< std::pair<int, int> > icons_flags = { {ICON_VI_FLAG_BOOKMARK}, {ICON_VI_FLAG_STOP}, {ICON_VI_FLAG_BLACKOUT} };
    static std::vector< std::string > tooltips_flags = { " Bookmark", " Stop Flag", " Blackout Flag" };

    double current_play_speed = mediaplayer_active_->playSpeed();
    // backward playback validity: false means the GOP size is invalid (no
    // usable keyframe structure to seek to and decode forward from)
    bool can_play_backward = mediaplayer_active_->evaluation().done &&
            GstToolkit::canPlayBackward(mediaplayer_active_->evaluation().has_bframes,
                mediaplayer_active_->width(), mediaplayer_active_->height(),
                mediaplayer_active_->evaluation().keyframe_count,
                mediaplayer_active_->evaluation().gop_size_min,
                mediaplayer_active_->evaluation().gop_size_max) > 0.f;
    static uint counter_menu_timeout = 0;
    const ImVec2 scrollwindow = ImVec2(ImGui::GetContentRegionAvail().x - slider_zoom_width - 3.0,
                                 2.f * timeline_height_ + scrollbar_ );

    if ( mediaplayer_active_->isEnabled() ) {

        // ignore actual play status of mediaplayer when slider is pressed
        if (!mediaplayer_slider_pressed_)
            mediaplayer_mode_ = mediaplayer_active_->isPlaying();

        // seek position
        guint64 seek_t = mediaplayer_active_->position();
        TimeInterval seek_flag;

        // scrolling sub-window
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(1.f, 1.f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 1.f);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0.f, 0.f, 0.f, 0.0f));

        ImGui::SetCursorScreenPos(bottom + ImVec2(1.f, 0.f));
        ImGui::BeginChild("##scrolling", scrollwindow,  false, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            // mouse wheel (or vertical trackpad scroll) scrolls the timeline horizontally
            // (horizontal wheel input is discarded globally, see UserInterface::NewFrame)
            if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0.f)
                ImGui::SetScrollX( ImGui::GetScrollX() - ImGui::GetIO().MouseWheel * 5.f * ImGui::GetFontSize() );

            ImVec2 size = ImGui::CalcItemSize(ImVec2(-FLT_MIN, 0.0f), ImGui::CalcItemWidth(), timeline_height_ -1);
            size.x *= mediaplayer_timeline_zoom_;

            Timeline *tl = mediaplayer_active_->timeline();
            if (tl->is_valid())
            {
                // after a change of zoom, scroll to show the cursor (rough estimate from time ratio)
                if (mediaplayer_timeline_zoom_changed_) {
                    mediaplayer_timeline_zoom_changed_ = false;
                    if (tl->duration() > 0) {
                        float ratio = float(double(seek_t) - double(tl->begin())) / float(tl->duration());
                        ratio = CLAMP(ratio, 0.f, 1.f);
                        ImGui::SetScrollX( MAX(0.f, ratio * size.x - 0.5f * ImGui::GetWindowWidth()) );
                    }
                }

                bool released = false;
                if ( EditTimeline("##TimelineArray", tl,
                                       Settings::application.widget.media_player_timeline_editmode,
                                       &released, size) ) {
                    tl->update();
                }
                // end of mouse down to draw timeline
                else if (released)
                {
                    tl->refresh();
                    if (Settings::application.widget.media_player_timeline_editmode == 0)
                        oss << ": Timeline cut";
                    else if (Settings::application.widget.media_player_timeline_editmode == 1)
                        oss << ": Timeline fading";
                    else
                        oss << ": Timeline flags";
                    Action::manager().store(oss.str());
                }
                // custom timeline slider
                // TODO  : if (mediaplayer_active_->syncToMetronome() > Metronome::SYNC_NONE)
                mediaplayer_slider_pressed_ = TimelineSlider("##timeline", &seek_t, &seek_flag, tl, mediaplayer_active_->media().segments, size.x);
            }
        }
        ImGui::EndChild();

        // action mode
        bottom += ImVec2(scrollwindow.x + 2.f, 0.f);
        draw_list->AddRectFilled(bottom, bottom + ImVec2(slider_zoom_width, timeline_height_ -1.f), ImGui::GetColorU32(ImGuiCol_FrameBg));
        ImGui::SetCursorScreenPos(bottom + ImVec2(1.f, -g.Style.FramePadding.y));
        if (!mediaplayer_edit_panel_ && ImGuiToolkit::IconButton(ICON_VI_PANNEL_EXPAND, "Open panel"))
            mediaplayer_edit_panel_ = true;
        if (mediaplayer_edit_panel_ && ImGuiToolkit::IconButton(ICON_VI_PANNEL_COLLAPSE, "Close panel"))
            mediaplayer_edit_panel_ = false;
        ImGui::SetCursorScreenPos(bottom + ImVec2(1.f, 0.5f * timeline_height_ -g.Style.FramePadding.y));
        // select timeline editmode; cut, fade, flag
        ImGuiToolkit::IconMultistate(editmode_icon, &Settings::application.widget.media_player_timeline_editmode, editmode_tooltip );

        // zoom slider
        ImGui::SetCursorScreenPos(bottom + ImVec2(0.f, timeline_height_));
        if (ImGui::VSliderFloat("##TimelineZoom", ImVec2(slider_zoom_width, timeline_height_), &mediaplayer_timeline_zoom_, 1.0, 5.f, ""))
            mediaplayer_timeline_zoom_changed_ = true;

        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(1);

        ///
        /// media player buttons bar (custom)
        ///
        bottom.x = top.x;
        bottom.y += 2.f * timeline_height_ + 1.5f * scrollbar_ - v_space_;

        draw_list->AddRectFilled(bottom, bottom + ImVec2(rendersize.x, buttons_height_), ImGui::GetColorU32(ImGuiCol_FrameBg), h_space_);

        // buttons style
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.00f, 0.00f, 0.00f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.14f, 0.14f, 0.5f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.24f, 0.24f, 0.24f, 0.2f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.14f, 0.14f, 0.14f, 0.5f));

        ImGui::SetCursorScreenPos(bottom + ImVec2(h_space_, v_space_) );
        if (ImGui::Button(mediaplayer_active_->playSpeed() > 0 ? ICON_FA_FAST_BACKWARD :ICON_FA_FAST_FORWARD))
            mediaplayer_active_->rewind();

        // display buttons Play/Stop depending on current playing mode
        ImGui::SameLine(0, h_space_);
        if (mediaplayer_mode_) {
            if (ImGui::Button(ICON_FA_PAUSE)){
                mediaplayer_mode_ = false;
                oss << ": Pause";
                Action::manager().store(oss.str());
            }
            ImGui::SameLine(0, h_space_);

            ImGui::PushButtonRepeat(true);
            if (ImGui::Button( mediaplayer_active_->playSpeed() < 0 ? ICON_FA_BACKWARD :ICON_FA_FORWARD,
                    ImVec2(ImGui::GetFrameHeightWithSpacing(), 0)) )
                mediaplayer_active_->jump ();
            ImGui::PopButtonRepeat();
        }
        else {
            if (ImGui::Button(ICON_FA_PLAY)) {
                mediaplayer_mode_ = true;
                oss << ": Play";
                Action::manager().store(oss.str());
            }
            ImGui::SameLine(0, h_space_);

            ImGui::PushButtonRepeat(true);
            if (ImGui::Button( mediaplayer_active_->playSpeed() < 0 ? ICON_FA_STEP_BACKWARD : ICON_FA_STEP_FORWARD,
                    ImVec2(ImGui::GetFrameHeightWithSpacing(), 0)))
                mediaplayer_active_->step();
            ImGui::PopButtonRepeat();
        }

        // flag buttons
        if (rendersize.x > buttons_height_ * 6.0f) {
            if (  mediaplayer_active_->timeline()->numFlags() > 0 ) {

                GstClockTime _paused_time = mediaplayer_active_->position();

                ImGui::SameLine(0, h_space_);
                if( mediaplayer_active_->playSpeed() < 0 ) {
                    // Go to previous flag when playing backward
                    TimeInterval target_flag = mediaplayer_active_->timeline()->getPreviousFlag( _paused_time );
                    bool has_prev = target_flag.is_valid() &&
                      !( mediaplayer_active_->currentFlag().is_valid() && mediaplayer_active_->timeline()->numFlags() == 1) &&
                      ( mediaplayer_active_->loop() == MediaPlayer::LOOP_REWIND || (target_flag.end < _paused_time) );
                    if( ImGuiToolkit::ButtonIcon(ICON_VI_FLAG_PREVIOUS, "Go to previous flag", has_prev) )
                        seek_flag = target_flag;
                }
                else {
                    // go to next flag when playing forward
                    TimeInterval target_flag = mediaplayer_active_->timeline()->getNextFlag( _paused_time );
                    bool has_next = target_flag.is_valid() &&
                      !( mediaplayer_active_->currentFlag().is_valid() && mediaplayer_active_->timeline()->numFlags() == 1) &&
                      ( mediaplayer_active_->loop() == MediaPlayer::LOOP_REWIND || (target_flag.begin > _paused_time) );
                    if( ImGuiToolkit::ButtonIcon(ICON_VI_FLAG_NEXT, "Go to next flag", has_next) )
                        seek_flag = target_flag;
                }

                // if stopped at a flag, show flag menu
                if (!mediaplayer_mode_ && mediaplayer_active_->currentFlag().is_valid()) {
                    ImGui::SameLine(0, h_space_);
                    if (ImGuiToolkit::IconButton(ICON_VI_MENU_FLAGS) || ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
                        counter_menu_timeout=0;
                        ImGui::OpenPopup( "MenuMediaPlayerFlags" );
                    }
                }
            }
            else {
                ImGui::SameLine(0, h_space_);
                ImGuiToolkit::ButtonIcon(mediaplayer_active_->playSpeed() < 0 ? 6 : 5, 0, nullptr, false);
            }
        }

        // segment buttons for split media
        SplitMediaPlayer *smp = dynamic_cast<SplitMediaPlayer *>(mediaplayer_active_);
        if (smp && rendersize.x > buttons_height_ * 11.f) {
            char tooltip[64];

            ImGui::SameLine(0, h_space_);
            if (ImGui::Button(ICON_FA_ANGLE_DOUBLE_LEFT) && smp->previousSegment()) {
                oss << ": Previous segment";
                Action::manager().store(oss.str());
            }
            if (ImGui::IsItemHovered()) {
                GstClockTime t = smp->previousSegmentTime();
                if (GST_CLOCK_TIME_IS_VALID(t))
                    snprintf(tooltip, 64, "Previous segment ( %s )", GstToolkit::time_to_string(t).c_str());
                else
                    snprintf(tooltip, 64, "Previous segment");
                ImGuiToolkit::ToolTip(tooltip);
            }
            ImGui::SameLine(0, h_space_);
            if (ImGui::Button(ICON_FA_ANGLE_DOUBLE_RIGHT) && smp->nextSegment()) {
                oss << ": Next segment";
                Action::manager().store(oss.str());
            }
            if (ImGui::IsItemHovered()) {
                GstClockTime t = smp->nextSegmentTime();
                if (GST_CLOCK_TIME_IS_VALID(t))
                    snprintf(tooltip, 64, "Next segment ( %s )", GstToolkit::time_to_string(t).c_str());
                else
                    snprintf(tooltip, 64, "Next segment");
                ImGuiToolkit::ToolTip(tooltip);
            }
        }

        // right aligned buttons (if enough space)
        if ( rendersize.x > buttons_height_ * 9.5f ) {

            ImGui::SameLine();
            ImGui::SetCursorPosX(rendersize.x - buttons_height_ * 4.f);

            // loop modes button
            static int current_loop = 0;
            current_loop = (int) mediaplayer_active_->loop();
            if ( ImGuiToolkit::IconMultistate(icons_loop, &current_loop, tooltips_loop) )
                mediaplayer_active_->setLoop( (MediaPlayer::LoopMode) current_loop );
            // disable bounce mode if GOP size is invalid
            if (current_loop ==  (int) MediaPlayer::LOOP_BIDIRECTIONAL && !can_play_backward)
            {
                current_loop++;
                mediaplayer_active_->setLoop( (MediaPlayer::LoopMode) current_loop );
            }

            // speed slider
            ImGui::SameLine(0, h_space_);
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - buttons_height_ - h_space_);
            float s = fabs(static_cast<float>(current_play_speed));
            if (ImGui::DragFloat( "##Speed", &s, 0.01f, 0.1f, 10.f, current_play_speed < 0 ? ICON_FA_ANGLE_LEFT " %.2f" : ICON_FA_ANGLE_RIGHT " %.2f" ))
                mediaplayer_active_->setPlaySpeed( SIGN(current_play_speed) * static_cast<double>(s) );
            // store action on mouse release
            if (ImGui::IsItemDeactivatedAfterEdit()){
                oss << ": Speed x" << std::setprecision(3) << s;
                Action::manager().store(oss.str());
            }
            if (ImGui::IsItemHovered())
                ImGuiToolkit::ToolTip("Play speed");
        }

        ImGui::SameLine();
        ImGui::SetCursorPosX(rendersize.x - buttons_height_ / 1.4f);
        if (ImGuiToolkit::IconButton(ICON_VI_MENU_OPTIONS) || ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
            counter_menu_timeout=0;
            ImGui::OpenPopup( "MenuMediaPlayerOptions" );
        }

        // restore buttons style
        ImGui::PopStyleColor(5);

        if (mediaplayer_active_->pending())
        {
            draw_list->AddRectFilled(bottom, bottom + ImVec2(rendersize.x, buttons_height_), ImGui::GetColorU32(ImGuiCol_ScrollbarBg), h_space_);
        }

        ///
        /// media player timeline actions
        ///

        // request seek (ASYNC)
        if ( mediaplayer_slider_pressed_ && mediaplayer_active_->go_to(seek_t) )
            mediaplayer_slider_pressed_ = false;

        // play/stop command should be following the playing mode (buttons)
        // AND force to stop when the slider is pressed
        bool media_play = mediaplayer_mode_  & (!mediaplayer_slider_pressed_);

        // apply play action to media only if status should change
        if ( mediaplayer_active_->isPlaying() != media_play ) {
            mediaplayer_active_->play( media_play );
        }

        // Flag pressed in timeline
        if (seek_flag.is_valid()) {
            // go to the flag position
            mediaplayer_active_->go_to_flag(seek_flag);
        }
    }
    else {
        ///
        /// Disabled areas for timeline and button bar
        ///
        // disabled timeline
        ImGui::SetCursorScreenPos(bottom + ImVec2(1.f, 0.f));
        const ImGuiContext& g = *GImGui;
        const double width_ratio = static_cast<double>(scrollwindow.x - slider_zoom_width + g.Style.FramePadding.x ) / static_cast<double>(mediaplayer_active_->timeline()->sectionsDuration());
        DrawTimeline("##timeline_mediaplayers", mediaplayer_active_->timeline(), mediaplayer_active_->position(), width_ratio, 2.f * timeline_height_);

        // disabled area for timeline actions and zoom
        bottom += ImVec2(scrollwindow.x + 2.f, 0.f);
        draw_list->AddRectFilled(bottom, bottom + ImVec2(slider_zoom_width, 2.f * timeline_height_ -1.f),
                                 ImGui::GetColorU32(ImGuiCol_FrameBgActive));
        // disabled button bar
        bottom.x = top.x;
        bottom.y += 2.f * timeline_height_ + 1.5f * scrollbar_ - v_space_;
        DrawButtonBar(bottom, rendersize.x);
    }

    if (ImGui::BeginPopup( "MenuMediaPlayerOptions" ))
    {
        if (ImGuiToolkit::MenuItemIcon(ICON_VI_PLAY_FORWARD, "Play forward", nullptr, current_play_speed>0)) {
            mediaplayer_active_->setPlaySpeed( ABS(mediaplayer_active_->playSpeed()) );
            oss << ": Play forward";
            Action::manager().store(oss.str());
        }
        // Enable backward play only if GOP size is valid
        if (can_play_backward)
        {
            if (ImGuiToolkit::MenuItemIcon(ICON_VI_PLAY_BACKWARD, "Play backward", nullptr, current_play_speed<0)) {
                mediaplayer_active_->setPlaySpeed( - ABS(mediaplayer_active_->playSpeed()) );
                oss << ": Play backward";
                Action::manager().store(oss.str());
            }
        }
        else {
            ImGuiToolkit::MenuItemIcon(ICON_VI_PLAY_BACKWARD, "Play backward", nullptr, false, false);
        }
        if (ImGuiToolkit::MenuItemIcon(ICON_VI_SPEED_RESET, "Reset speed")) {
            mediaplayer_active_->setPlaySpeed(1.0);
            oss << ": Speed x 1.0";
            Action::manager().store(oss.str());
        }

        bool option = ms->replayOnDeactivate();
        if (ImGui::MenuItem(ICON_FA_SNOWFLAKE "  Restart on deactivation", NULL, &option )) {
            ms->setReplayOnDeactivate(option);
        }

        ImGui::Separator();
        if (ImGui::MenuItem( ICON_FA_REDO_ALT "  Reload" ))
            mediaplayer_active_->reopen();

        // (no video effect on audio files)
        if ( !mediaplayer_active_->isImage() && ms->hasImage() ) {
            if (ImGuiToolkit::MenuItemIcon(ICON_VI_SOURCE_GSTREAMER, "Gstreamer effect", nullptr,
                                        !mediaplayer_active_->videoEffect().empty(),
                                        mediaplayer_active_->videoEffectAvailable()) )
                mediaplayer_edit_pipeline_ = true;
        }

        if (ImGui::IsWindowHovered())
            counter_menu_timeout=0;
        else if (++counter_menu_timeout > 10)
            ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }

    if (ImGui::BeginPopup( "MenuMediaPlayerFlags" ))
    {
        int num_flags = static_cast<int>(icons_flags.size());
        TimeInterval copy_flag = mediaplayer_active_->currentFlag();
        for (int i = 0; i < num_flags; ++i) {
            if (ImGuiToolkit::MenuItemIcon(icons_flags[i].first,icons_flags[i].second,
                tooltips_flags[i].c_str(), nullptr, copy_flag.type == i )) {
                copy_flag.type = i;
                mediaplayer_active_->timeline()->replaceFlag( copy_flag );
                mediaplayer_active_->setCurrentFlag( copy_flag );
                oss << ": Flag changed";
                Action::manager().store(oss.str());
            }
        }
        ImGui::Separator();
        if (ImGuiToolkit::MenuItemIcon(ICON_VI_FLAG_DELETE, "Delete flag")) {
            mediaplayer_active_->timeline()->removeFlagAt(mediaplayer_active_->currentFlag().midpoint() );
            oss << ": Flag removed";
            Action::manager().store(oss.str());
        }

        if (ImGui::IsWindowHovered())
            counter_menu_timeout=0;
        else if (++counter_menu_timeout > 10)
            ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }

    ///
    /// Window area to edit gaps or fading
    ///
    if (mediaplayer_edit_panel_ && mediaplayer_active_->isEnabled()) {

        const ImVec2 gap_dialog_size(buttons_width_ * 3.0f, buttons_height_ * 1.42);
        const ImVec2 gap_dialog_pos = rendersize + ImVec2(h_space_, buttons_height_ - v_space_) - gap_dialog_size;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyle().Colors[ImGuiCol_PopupBg] );
        ImGui::SetCursorPos(gap_dialog_pos);
        ImGui::BeginChild("##EditGapsWindow",
                     gap_dialog_size, true,
                     ImGuiWindowFlags_NoScrollbar);

        // variables state of panel
        static int current_curve = 2;
        static uint d = UINT_MAX;
        static guint64 target_time = 1000000000;
        static bool target_time_valid = true;

        // timeline to edit
        Timeline *tl = mediaplayer_active_->timeline();

        ///
        /// PANEL FOR CUT TIMELINE MODE
        ///
        ImGui::Spacing();
        if (Settings::application.widget.media_player_timeline_editmode == 0) {

            // PANEL WITH LARGE FONTS
            ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);

            ///
            /// CUT LEFT OF CURSOR
            ///
            DragButtonIcon(ICON_VI_CUT_START, "Drop in timeline to\nCut left",
                           TimelinePayload(TimelinePayload::CUT, 0, 1) );
            ///
            /// CUT RIGHT OF CURSOR
            ///
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            DragButtonIcon(ICON_VI_CUT_END, "Drop in timeline to\nCut right",
                           TimelinePayload(TimelinePayload::CUT, 0, 0) );

            if (tl->numGaps() > 0) {
                ///
                /// MERGE CUTS AT CURSOR
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_GAP_MERGE_NONE, "Drop in timeline to\nMerge two gaps",
                               TimelinePayload(TimelinePayload::CUT_MERGE, 0, 0) );
                ///
                /// ERASE CUT AT CURSOR
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_GAP_NONE, "Drop in timeline to\nErase a gap",
                               TimelinePayload(TimelinePayload::CUT_ERASE, 0, 0) );
            }
            else {
                ///
                /// DISABLED ICONS IF NO GAP
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                ImGuiToolkit::ButtonIcon(ICON_VI_GAP_MERGE_NONE, "No gap to merge", false);
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                ImGuiToolkit::ButtonIcon(ICON_VI_GAP_NONE, "No gap to erase", false);
            }

            ///
            /// SECTION WITH BUTTONS
            ///
            ImGui::SameLine(0, 0);
            ImGui::Text("|");

            /// Enter time value for CUT
            ImGui::SameLine(0, 0);
            ImVec2 draw_pos = ImGui::GetCursorPos();
            float w = gap_dialog_size.x - 4.f * ImGui::GetTextLineHeightWithSpacing() ;
            // test if there are flags that we can list as possible times for cut
            bool has_flags = tl->numFlags() > 0;
            // prepare space for combo selection of flag times
            if (has_flags)
                w -= ImGui::GetTextLineHeightWithSpacing() + IMGUI_SAME_LINE;
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10, 11));
            ImGui::SetNextItemWidth(w - draw_pos.x - IMGUI_SAME_LINE); // VARIABLE WIDTH
            ImGuiToolkit::InputTime("##TimeCut", &target_time, tl->duration(), &target_time_valid);
            ImGui::PopStyleVar();

            ImGui::SetCursorPos( ImVec2(w, draw_pos.y));

            // BUTTON opening a POPUP to select a flag time
            if (has_flags) { // test if there are flags in the timeline
                ImGuiToolkit::PushFont(ImGuiToolkit::FONT_DEFAULT);

                ImGui::SameLine(0, IMGUI_SAME_LINE * 0.5f);
                if (ImGui::Button(ICON_FA_FLAG, ImVec2(0, buttons_height_)))
                    ImGui::OpenPopup("FlagsTimesPopup");
                ImGui::SameLine(0, 0);

                if (ImGui::BeginPopup("FlagsTimesPopup")) {

                    ImGui::TextDisabled("Flags timing");
                    // loop on all the flags of the timeline to list their times
                    const TimeIntervalSet flags = tl->flags();
                    int flag_index = 0;
                    for (const TimeInterval &flag : flags) {
                        const GstClockTime flag_time = flag.midpoint();
                        const std::string label = ICON_FA_FLAG " " + std::to_string(flag_index) + " (" + GstToolkit::time_to_string(flag_time) + ")";
                        if (ImGui::Selectable(label.c_str())) {
                            target_time = flag_time;
                            target_time_valid = true;
                        }
                        ++flag_index;
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopFont();
            }

            /// CUT LEFT TIME
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            if (ImGuiToolkit::ButtonIcon(ICON_VI_CUT_TIME_LEFT, "Cut left at given time", target_time_valid)) {
                tl->cut(target_time, true);
                tl->refresh();
                oss << ": Timeline cut";
                Action::manager().store(oss.str());
            }
            /// CUT RIGHT TIME
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            if (ImGuiToolkit::ButtonIcon(ICON_VI_CUT_TIME_RIGHT, "Cut right at given time", target_time_valid)){
                tl->cut(target_time, false);
                tl->refresh();
                oss << ": Timeline cut";
                Action::manager().store(oss.str());
            }
            /// CLEAR
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            if (ImGuiToolkit::ButtonIcon(ICON_VI_TIMELINE_CLEAR, "Clear all gaps")) {
                tl->clearGaps();
                oss << ": Timeline clear gaps";
                Action::manager().store(oss.str());
            }

            ImGui::PopStyleColor();

            // end icons
            ImGui::PopFont();
        }
        ///
        /// PANEL FOR FADING
        ///
        else if (Settings::application.widget.media_player_timeline_editmode == 1) {
            // Icons for Drag & Drop
            ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);

            ///
            /// CURVE MODE
            ///
            const std::vector<std::string> tooltips_curve = {{"Fading Sharp"},
                                                             {"Fading Linear"},
                                                             {"Fading Smooth"}};
            const std::vector<std::pair<int, int> > options_curve
                = {{ICON_VI_FADE_SHARP}, {ICON_VI_FADE_LINEAR}, {ICON_VI_FADE_SMOOTH}};

            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGuiToolkit::IconMultistate(options_curve, &current_curve, tooltips_curve);
            ImGui::PopStyleColor();

            ///
            /// FADING SHARP
            ///
            if (current_curve == 0) {
                ///
                /// FADE IN
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_FADE_SHARP_IN, "Drop in timeline to insert\nSharp fade-in",
                               TimelinePayload(TimelinePayload::FADE_IN, d*GST_MSECOND, Timeline::FADING_SHARP));
                ///
                /// FADE OUT
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_FADE_SHARP_OUT, "Drop in timeline to insert\nSharp fade-out",
                               TimelinePayload(TimelinePayload::FADE_OUT, d*GST_MSECOND, Timeline::FADING_SHARP));
                ///
                /// FADE IN & OUT
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_FADE_SHARP_IN_OUT, "Drop in timeline to insert\nSharp fade in & out",
                               TimelinePayload(TimelinePayload::FADE_IN_OUT, d*GST_MSECOND, Timeline::FADING_SHARP));
            }
            ///
            /// FADE LINEAR
            ///
            else if (current_curve == 1) {
                ///
                /// FADE IN
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_FADE_LINEAR_IN, "Drop in timeline to insert\nLinear fade-in",
                               TimelinePayload(TimelinePayload::FADE_IN, d*GST_MSECOND, Timeline::FADING_LINEAR));
                ///
                /// FADE OUT
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_FADE_LINEAR_OUT, "Drop in timeline to insert\nLinear fade-out",
                               TimelinePayload(TimelinePayload::FADE_OUT, d*GST_MSECOND, Timeline::FADING_LINEAR));
                ///
                /// FADE IN & OUT
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_FADE_LINEAR_IN_OUT, "Drop in timeline to insert\nLinear fade in & out",
                               TimelinePayload(TimelinePayload::FADE_IN_OUT, d*GST_MSECOND, Timeline::FADING_LINEAR));
            }
            ///
            /// FADE SMOOTH
            ///
            else if (current_curve == 2) {
                ///
                /// FADE IN
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_FADE_SMOOTH_IN, "Drop in timeline to insert\nSmooth fade-in",
                               TimelinePayload(TimelinePayload::FADE_IN, d*GST_MSECOND, Timeline::FADING_SMOOTH));
                ///
                /// FADE OUT
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_FADE_SMOOTH_OUT, "Drop in timeline to insert\nSmooth fade-out",
                               TimelinePayload(TimelinePayload::FADE_OUT, d*GST_MSECOND, Timeline::FADING_SMOOTH));
                ///
                /// FADE IN & OUT
                ///
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                DragButtonIcon(ICON_VI_FADE_SMOOTH_IN_OUT, "Drop in timeline to insert\nSmooth fade in & out",
                               TimelinePayload(TimelinePayload::FADE_IN_OUT, d*GST_MSECOND, Timeline::FADING_SMOOTH));
            }
            else {

            }

            ///
            /// DURATION SLIDER
            ///
            float seconds = (float) d / 1000.f;
            float maxi = (float) ((double) tl->duration() / GST_SECOND);
            float w = gap_dialog_size.x - 4.f * ImGui::GetTextLineHeightWithSpacing();

            ImGui::SameLine(0, IMGUI_SAME_LINE);
            ImVec2 draw_pos = ImGui::GetCursorPos();
            ImGuiToolkit::PushFont(ImGuiToolkit::FONT_MONO);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10, 11));
            ImGui::SetNextItemWidth(w - draw_pos.x);
            if (ImGui::SliderFloat("##DurationFading",
                                   &seconds,
                                   0.05f,
                                   maxi,
                                   d < UINT_MAX ? "%.2f s" : "Auto")) {
                if (seconds > maxi - 0.05f)
                    d = UINT_MAX;
                else
                    d = (uint) floor(seconds * 1000);
            }
            ImGui::PopStyleVar();
            ImGui::PopFont();

            ///
            /// SECTION WITH BUTTONS
            ///
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::SetCursorPos( ImVec2(w, draw_pos.y));
            ImGui::Text("|");

            /// SMOOTH Curve
            static int _actionsmooth = 0;
            ImGui::SameLine(0, 0);
            ImGui::PushButtonRepeat(true);
            if (ImGuiToolkit::ButtonIcon(ICON_VI_SMOOTH_FILTER, "Apply smoothing filter")){
                tl->smoothFading( 15 );
                ++_actionsmooth;
            }
            ImGui::PopButtonRepeat();
            if (_actionsmooth > 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                oss << ": Timeline smooth curve";
                Action::manager().store(oss.str());
                _actionsmooth = 0;
            }

            /// CLEANUP
            ImGui::SameLine(0, 0);
            if (ImGuiToolkit::ButtonIcon(ICON_VI_GAP_CLEAN_CURVE, "Clean curve in gaps")) {
                tl->autoFadeInGaps();
                oss << ": Timeline cleanup curve";
                Action::manager().store(oss.str());
            }

            /// CLEAR
            ImGui::SameLine(0, 0);
            if (ImGuiToolkit::ButtonIcon(ICON_VI_TIMELINE_CLEAR, "Clear fading curve")){
                tl->clearFading();
                oss << ": Timeline clear fading";
                Action::manager().store(oss.str());
            }

            ImGui::PopStyleColor();

            // end icons
            ImGui::PopFont();
        }
        ///
        /// PANEL FOR FLAGS
        ///
        else if (Settings::application.widget.media_player_timeline_editmode == 2) {

            // PANEL WITH LARGE FONTS
            ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);

            ///
            /// DROP ICONS
            ///
            DragButtonIcon(ICON_VI_FLAG_BOOKMARK, "Drop in timeline to\nAdd a Bookmark",
                           TimelinePayload(TimelinePayload::FLAG_ADD, 0, 0) );

            ImGui::SameLine(0, IMGUI_SAME_LINE);
            DragButtonIcon(ICON_VI_FLAG_STOP, "Drop in timeline to\nAdd a Stop Flag",
                           TimelinePayload(TimelinePayload::FLAG_ADD, 0, 1) );

            ImGui::SameLine(0, IMGUI_SAME_LINE);
            DragButtonIcon(ICON_VI_FLAG_BLACKOUT, "Drop in timeline to\nAdd a Blackout Flag",
                           TimelinePayload(TimelinePayload::FLAG_ADD, 0, 2) );

            ImGui::SameLine(0, IMGUI_SAME_LINE);
            DragButtonIcon(ICON_VI_FLAG_DELETE, "Drop in timeline to\nErase a flag",
                           TimelinePayload(TimelinePayload::FLAG_REMOVE, 0, 0) );

            ///
            /// SECTION WITH BUTTONS
            ///
            ImGui::SameLine(0, 0);
            ImGui::Text("|");
            ImGui::SameLine(0, 0);

            ImGuiToolkit::IconMultistate(icons_flags,
                &Settings::application.widget.media_player_timeline_flag, tooltips_flags);

            /// Enter time value for Flag
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            ImVec2 draw_pos = ImGui::GetCursorPos();
            float w = gap_dialog_size.x - 4.f * ImGui::GetTextLineHeightWithSpacing() ;
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10, 11));
            ImGui::SetNextItemWidth(w - draw_pos.x - IMGUI_SAME_LINE); // VARIABLE WIDTH
            ImGuiToolkit::InputTime("##TimeFlag", &target_time, tl->duration(), &target_time_valid);
            ImGui::PopStyleVar();

            /// FLAG AT TIME
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::SetCursorPos( ImVec2(w, draw_pos.y));
            if (ImGuiToolkit::ButtonIcon(ICON_VI_FLAG_ADD_TIME, "Add flag at given time", target_time_valid)) {
                tl->removeFlagAt(target_time);
                tl->addFlagAt(target_time, Settings::application.widget.media_player_timeline_flag);
                tl->refresh();
                oss << ": Timeline flag add";
                Action::manager().store(oss.str());
            }

            /// Add
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            if (ImGuiToolkit::ButtonIcon(ICON_VI_FLAG_ADD_CURSOR, "Add flag at cursor position", !mediaplayer_active_->isPlaying()) ) {
                tl->removeFlagAt(mediaplayer_active_->position());
                tl->addFlagAt(mediaplayer_active_->position(), Settings::application.widget.media_player_timeline_flag);
                tl->refresh();
                oss << ": Timeline flag add";
                Action::manager().store(oss.str());
            }

            /// CLEAR
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            if (ImGuiToolkit::ButtonIcon(ICON_VI_TIMELINE_CLEAR, "Clear all flags")) {
                tl->clearFlags();
                oss << ": Timeline flag clear";
                Action::manager().store(oss.str());
            }

            ImGui::PopStyleColor();

            // end icons
            ImGui::PopFont();
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }


    ///
    /// Dialog to edit timeline fade in and out
    ///
    if (mediaplayer_edit_fading_) {
        ImGui::OpenPopup(LABEL_EDIT_FADING);
        mediaplayer_edit_fading_ = false;
    }
    const ImVec2 mp_dialog_size(buttons_width_ * 2.f, buttons_height_ * 6);
    ImGui::SetNextWindowSize(mp_dialog_size, ImGuiCond_Always);
    const ImVec2 mp_dialog_pos = top + rendersize * 0.5f  - mp_dialog_size * 0.5f;
    ImGui::SetNextWindowPos(mp_dialog_pos, ImGuiCond_Always);
    if (ImGui::BeginPopupModal(LABEL_EDIT_FADING, NULL, ImGuiWindowFlags_NoResize))
    {
        const ImVec2 pos = ImGui::GetCursorPos();
        const ImVec2 area = ImGui::GetContentRegionAvail();

        ImGui::Spacing();
        ImGui::Text("Set parameters and apply:");
        ImGui::Spacing();

        static int l = 0;
        static std::vector< std::tuple<int, int, std::string> > fading_options = {
            {ICON_VI_FADE_IN, "Fade in"},
            {ICON_VI_FADE_OUT, "Fade out"},
            { ICON_VI_TRANSITION_CROSS_FADE, "Auto fade in & out"}
        };
        ImGui::SetNextItemWidth(IMGUI_RIGHT_ALIGN);
        ImGuiToolkit::ComboIcon("Fading", &l, fading_options);

        static int c = 0;
        static std::vector< std::tuple<int, int, std::string> > curve_options = {
            {ICON_VI_CURVE_LINEAR, "Linear"},
            {ICON_VI_CURVE_PROGRESSIVE, "Progressive"},
            {ICON_VI_CURVE_ABRUPT, "Abrupt"}
        };
        ImGui::SetNextItemWidth(IMGUI_RIGHT_ALIGN);
        ImGuiToolkit::ComboIcon("Curve", &c, curve_options);

        static uint d = 1000;
        ImGui::SetNextItemWidth(IMGUI_RIGHT_ALIGN);
        ImGuiToolkit::SliderTiming ("Duration", &d, 200, 5050, 50, "Maximum");
        if (d > 5000)
            d = UINT_MAX;

        bool close = false;
        ImGui::SetCursorPos(pos + ImVec2(0.f, area.y - buttons_height_));
        if (ImGui::Button(ICON_FA_TIMES "  Cancel", ImVec2(area.x * 0.3f, 0)))
            close = true;
        ImGui::SetCursorPos(pos + ImVec2(area.x * 0.7f, area.y - buttons_height_));
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Tab));
        if (ImGui::Button(ICON_FA_CHECK "  Apply", ImVec2(area.x * 0.3f, 0))
                || ImGui::IsKeyPressedMap(ImGuiKey_Enter)  || ImGui::IsKeyPressedMap(ImGuiKey_KeyPadEnter) ) {
            close = true;
            // timeline to edit
            Timeline *tl = mediaplayer_active_->timeline();
            switch (l) {
            case 0:
                tl->fadeIn( static_cast<GstClockTime>(d) * GST_MSECOND, (Timeline::FadingCurve) c);
                oss << ": Timeline Fade in " << d;
                break;
            case 1:
                tl->fadeOut( static_cast<GstClockTime>(d) * GST_MSECOND, (Timeline::FadingCurve) c);
                oss << ": Timeline Fade out " << d;
                break;
            case 2:
                tl->autoFading( static_cast<GstClockTime>(d) * GST_MSECOND, (Timeline::FadingCurve) c);
                oss << ": Timeline Fade in&out " << d;
                break;
            default:
                break;
            }
            tl->smoothFading( 2 );
            Action::manager().store(oss.str());
        }
        ImGui::PopStyleColor(1);

        if (close)
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    ///
    /// Dialog to set gstreamer video effect
    ///
    static std::string _effect_description = "";
    static bool _effect_description_changed = false;
    if (mediaplayer_edit_pipeline_) {
        // open dialog
        ImGui::OpenPopup(DIALOG_GST_EFFECT);
        mediaplayer_edit_pipeline_ = false;
        // initialize dialog
        _effect_description = mediaplayer_active_->videoEffect();
        _effect_description_changed = true;
    }
    const ImVec2 mpp_dialog_size(buttons_width_ * 3.f, buttons_height_ * 6.2f);
    ImGui::SetNextWindowSize(mpp_dialog_size, ImGuiCond_Always);
    const ImVec2 mpp_dialog_pos = top + rendersize * 0.5f  - mpp_dialog_size * 0.5f;
    ImGui::SetNextWindowPos(mpp_dialog_pos, ImGuiCond_Always);
    if (ImGui::BeginPopupModal(DIALOG_GST_EFFECT, NULL, ImGuiWindowFlags_NoResize))
    {
        const ImVec2 pos = ImGui::GetCursorPos();
        const ImVec2 area = ImGui::GetContentRegionAvail();
        static uint _status = 0;  // 0:unknown, 1:ok, 2:error
        static std::string _status_message = "";
        static std::vector< std::pair< std::string, std::string> > _examples = {
                                                                                 {"Thermal", "coloreffects preset=heat"},
                                                                                 {"Afterimage", "streaktv"},
                                                                                 {"Primary color", "frei0r-filter-primaries" },
                                                                                 {"Histogram", "frei0r-filter-levels"},
                                                                                 {"Emboss", "frei0r-filter-emboss"},
                                                                                 {"Denoise", "frei0r-filter-hqdn3d spatial=0.05 temporal=0.1"}
                                                                               };
        static ImVec2 fieldsize(ImGui::GetContentRegionAvail().x IMGUI_RIGHT_ALIGN, 70);
        static int numlines = 0;
        const ImGuiContext& g = *GImGui;
        fieldsize.y = MAX(2.5, numlines) * g.FontSize + g.Style.ItemSpacing.y + g.Style.FramePadding.y;

        ImGui::Spacing();
        ImGui::Text("Enter a gstreamer video effect description and apply.\nLeave empty for no effect.");
        ImGui::SameLine();
        ImGuiToolkit::HelpToolTip("Video effects are directly integrated in the gstreamer pipeline "
                                  "and performed on CPU (might be slow). Vimix recommends using "
                                  "GPU accelerated filters by cloning the source.");
        ImGui::Spacing();

        // Editor
        if ( ImGuiToolkit::InputCodeMultiline("Effect", &_effect_description, fieldsize, &numlines) )
            _effect_description_changed = true;
        if ( ImGui::IsItemActive() )
            _status = 0;

        // Local menu for list of examples
        ImVec2 pos_bot = ImGui::GetCursorPos();
        ImGui::SetCursorPos( pos_bot + ImVec2(fieldsize.x + IMGUI_SAME_LINE, -ImGui::GetFrameHeightWithSpacing()));
        if (ImGui::BeginCombo("##ExamplesVideoEffect", "ExamplesVideoEffect", ImGuiComboFlags_NoPreview | ImGuiComboFlags_HeightLarge))  {
            ImGui::TextDisabled("Examples");
            for (auto it = _examples.begin(); it != _examples.end(); ++it) {
                if (ImGui::Selectable( it->first.c_str() ) ) {
                    _effect_description = it->second;
                    _effect_description_changed = true;
                }
            }
            ImGui::Separator();
            ImGui::TextDisabled("Explore online");
            if (ImGui::Selectable( ICON_FA_EXTERNAL_LINK_ALT " Frei0r" ) )
                SystemToolkit::open("https://gstreamer.freedesktop.org/documentation/frei0r");
            if (ImGui::Selectable( ICON_FA_EXTERNAL_LINK_ALT " Effectv" ) )
                SystemToolkit::open("https://gstreamer.freedesktop.org/documentation/effectv");
            if (ImGui::Selectable( ICON_FA_EXTERNAL_LINK_ALT " Gaudi" ) )
                SystemToolkit::open("https://gstreamer.freedesktop.org/documentation/gaudieffects");
            if (ImGui::Selectable( ICON_FA_EXTERNAL_LINK_ALT " Geometric" ) )
                SystemToolkit::open("https://gstreamer.freedesktop.org/documentation/geometrictransform");
            ImGui::EndCombo();
        }
        // Local menu for clearing
        ImGui::SameLine();
        if ( ImGuiToolkit::ButtonIcon(ICON_VI_CLEAR_TEXT,"Clear") ) {
            _effect_description = "";
            _effect_description_changed = true;
        }

        // if desciption changed, start a timeout to test the pipeline
        if ( _effect_description_changed ){
            // reset to status 'unknown' and no message
            _status = 0;
            _status_message.clear();

            // No description, no effect
            if ( _effect_description.empty() ) {
                _status = 1;
                _status_message = "(no video effect)";
            }
            // has a description, we test it
            else {
                GError *error = NULL;
                GstElement *effect = gst_parse_launch( _effect_description.c_str(), &error);
                // on error
                if (effect == NULL || error != NULL) {
                    _status = 2;
                    if (error != NULL)
                        _status_message = error->message;
                    g_clear_error (&error);
                    if (effect)
                        gst_object_unref(effect);
                }
                // on success
                else
                    _status = 1;
            }
            // done
            _effect_description_changed = false;
        }

        // display message line
        if (_status > 1) {
            // On Error
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(IMGUI_COLOR_RED, 0.95f));
            ImGui::TextWrapped("Error - %s", _status_message.c_str());
            ImGui::PopStyleColor(1);
        }
        else if (_status > 0) {
            // All ok
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(IMGUI_COLOR_GREEN, 0.85f));
            ImGui::Text("Ok %s", _status_message.c_str());
            ImGui::PopStyleColor(1);
        }

        bool close = false;
        ImGui::SetCursorPos(pos + ImVec2(0.f, area.y - buttons_height_));
        if (ImGui::Button(ICON_FA_TIMES "  Cancel", ImVec2(area.x * 0.3f, 0)))
            close = true;
        ImGui::SetCursorPos(pos + ImVec2(area.x * 0.7f, area.y - buttons_height_));
        // on success status, offer to apply
        if (_status == 1) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Tab));
            if (ImGui::Button(ICON_FA_CHECK "  Apply", ImVec2(area.x * 0.3f, 0))
                    || ImGui::IsKeyPressedMap(ImGuiKey_Enter)  || ImGui::IsKeyPressedMap(ImGuiKey_KeyPadEnter) ) {
                close = true;

                // apply to pipeline
                mediaplayer_active_->setVideoEffect(_effect_description);
                oss << ": gstreamer effect";
                Action::manager().store(oss.str());
            }
            ImGui::PopStyleColor(1);
        }
        else
            ImGuiToolkit::ButtonDisabled(ICON_FA_CHECK "  Apply", ImVec2(area.x * 0.3f, 0));

        if (close)
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    ////
    ///  Dialog to set timeline duration
    ///
    static double timeline_duration_ = 0.0;
    static double timeline_duration_previous = 0.0;
    if (mediaplayer_set_duration_) {
        // get current duration of mediaplayer
        GstClockTime end = mediaplayer_active_->timeline()->end();
        timeline_duration_ = (double) end / GST_SECOND;
        // remember previous duration for Cancel
        // NB: trick with var 'mediaplayer_set_duration_' set to 2 when first time created
        timeline_duration_previous = mediaplayer_set_duration_ > 1 ? 0.0 : timeline_duration_;
        // open dialog to change duration
        ImGui::OpenPopup(DIALOG_TIMELINE_DURATION);
        // only once
        mediaplayer_set_duration_ = 0;
    }
    const ImVec2 tld_dialog_size(buttons_width_ * 2.f, buttons_height_ * 4);
    ImGui::SetNextWindowSize(tld_dialog_size, ImGuiCond_Always);
    const ImVec2 tld_dialog_pos = top + rendersize * 0.5f  - tld_dialog_size * 0.5f;
    ImGui::SetNextWindowPos(tld_dialog_pos, ImGuiCond_Always);
    if (ImGui::BeginPopupModal(DIALOG_TIMELINE_DURATION, NULL, ImGuiWindowFlags_NoResize))
    {
        const ImVec2 pos = ImGui::GetCursorPos();
        const ImVec2 area = ImGui::GetContentRegionAvail();

        ImGui::Spacing();
        ImGui::Text("Set the duration of the timeline");
        ImGui::Spacing();

        // get current timeline
        ImGui::InputDouble("second", &timeline_duration_, 1.0f, 10.0f, "%.2f");
        timeline_duration_ = ABS(timeline_duration_);

        bool close = false;
        ImGui::SetCursorPos(pos + ImVec2(0.f, area.y - buttons_height_));
        if (ImGui::Button(ICON_FA_TIMES "  Cancel", ImVec2(area.x * 0.3f, 0))) {
            // restore previous timeline duration
            timeline_duration_ = timeline_duration_previous;
            // close dialog
            close = true;
        }
        ImGui::SetCursorPos(pos + ImVec2(area.x * 0.7f, area.y - buttons_height_));
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Tab));
        if (ImGui::Button(ICON_FA_CHECK "  Apply", ImVec2(area.x * 0.3f, 0))
                || ImGui::IsKeyPressedMap(ImGuiKey_Enter)  || ImGui::IsKeyPressedMap(ImGuiKey_KeyPadEnter) ) {
            // close dialog
            close = true;
        }
        ImGui::PopStyleColor(1);
        if (close) {
            // zero duration requested : delete timeline
            if (timeline_duration_ < 0.01) {
                // set empty timeline
                Timeline tl;
                mediaplayer_active_->setTimeline(tl);
                mediaplayer_active_->play(false);
                // re-open the image with NO timeline
                mediaplayer_active_->reopen();
            }
            // else normal change timeline end
            else
                mediaplayer_active_->timeline()->setEnd( GST_MSECOND * (GstClockTime) ( timeline_duration_ * 1000.f ) );
            // close popup window
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ////
    ///  Dialog to export sections of timeline
    ///
    DrawExportSectionsDialog(top, rendersize);

    ////
    ///  Dialog to find cuts and loops in the timeline
    ///
    DrawFindCutsLoopsDialog(top, rendersize);
}

#define LABEL_EXPORT_COPY "Copy (fast, cut at keyframes)"

void SourceControlWindow::DrawExportSectionsDialog(ImVec2 top, ImVec2 rendersize)
{
    static std::unique_ptr<SequenceTranscoder> _exporter;
    static DialogToolkit::OpenFolderDialog _folder_dialog("Export Location");
    static std::string _folder;
    static std::string _media;
    static std::list< std::pair<GstClockTime, GstClockTime> > _ranges;
    static int _profile = GstToolkit::H264_RT;

    if (mediaplayer_export_sections_) {
        // forget previous export (unless still ongoing)
        if (_exporter && _exporter->finished())
            _exporter.reset();
        // sections of the timeline of the media
        _media = mediaplayer_active_->filename();
        _ranges.clear();
        TimeIntervalSet sections = mediaplayer_active_->timeline()->sections();
        for (const auto &s : sections)
            _ranges.push_back( {s.begin, s.end} );
        // default folder is the one of the media
        if (_folder.empty() || !SystemToolkit::file_exists(_folder))
            _folder = SystemToolkit::path_filename(_media);
        // open dialog (only once)
        ImGui::OpenPopup(DIALOG_EXPORT_SECTIONS);
        mediaplayer_export_sections_ = false;
    }

    // back from the folder dialog
    if (_folder_dialog.closed()) {
        if (!_folder_dialog.path().empty())
            _folder = _folder_dialog.path();
        // the 'Busy' modal shown during the file dialog (UserInterface::NewFrame)
        // replaced this popup: re-open it to resume the export settings
        if (!ImGui::IsPopupOpen(DIALOG_EXPORT_SECTIONS))
            ImGui::OpenPopup(DIALOG_EXPORT_SECTIONS);
    }

    const ImVec2 dialog_size(buttons_width_ * 3.f, buttons_height_ * 5.f);
    ImGui::SetNextWindowSize(dialog_size, ImGuiCond_Always);
    ImGui::SetNextWindowPos(top + rendersize * 0.5f - dialog_size * 0.5f, ImGuiCond_Always);
    if (ImGui::BeginPopupModal(DIALOG_EXPORT_SECTIONS, NULL, ImGuiWindowFlags_NoResize))
    {
        const ImVec2 pos = ImGui::GetCursorPos();
        const ImVec2 area = ImGui::GetContentRegionAvail();
        bool close = false;
        ImGui::Spacing();

        // export ongoing
        if (_exporter) {
            ImGui::Spacing();
            if (!_exporter->finished()) {
                ImGui::Text("Exporting timeline of %s", SystemToolkit::filename(_media).c_str());
                ImGui::Text("%s", _exporter->status().c_str());
                ImGui::Spacing();
                ImGui::ProgressBar(_exporter->progress());
                ImGui::SetCursorPos(pos + ImVec2(0.f, area.y - buttons_height_));
                if (ImGui::Button(ICON_FA_TIMES "  Cancel", ImVec2(area.x * 0.3f, 0)))
                    _exporter->stop();
            }
            else if (_exporter->success()) {
                const std::list<std::string> files = _exporter->outputFiles();
                ImGui::TextWrapped("%d video%s exported to %s", (int) files.size(), files.size() > 1 ? "s" : "",
                                   _exporter->outputFolder().c_str());
                if (_profile < 0)
                    ImGui::TextDisabled(ICON_FA_CARET_RIGHT " Original codec in MKV container\n"
                        ICON_FA_CARET_RIGHT " Cut at closest keyframe");
                else
                    ImGui::TextDisabled(ICON_FA_CARET_RIGHT  " Re-encoded with frame accurate timing\n"
                        ICON_FA_CARET_RIGHT " Applied color fading curve");
                ImGui::SetCursorPos(pos + ImVec2(0.f, area.y - buttons_height_));
                if (ImGui::Button(ICON_FA_TIMES "  Close", ImVec2(area.x * 0.3f, 0)))
                    close = true;
                ImGui::SetCursorPos(pos + ImVec2(area.x * 0.55f, area.y - buttons_height_));
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Tab));
                if (ImGui::Button(ICON_FA_PLUS "  Create source", ImVec2(area.x * 0.45f, 0))
                    || ImGui::IsKeyPressedMap(ImGuiKey_Enter)  || ImGui::IsKeyPressedMap(ImGuiKey_KeyPadEnter) ) {
                    // a sequence of videos, or a single video
                    if (files.size() > 1)
                        Mixer::manager().addSource( Mixer::manager().createSourceSplitMedia(files) );
                    else if (!files.empty())
                        Mixer::manager().addSource( Mixer::manager().createSourceFile(files.front()) );
                    close = true;
                }
                ImGui::PopStyleColor(1);
            }
            else {
                // failed (error already logged by the transcoder): close
                close = true;
            }
        }
        // settings of export
        else {
            const int width = mediaplayer_active_->width() & ~1;
            const int height = mediaplayer_active_->height() & ~1;
            const bool has_fading = !mediaplayer_active_->timeline()->fadingIsClear();
            const bool has_segments = mediaplayer_active_->timeline()->numGaps() > 0;

            ImGui::Spacing();
            if (_ranges.size() > 1)
                ImGui::TextWrapped("Export the %d sections between gaps as %d video files.",
                                   (int) _ranges.size(), (int) _ranges.size());
            else
                ImGui::TextWrapped("Export the section of the timeline as a video file.");
            ImGui::Spacing();

            // codec selection: copy of streams, or encoding with a profile (but multiple JPEG)
            if (_profile >= GstToolkit::JPEG_MULTI)
                _profile = GstToolkit::H264_RT;
            if (_profile >= 0)
                ValidateCodecResolution(&_profile, width, height);
            ImGui::SetNextItemWidth(area.x * 0.7f);
            if (ImGui::BeginCombo("Codec", _profile < 0 ? LABEL_EXPORT_COPY : GstToolkit::profile_name[_profile])) {
                ImGuiToolkit::PushDisabled(has_fading);
                if (ImGui::Selectable(LABEL_EXPORT_COPY, _profile < 0))
                    _profile = -1;
                ImGuiToolkit::PopDisabled(has_fading);
                for (int i = GstToolkit::H264_RT; i < GstToolkit::JPEG_MULTI; ++i) {
                    const bool supported = GstToolkit::supportsResolution((GstToolkit::Profile) i, width, height,
                                                                         Settings::application.render.gpu_decoding);
                    if (ImGui::Selectable( GstToolkit::profile_name[i], _profile == i,
                                           supported ? ImGuiSelectableFlags_None : ImGuiSelectableFlags_Disabled ))
                        _profile = i;
                    if (!supported && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                        ImGuiToolkit::ToolTip( GstToolkit::unsupportedResolution((GstToolkit::Profile) i, width, height,
                                               Settings::application.render.gpu_decoding).c_str() );
                }
                ImGui::EndCombo();
            }
            else if (ImGui::IsItemHovered())
                ImGuiToolkit::ToolTip("Copy (fast):\n"
                                      ICON_FA_CARET_RIGHT " fast, without loss of quality\n"
                                      ICON_FA_CARET_RIGHT " cut at the closest keyframe\n"
                                      ICON_FA_CARET_RIGHT " disabled if color fading is used\n\n"
                                      "Other codecs (slow):\n"
                                      ICON_FA_CARET_RIGHT " cut with frame accurate timing\n"
                                      ICON_FA_CARET_RIGHT " applies the color fading curve");

            ImGui::SetNextItemWidth(area.x * 0.7f);
            std::string folder = BaseToolkit::truncated(_folder, 40);
            if (ImGui::Button( (std::string(ICON_FA_FOLDER_OPEN " ") + folder).c_str(), ImVec2(area.x * 0.7f, 0)))
                _folder_dialog.open();
            ImGui::SameLine();
            ImGui::Text("Folder");

            ImGui::SetCursorPos(pos + ImVec2(0.f, area.y - buttons_height_));
            if (ImGui::Button(ICON_FA_TIMES "  Cancel", ImVec2(area.x * 0.3f, 0)))
                close = true;
            ImGui::SetCursorPos(pos + ImVec2(area.x * 0.7f, area.y - buttons_height_));
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Tab));
            if (ImGui::Button(ICON_FA_CHECK "  Export", ImVec2(area.x * 0.3f, 0))
                || ImGui::IsKeyPressedMap(ImGuiKey_Enter)  || ImGui::IsKeyPressedMap(ImGuiKey_KeyPadEnter) ) {
                // new folder for the videos, named after the media
                const std::string base = SystemToolkit::full_filename(_folder, SystemToolkit::base_filename(_media) + "_export");
                std::string output = base;
                for (int counter = 1; SystemToolkit::file_exists(output); ++counter)
                    output = base + "_" + std::to_string(counter);
                // start export of all sections
                TranscoderOptions options( _profile < 0 ? GstToolkit::H264_RT : (GstToolkit::Profile) _profile, true);
                options.stream_copy = _profile < 0;
                // force the framerate of the media (as played, i.e. 30 fps if variable)
                options.framerate_n = mediaplayer_active_->media().framerate_n;
                options.framerate_d = mediaplayer_active_->media().framerate_d;
                // when encoding, apply the color fading of the timeline to the frames
                if ( !options.stream_copy && has_fading )
                    options.fading = [tl = *mediaplayer_active_->timeline()](GstClockTime t) { return tl.fadingAt(t); };
                _exporter = std::make_unique<SequenceTranscoder>(_media, _ranges);
                if (!_exporter->start(options, output)) {
                    Log::Warning("Cannot export timeline (%s).", _exporter->error().c_str());
                    _exporter.reset();
                    close = true;
                }
            }
            if (!has_fading && !has_segments && ImGui::IsItemHovered())
                ImGuiToolkit::ToolTip("Timeline is not affecting the video; better use Transcoding functions in source panel.");

            ImGui::PopStyleColor(1);
        }

        if (close) {
            _exporter.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void SourceControlWindow::DrawFindCutsLoopsDialog(ImVec2 top, ImVec2 rendersize)
{
    static std::unique_ptr<MediaAnalysis> _analysis;
    static std::string _media;
    static bool _skip_gaps = false;
    // an analysis estimated longer than this (s) can skip the gaps of the timeline
    static const double _long_duration = 15.0;
    static bool _long = false;
    // timeline before the dialog, restored on cancel
    static TimeIntervalSet _gaps;
    static TimeIntervalSet _flags;

    if (mediaplayer_find_cuts_loops_) {
        // forget previous analysis, unless of the whole media and not failed
        if (_analysis && (_media != mediaplayer_active_->filename() || _skip_gaps ||
                          (_analysis->finished() && !_analysis->success())))
            _analysis.reset();
        // analyse the whole media
        if (!_analysis) {
            _media = mediaplayer_active_->filename();
            _skip_gaps = false;
            _long = false;
            TimeIntervalSet whole;
            whole.insert(mediaplayer_active_->timeline()->interval());
            _analysis = std::make_unique<MediaAnalysis>(mediaplayer_active_->uri(), whole);
            _analysis->start();
        }
        _gaps = mediaplayer_active_->timeline()->gaps();
        _flags = mediaplayer_active_->timeline()->flags();
        // open dialog (only once)
        ImGui::OpenPopup(DIALOG_FIND_CUTS_LOOPS);
        mediaplayer_find_cuts_loops_ = false;
    }

    // fixed width, height fitting the content (lists of cuts and loops)
    const float dialog_width = buttons_width_ * 3.f;
    ImGui::SetNextWindowSizeConstraints(ImVec2(dialog_width, 0.f), ImVec2(dialog_width, FLT_MAX));
    ImGui::SetNextWindowPos(top + rendersize * 0.5f, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal(DIALOG_FIND_CUTS_LOOPS, NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        const ImVec2 pos = ImGui::GetCursorPos();
        const ImVec2 area = ImGui::GetContentRegionAvail();
        bool close = false;
        ImGui::Spacing();

        // the media changed (or no analysis)
        if (!_analysis || !mediaplayer_active_ || mediaplayer_active_->filename() != _media) {
            _analysis.reset();
            close = true;
        }
        // analysis ongoing
        else if (!_analysis->finished()) {
            ImGui::Spacing();
            ImGui::Text(_skip_gaps ? "Analysing timeline (without gaps):" : "Analysing timeline:");
            ImGui::Text("%s", SystemToolkit::filename(_media).c_str());
            ImGui::Spacing();
            ImGui::ProgressBar(_analysis->progress());
            ImGui::Spacing();
            ImGui::Spacing();
            // stop the worker: closes once finished (cancelled)
            if (ImGui::Button(ICON_FA_TIMES "  Cancel", ImVec2(area.x * 0.3f, 0)))
                _analysis->stop();
            // long analysis of the whole media: offer to restart on the sections of the timeline
            // (once estimated long, stays so)
            _long = _long || _analysis->duration() > _long_duration;
            if (!_skip_gaps && _long && mediaplayer_active_->timeline()->numGaps() > 0) {
                ImGui::SameLine();
                if (ImGui::Button(ICON_FA_CUT "  Skip gaps", ImVec2(area.x * 0.3f, 0))) {
                    _skip_gaps = true;
                    _analysis = std::make_unique<MediaAnalysis>(mediaplayer_active_->uri(),
                                                                mediaplayer_active_->timeline()->sections());
                    _analysis->start();
                }
                if (ImGui::IsItemHovered())
                    ImGuiToolkit::ToolTip("Restart the analysis on the selected sections of the timeline only (faster)");
            }
        }
        // analysis done
        else if (_analysis->success()) {
            Timeline *tl = mediaplayer_active_->timeline();
            const std::vector<GstClockTime> cuts = _analysis->cuts();
            const std::vector<MediaAnalysis::Loop> loops = _analysis->loops();
            const float button_width = area.x * 0.3f;
            const float header_button_width = area.x * 0.4f;

            // height of a line of the lists
            ImGuiToolkit::PushFont(ImGuiToolkit::FONT_MONO);
            const float line_height = ImGui::GetTextLineHeightWithSpacing();
            ImGui::PopFont();

            ///
            /// CUTS: bookmark the first frame of each shot
            ///
            const bool all_flagged = std::all_of(cuts.begin(), cuts.end(),
                                                 [tl](GstClockTime t) { return tl->isFlagged(t); });
            ImGui::AlignTextToFramePadding();
            ImGuiToolkit::PushFont(ImGuiToolkit::FONT_BOLD);
            ImGui::Text(ICON_FA_MAP_MARKER_ALT "  Cuts");
            ImGui::SameLine();
            if (cuts.empty())
                ImGui::TextDisabled("(none found)");
            ImGui::PopFont();
            ImGui::SameLine(pos.x + area.x - header_button_width);
            ImGuiToolkit::PushDisabled(all_flagged);
            if (ImGui::Button(ICON_FA_FLAG "  Add Flags", ImVec2(header_button_width, 0)) && !all_flagged) {
                for (const GstClockTime t : cuts)
                    tl->addFlagAt(t, 0);
                tl->refresh();
            }
            ImGuiToolkit::PopDisabled(all_flagged);
            if (!cuts.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGuiToolkit::ToolTip(all_flagged ? "All cuts are bookmarked as flags"
                                                  : "Add bookmark flag at each cut");

            // list of cuts, scrolling if longer than a few lines
            if (!cuts.empty()) {
                const float cuts_height = line_height * (float) MIN(cuts.size(), 6);
                ImGui::BeginChild("##FindCuts", ImVec2(area.x, cuts_height), false);
                ImGuiToolkit::PushFont(ImGuiToolkit::FONT_MONO);
                for (size_t i = 0; i < cuts.size(); ++i) {
                    char label[64];
                    snprintf(label, 64, "%s%s##cut%d", GstToolkit::time_to_string(cuts[i]).c_str(),
                             tl->isFlagged(cuts[i]) ? "  bookmarked" : "", (int) i);
                    if (ImGui::Selectable(label, false, ImGuiSelectableFlags_DontClosePopups))
                        mediaplayer_active_->seek(cuts[i]);
                    if (ImGui::IsItemHovered())
                        ImGuiToolkit::ToolTip("Go to this cut");
                }
                ImGui::PopFont();
                ImGui::EndChild();
            }

            ///
            /// LOOPS: trim the timeline to the loop selected
            ///
            const bool gaps_changed = tl->gaps() != _gaps;
            ImGui::Spacing();
            ImGui::AlignTextToFramePadding();
            ImGuiToolkit::PushFont(ImGuiToolkit::FONT_BOLD);
            ImGui::Text( ICON_FA_INFINITY "  Loops");
            ImGui::SameLine();
            if (loops.empty())
                ImGui::TextDisabled("(none found)");
            ImGui::PopFont();
            ImGui::SameLine(pos.x + area.x - header_button_width);
            ImGuiToolkit::PushDisabled(!gaps_changed);
            if (ImGui::Button(ICON_FA_UNDO "  Reset", ImVec2(header_button_width, 0)) && gaps_changed) {
                tl->setGaps(_gaps);
                tl->refresh();
            }
            ImGuiToolkit::PopDisabled(!gaps_changed);
            if (gaps_changed && ImGui::IsItemHovered())
                ImGuiToolkit::ToolTip("Restore previous timeline");

            const TimeIntervalSet sections = tl->sections();
            ImGuiToolkit::PushFont(ImGuiToolkit::FONT_MONO);
            for (size_t i = 0; i < loops.size(); ++i) {
                const MediaAnalysis::Loop &l = loops[i];
                const bool current = sections.size() == 1 && *sections.begin() == l.span;
                char label[128];
                // jump back to begin, compared to the usual step between two frames
                const char *jump = l.score <= 1.2f ? "seamless" : l.score <= 1.8f ? "smooth" : "visible jump";
                snprintf(label, 128, "%s - %s  %5.2f s  %s##loop%d",
                         GstToolkit::time_to_string(l.span.begin).c_str(),
                         GstToolkit::time_to_string(l.span.end).c_str(),
                         (double) l.span.duration() / GST_SECOND, jump, (int) i);
                // NB: keep dialog open to try another loop
                if (ImGui::Selectable(label, current, ImGuiSelectableFlags_DontClosePopups) && !current) {
                    // play only [begin, end[ : gaps before and after the loop
                    tl->clearGaps();
                    if (l.span.begin > tl->begin())
                        tl->addGap(tl->begin(), l.span.begin);
                    if (l.span.end < tl->end())
                        tl->addGap(l.span.end, tl->end());
                    tl->refresh();
                    mediaplayer_active_->rewind();
                }
                if (ImGui::IsItemHovered())
                    ImGuiToolkit::ToolTip(current ? "Timeline is trimmed to this loop"
                                                  : "Trim timeline to this loop");
            }
            ImGui::PopFont();

            ///
            /// BUTTONS
            ///
            // cancel: restore the timeline as before the dialog
            ImGui::Spacing();
            ImGui::Spacing();
            if (ImGui::Button(ICON_FA_TIMES "  Cancel", ImVec2(button_width, 0))) {
                tl->setGaps(_gaps);
                tl->clearFlags();
                for (const auto &f : _flags)
                    tl->addFlag(f);
                tl->refresh();
                close = true;
            }
            // ok: keep the changes of the timeline (one undo step)
            ImGui::SameLine(pos.x + area.x - button_width);
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Tab));
            if (ImGui::Button(ICON_FA_CHECK "  Ok", ImVec2(button_width, 0))
                || ImGui::IsKeyPressedMap(ImGuiKey_Enter) || ImGui::IsKeyPressedMap(ImGuiKey_KeyPadEnter)) {
                const bool flags_changed = tl->flags() != _flags;
                if (flags_changed || gaps_changed) {
                    std::ostringstream oss;
                    oss << BaseToolkit::transliterate( SystemToolkit::base_filename( _media ) ) << ": Timeline";
                    if (flags_changed)
                        oss << " flags at cuts";
                    if (flags_changed && gaps_changed)
                        oss << " and";
                    if (gaps_changed && sections.size() == 1)
                        oss << " loop " << GstToolkit::time_to_string(sections.begin()->begin)
                            << " - " << GstToolkit::time_to_string(sections.begin()->end);
                    else if (gaps_changed)
                        oss << " gaps";
                    Action::manager().store(oss.str());
                }
                close = true;
            }
            ImGui::PopStyleColor(1);
        }
        // failed or cancelled (error already logged by the analysis)
        else {
            _analysis.reset();
            close = true;
        }

        if (close)
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void SourceControlWindow::DrawButtonBar(ImVec2 bottom, float width)
{
    // draw box
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    draw_list->AddRectFilled(bottom, bottom + ImVec2(width, buttons_height_), ImGui::GetColorU32(ImGuiCol_FrameBg), h_space_);

    // prepare position to draw text
    ImGui::SetCursorScreenPos(bottom + ImVec2(h_space_, v_space_) );

    // play bar is enabled if only one source selected is enabled
    bool enabled = false;
    bool hasflags = false;
    size_t n_play = 0;
    for (auto source = selection_.begin(); source != selection_.end(); ++source){
        if ( (*source)->active() && (*source)->playable())
            enabled = true;
        if ( (*source)->playing() )
            n_play++;
        MediaSource *ms = dynamic_cast<MediaSource*>(*source);
        if ( ms && ms->mediaplayer() && ms->mediaplayer()->timeline() && ms->mediaplayer()->timeline()->numFlags() > 0 )
            hasflags = true;
    }

    // buttons style for disabled / enabled bar
    if (enabled) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.00f, 0.00f, 0.00f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.14f, 0.14f, 0.5f));
    }
    else {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.6, 0.6, 0.6, 0.5f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.00f, 0.00f, 0.00f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.00f, 0.00f, 0.00f, 0.00f));
    }

    // Always the rewind button
    if (ImGui::Button(ICON_FA_FAST_BACKWARD) && enabled) {
        for (auto source = selection_.begin(); source != selection_.end(); ++source)
            (*source)->replay();
    }
    ImGui::SameLine(0, h_space_);

    // unique play / pause button
    if (n_play < 1 || selection_.size() == n_play) {
        if (n_play) {
            if (ImGui::Button(ICON_FA_PAUSE) && enabled) {
                for (auto source = selection_.begin(); source != selection_.end(); ++source)
                    (*source)->play(false);
                Action::manager().store(std::string("Pause ") +
                                        std::to_string(selection_.size()) +
                                        " sources");
            }
        }
        else {
            if (ImGui::Button(ICON_FA_PLAY) && enabled){
                for (auto source = selection_.begin(); source != selection_.end(); ++source)
                    (*source)->play(true);
                Action::manager().store(std::string("Play ") +
                                        std::to_string(selection_.size()) +
                                        " sources");
            }
        }
    }
    // separate play & pause buttons for disagreeing sources
    else {
        if (ImGui::Button(ICON_FA_PLAY) && enabled) {
            for (auto source = selection_.begin(); source != selection_.end(); ++source)
                (*source)->play(true);
            Action::manager().store(std::string("Play " ) +
                                    std::to_string(selection_.size()) +
                                    " sources");
        }
        ImGui::SameLine(0, h_space_);
        if (ImGui::Button(ICON_FA_PAUSE) && enabled) {
            for (auto source = selection_.begin(); source != selection_.end(); ++source)
                (*source)->play(false);
            Action::manager().store(std::string("Pause ") +
                                    std::to_string(selection_.size()) +
                                    " sources");
        }
    }
    ImGui::SameLine(0, h_space_);
    if (hasflags) {
        if( ImGuiToolkit::ButtonIcon(ICON_VI_FLAG_NEXT, "Go to next flag", enabled) && enabled ) {
            for (auto source = selection_.begin(); source != selection_.end(); ++source) {
                (*source)->call( new Flag( ));
            }
        }
    }

    // restore style
    ImGui::PopStyleColor(3);

    ImGui::SameLine(0, h_space_);
}
