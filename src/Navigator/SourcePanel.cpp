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

#include <string>

#include "NavigatorInternal.h"

#include "IconsFontAwesome5.h"
#include "defines.h"
#include "Settings.h"
#include "Log.h"
#include "Mixer.h"
#include "ActionManager.h"
#include "Player/MediaPlayer.h"
#include "Transcoder.h"
#include "Player/SplitMediaPlayer.h"
#include "Upscaler.h"
#include "Source/MediaSource.h"
#include "Source/MultiFileSource.h"
#include "Source/SourceCallback.h"
#include "Toolkit/SystemToolkit.h"
#include "Toolkit/GstToolkit.h"
#include "Toolkit/ImGuiToolkit.h"
#include "Visitor/ImGuiVisitor.h"
#include "UserInterfaceManager.h"
#include "Draft.h"

#include "Navigator.h"
#include "NavigatorCodec.h"
#include "SourcePanel.h"

// Speed-up of transcoded videos: maximum factor, and shortest duration of the
// sped-up video, which lowers the maximum factor for short videos
#define UPSPEED_MAX 10
#define UPSPEED_MIN_DURATION (1 * GST_SECOND)

// Transcoding options for a video source: codec, upscaling model, speed-up,
// keyframes and audio. Fills `options` with what the user has selected; `enabled` is
// false while a transcoding is running, which freezes all the options.
static void renderTranscodingPanelVideo(MediaPlayer *mp, bool enabled, TranscoderOptions &options)
{
    // transcoding is done at the resolution of the source video: the user
    // preference is kept, but H265 is used locally if H264 cannot encode it
    const int source_width = (int) mp->width();
    const int source_height = (int) mp->height();
    int transcode_profile = Settings::application.transcode_options[1];

    ImGuiToolkit::PushDisabled(!enabled);

    // Codec
    ImGui::SetNextItemWidth(IMGUI_RIGHT_ALIGN);
    if (ComboCodec("##CodecTranscode", &transcode_profile, source_width, source_height))
        // the user selected a codec: change the preference
        Settings::application.transcode_options[1] = transcode_profile;
    ImGui::SameLine(0, IMGUI_SAME_LINE);
    if (ImGuiToolkit::TextButton("Codec")) {
        Settings::application.transcode_options[1] = GstToolkit::H264_RT;
        transcode_profile = GstToolkit::H264_RT;
        ValidateCodecResolution(&transcode_profile, source_width, source_height);
    }

    // Upscaling model, offered only when this build has the ncnn Vulkan
    // backend which performs the inference
    std::string transcode_upscaler = Settings::application.transcode_upscaler;
    if (Upscaler::available()) {
        ImGui::SetNextItemWidth(IMGUI_RIGHT_ALIGN);
        if (ComboUpscaler("##UpscalerTranscode", &transcode_upscaler, source_width, source_height,
                          static_cast<GstToolkit::Profile>(transcode_profile)))
            // the user selected a model: change the preference
            Settings::application.transcode_upscaler = transcode_upscaler;
        ImGui::SameLine(0, IMGUI_SAME_LINE);
        if (ImGuiToolkit::TextButton("Upscale"))
            Settings::application.transcode_upscaler = transcode_upscaler = Upscaler::NONE;
    }
    const int upscale_factor = Upscaler::model(transcode_upscaler).factor;

    // Speed-up factor, limited so that the video produced is not too short:
    // the user preference is kept, but lowered locally for a short video
    const GstClockTime duration = mp->timeline()->duration();
    const int upspeed_max = GST_CLOCK_TIME_IS_VALID(duration)
        ? (int) CLAMP(duration / UPSPEED_MIN_DURATION, 1, UPSPEED_MAX) : 1;
    int transcode_upspeed = MIN(Settings::application.transcode_upspeed, upspeed_max);
    ImGuiToolkit::PushDisabled(upspeed_max < 2);
    ImGui::SetNextItemWidth(IMGUI_RIGHT_ALIGN);
    if (ImGui::SliderInt("##UpspeedTranscode", &transcode_upspeed, 1, MAX(upspeed_max, 2),
                         transcode_upspeed < 2 ? "None" : UNICODE_MULTIPLY "%d"))
        // the user selected a factor: change the preference
        Settings::application.transcode_upspeed = transcode_upspeed = CLAMP(transcode_upspeed, 1, upspeed_max);
    if (ImGui::IsItemHovered() && GST_CLOCK_TIME_IS_VALID(duration)) {
        const std::string tip = transcode_upspeed < 2
            ? std::string("Keep the original speed")
            : "Play " + std::to_string(transcode_upspeed) + " times faster\nDuration "
              + GstToolkit::time_to_string(duration / transcode_upspeed, GstToolkit::TIME_STRING_READABLE);
        ImGuiToolkit::ToolTip(tip.c_str());
    }
    ImGuiToolkit::PopDisabled(upspeed_max < 2);
    ImGui::SameLine(0, IMGUI_SAME_LINE);
    if (ImGuiToolkit::TextButton("Upspeed"))
        Settings::application.transcode_upspeed = transcode_upspeed = 1;

    ImGui::Spacing();
    // Keyframes
    bool force_keyframes = Settings::application.transcode_options[0] != 0;
    ImGuiToolkit::ButtonSwitch( "Fast seek", &force_keyframes,
    "Add frequent keyframes for quick and accurate seeking:\n"
    "smoother backward and bounce playback, loops on timeline\n"
    "sections, jumps to bookmarks and scrubbing.\n"
    "The file is larger.",
    transcode_profile != GstToolkit::JPEG_MULTI);
    Settings::application.transcode_options[0] = force_keyframes ? 1 : 0;
    // audio: upscaling splits the pipeline around the GPU inference,
    // which no audio stream can cross, and speeding up needs the soundtouch
    // plugin to change the tempo, so the switch is forced on otherwise
    const bool upspeed_no_audio = transcode_upspeed > 1 && !GstToolkit::has_feature("pitch");
    const bool audio_forced = upscale_factor > 1 || upspeed_no_audio;
    bool force_no_audio = Settings::application.transcode_options[2] != 0 || audio_forced;
    ImGuiToolkit::ButtonSwitch( "Remove audio", &force_no_audio,
    upscale_factor > 1 ? "Audio tracks cannot be kept when upscaling"
    : upspeed_no_audio ? "Audio tracks cannot be kept when speeding up (GStreamer soundtouch plugin missing)"
                       : "Do not include audio tracks in produced video",
    transcode_profile != GstToolkit::JPEG_MULTI && !audio_forced);
    if (!audio_forced)
        Settings::application.transcode_options[2] = force_no_audio ? 1 : 0;

    ImGuiToolkit::PopDisabled(!enabled);

    options = TranscoderOptions( static_cast<GstToolkit::Profile>(transcode_profile),
                                 force_keyframes, force_no_audio, transcode_upscaler );
    options.upspeed = transcode_upspeed;
}

// Transcoding options for still images (a single image or the images of a
// sequence) of the given resolution: format and upscaling model. Keyframes,
// audio and backward playback have no meaning for images and are not shown.
// `enabled` is false while a transcoding is running, which freezes the options.
static void renderTranscodingPanelImage(int source_width, int source_height, bool enabled, TranscoderOptions &options)
{
    int transcode_format = Settings::application.transcode_image_format;

    ImGuiToolkit::PushDisabled(!enabled);

    // Image format
    ImGui::SetNextItemWidth(IMGUI_RIGHT_ALIGN);
    if (ComboImageFormat("##FormatTranscode", &transcode_format, source_width, source_height))
        // the user selected a format: change the preference
        Settings::application.transcode_image_format = transcode_format;
    ImGui::SameLine(0, IMGUI_SAME_LINE);
    if (ImGuiToolkit::TextButton("Format")) {
        Settings::application.transcode_image_format = GstToolkit::IMAGE_PNG;
        transcode_format = GstToolkit::IMAGE_PNG;
    }

    // Upscaling model. Every model is offered here, including the heavy
    // networks hidden from the video panel: seconds per frame is a fine
    // price to pay for the single frame of an image.
    std::string transcode_upscaler = Settings::application.transcode_upscaler;
    if (Upscaler::available()) {
        ImGui::SetNextItemWidth(IMGUI_RIGHT_ALIGN);
        if (ComboUpscaler("##UpscalerTranscode", &transcode_upscaler, source_width, source_height,
                          static_cast<GstToolkit::Image>(transcode_format)))
            Settings::application.transcode_upscaler = transcode_upscaler;
        ImGui::SameLine(0, IMGUI_SAME_LINE);
        if (ImGuiToolkit::TextButton("Upscale"))
            Settings::application.transcode_upscaler = transcode_upscaler = Upscaler::NONE;
    }

    ImGuiToolkit::PopDisabled(!enabled);

    options = TranscoderOptions( static_cast<GstToolkit::Image>(transcode_format),
                                 transcode_upscaler );
}

static bool renderTranscodingPanel(guint64 id, MediaPlayer *mp)
{
    const float _width = ImGui::GetContentRegionAvail().x IMGUI_RIGHT_ALIGN;
    static Transcoder *transcoder = nullptr;
    static guint64 transcode_id = 0;
    bool ret = false;

    if (mp == nullptr)
        return ret;

    if (Draft::manager().active() || (id != transcode_id && transcoder != nullptr)) {
        // if source changed while transcoding;
        //    show a disabled transcoding panel
        ImGui::BeginChild("header_Transcoding_disabled", ImVec2(_width, ImGui::GetFrameHeightWithSpacing()),
                        false, ImGuiWindowFlags_NoDecoration);
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.f,0.f,0.f,0.f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetColorU32(ImGuiCol_TextDisabled));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.f,0.f,0.f,0.f));
        ImGui::CollapsingHeader("Transcoding", ImGuiTreeNodeFlags_Bullet);
        ImGui::PopStyleColor(3);
        ImGui::EndChild();
        return ret;
    }

    // Transcoding panel
    ImGui::BeginChild("header_Transcoding_enabled", ImVec2(_width, ImGui::GetFrameHeightWithSpacing()),
                    false, ImGuiWindowFlags_NoDecoration);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.f,0.f,0.f,0.f));
    PannelHeader("Transcoding", Settings::application.pannel_source, 2);
    ImGui::PopStyleColor();
    ImGui::EndChild();

    if (Settings::application.pannel_source[2]) {

        // A still image is re-encoded to another image format, a video to a
        // codec: only the options differ, everything around them is common.
        TranscoderOptions transcode_options;
        if (mp->isImage())
            renderTranscodingPanelImage((int) mp->width(), (int) mp->height(), transcoder == nullptr, transcode_options);
        else
            renderTranscodingPanelVideo(mp, transcoder == nullptr, transcode_options);

        // Start transcoding if not already started for current source
        if (transcoder == nullptr) {
            if (ImGui::Button(ICON_FA_FILE_EXPORT ICON_FA_FILE_IMPORT " Transcode", ImVec2(IMGUI_RIGHT_ALIGN,0))) {
                transcode_id = id;
                // a split media is transcoded into a single video
                SplitMediaPlayer *smp = dynamic_cast<SplitMediaPlayer *>(mp);
                if (smp)
                    transcoder = new Transcoder(smp->files());
                else
                    transcoder = new Transcoder(gst_uri_get_location(mp->uri().c_str()));
                if (!transcoder->start(transcode_options)) {
                    Log::Warning("Failed to start transcoding: %s", transcoder->error().c_str());
                    delete transcoder;
                    transcoder = nullptr;
                    transcode_id = 0;
                }
            }
            ImGui::SameLine();
            if (mp->isImage())
                ImGuiToolkit::HelpToolTip("Save the image file in the specified format.\n\n "
                        ICON_FA_FILE_IMAGE "  The new image file will replace the current one in the source. "
                        "Current file is not affected. New file is saved in the same folder.\n\n "
                        ICON_FA_MAGIC "  Upscale will enlarge the image with a neural "
                        "network model. Models are downloaded on first run. "
                        "Largest and slowest ones give the best result.");
            else
                ImGuiToolkit::HelpToolTip("Re-encode and save the video file using the specified codec and options.\n\n "
                        ICON_FA_FILE_VIDEO "  The new video file will replace the current one in the source. "
                        "Current file is not affected. New file is saved in the same folder.\n\n "
                        ICON_FA_MAGIC "  Upscale will enlarge every frame with a neural "
                        "network model. Models are downloaded on first run. "
                        "Process can be very slow for high resolution. Audio track is not kept.");
        }

        if (transcoder != nullptr) {
            if (transcoder->finished()) {
                if (transcoder->success()) {
                    Log::Notify("Transcoding successful: %s", transcoder->outputFilename().c_str());
                    // reload source with new file
                    Source *src = Mixer::manager().findSource(transcode_id);
                    if (src != nullptr) {
                        // create MultiFile source from generated jpeg
                        if (transcoder->isImageSequence()) {
                            std::list<std::string> files = SystemToolkit::list_directory(transcoder->outputFilename(), {"*.jpg", "*.jpeg", "*.png"});
                            Source *mfs = Mixer::manager().createSourceMultifile(files, 30);
                            // replace source in session by new multifile source
                            Mixer::manager().replaceSource(src, mfs);
                        }
                        // General case; replace source in session by new media source
                        else {
                            Source *ms = Mixer::manager().createSourceFile(transcoder->outputFilename());
                            Mixer::manager().replaceSource(src, ms);
                        }
                    }
                    ret = true;
                }
                else
                    Log::Warning("Transcoding interrupted (%s)", transcoder->error().c_str());
                // all done in any case
                delete transcoder;
                transcoder = nullptr;
                transcode_id = 0;
            }
            else {
                float progress = transcoder->progress();
                // the status tells about the long preliminary steps of
                // upscaling (fetching the model, initializing the GPU)
                std::string status = transcoder->status();
                if (status.empty() && progress < EPSILON)
                    status = " Working...";
                ImGui::ProgressBar(progress, ImVec2(IMGUI_RIGHT_ALIGN,0),
                                   status.empty() ? nullptr : status.c_str());
                ImGui::SameLine();
                if (ImGui::Button( ICON_FA_TIMES " Cancel", ImVec2(0,0)) ||
                    Mixer::manager().findSource(transcode_id) == nullptr ) {
                    // cancel transcoding by user or source removed
                    transcoder->stop();
                }
            }
        }
    }
    else {
        if (transcoder != nullptr && !transcoder->finished()) {
            ImVec2 pos_tmp = ImGui::GetCursorPos();
            ImVec2 space_size = ImGui::CalcTextSize(" Transcoding ", NULL);
            space_size.x += ImGui::GetTextLineHeightWithSpacing() * 2.f;
            space_size.y = -ImGui::GetTextLineHeightWithSpacing() - ImGui::GetStyle().ItemSpacing.y;
            ImGui::SetCursorPos( pos_tmp + space_size );
            ImGui::Text("( %d %% )", (int)(100.0 * transcoder->progress()));
            ImGui::SetCursorPos( pos_tmp );
        }
    }

    return ret;
}

static bool renderTranscodingPanelMultifile(guint64 id, MultiFileSource *mfs)
{
    const float _width = ImGui::GetContentRegionAvail().x IMGUI_RIGHT_ALIGN;
    static SequenceTranscoder *transcoder = nullptr;
    static guint64 transcode_id = 0;
    bool ret = false;

    const MultiFileSequence sequence = mfs->sequence();
    if (!sequence.valid())
        return ret;

    if (Draft::manager().active() || (id != transcode_id && transcoder != nullptr)) {
        // if source changed while transcoding;
        //    show a disabled transcoding panel
        ImGui::BeginChild("header_Transcodingmf_disabled", ImVec2(_width, ImGui::GetFrameHeightWithSpacing()),
                        false, ImGuiWindowFlags_NoDecoration);
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.f,0.f,0.f,0.f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetColorU32(ImGuiCol_TextDisabled));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.f,0.f,0.f,0.f));
        ImGui::CollapsingHeader("Transcoding", ImGuiTreeNodeFlags_Bullet);
        ImGui::PopStyleColor(3);
        ImGui::EndChild();
        return ret;
    }

    // Transcoding panel
    ImGui::BeginChild("header_Transcodingmf_enabled", ImVec2(_width, ImGui::GetFrameHeightWithSpacing()),
                    false, ImGuiWindowFlags_NoDecoration);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.f,0.f,0.f,0.f));
    PannelHeader("Transcoding", Settings::application.pannel_source, 2);
    ImGui::PopStyleColor();
    ImGui::EndChild();

    if (Settings::application.pannel_source[2]) {

        // the images of the sequence are re-encoded as a single image
        TranscoderOptions transcode_options;
        renderTranscodingPanelImage((int) sequence.width, (int) sequence.height, transcoder == nullptr, transcode_options);

        // Start transcoding if not already started for current source
        if (transcoder == nullptr) {
            if (ImGui::Button(ICON_FA_FILE_EXPORT ICON_FA_FILE_IMPORT " Transcode", ImVec2(IMGUI_RIGHT_ALIGN,0))) {
                // list of the images of the sequence, from its location pattern
                std::list<std::string> files;
                for (int i = sequence.min; i <= sequence.max; ++i) {
                    char filename[4096];
                    snprintf(filename, sizeof(filename), sequence.location.c_str(), i);
                    files.push_back(filename);
                }
                transcode_id = id;
                transcoder = new SequenceTranscoder(files);
                if (!transcoder->start(transcode_options)) {
                    Log::Warning("Failed to start transcoding: %s", transcoder->error().c_str());
                    delete transcoder;
                    transcoder = nullptr;
                    transcode_id = 0;
                }
            }
            ImGui::SameLine();
            ImGuiToolkit::HelpToolTip("Re-encode the images of the sequence in the specified format.\n\n "
                    ICON_FA_FOLDER "  The new images will be used by the source as a sequence. "
                    "Current files are not affected. New files are created in a new folder next to them.\n\n "
                    ICON_FA_MAGIC "  Upscale will enlarge every image with a neural "
                    "network model. Models are downloaded on first run. "
                    "Largest and slowest ones give the best result.");
        }

        if (transcoder != nullptr) {
            if (transcoder->finished()) {
                if (transcoder->success()) {
                    Log::Notify("Transcoding successful: %s", transcoder->outputFolder().c_str());
                    // replace source in session by a new multifile source of the new images
                    MultiFileSource *src = dynamic_cast<MultiFileSource *>(Mixer::manager().findSource(transcode_id));
                    if (src != nullptr) {
                        Source *s = Mixer::manager().createSourceMultifile(transcoder->outputFiles(), src->framerate());
                        MultiFileSource *newmfs = dynamic_cast<MultiFileSource *>(s);
                        if (newmfs != nullptr) {
                            // same numbering: keep the timeline and loop of the source
                            // (NB: framerate is the same, so timing is the same)
                            newmfs->mediaplayer()->setLoop(src->mediaplayer()->loop());
                            newmfs->mediaplayer()->setTimeline(*src->mediaplayer()->timeline());
                            Mixer::manager().replaceSource(src, newmfs);
                        }
                        else
                            Log::Warning("Invalid sequence of transcoded images in %s", transcoder->outputFolder().c_str());
                    }
                    ret = true;
                }
                else
                    Log::Warning("Transcoding interrupted (%s)", transcoder->error().c_str());
                // all done in any case
                delete transcoder;
                transcoder = nullptr;
                transcode_id = 0;
            }
            else {
                float progress = transcoder->progress();
                std::string status = transcoder->status();
                if (status.empty() && progress < EPSILON)
                    status = " Working...";
                ImGui::ProgressBar(progress, ImVec2(IMGUI_RIGHT_ALIGN,0),
                                   status.empty() ? nullptr : status.c_str());
                ImGui::SameLine();
                if (ImGui::Button( ICON_FA_TIMES " Cancel", ImVec2(0,0)) ||
                    Mixer::manager().findSource(transcode_id) == nullptr ) {
                    // cancel transcoding by user or source removed
                    transcoder->stop();
                }
            }
        }
    }
    else {
        if (transcoder != nullptr && !transcoder->finished()) {
            ImVec2 pos_tmp = ImGui::GetCursorPos();
            ImVec2 space_size = ImGui::CalcTextSize(" Transcoding ", NULL);
            space_size.x += ImGui::GetTextLineHeightWithSpacing() * 2.f;
            space_size.y = -ImGui::GetTextLineHeightWithSpacing() - ImGui::GetStyle().ItemSpacing.y;
            ImGui::SetCursorPos( pos_tmp + space_size );
            ImGui::Text("( %d %% )", (int)(100.0 * transcoder->progress()));
            ImGui::SetCursorPos( pos_tmp );
        }
    }

    return ret;
}

// Source pannel : *s was checked before
void SourcePanel::Render(Navigator *navigator, Source *s, const ImVec2 &iconsize, bool reset)
{
    // index of this source in the Navigator, given at every frame
    const int selected_index = navigator->selectedPannelSource();
    if (s == nullptr || View::isSwitchingView(Settings::application.current_view))
        return;

    // Next window is a side pannel
    const ImGuiStyle& style = ImGui::GetStyle();
    if (beginPannelWindow("##navigatorSource"))
    {
        ///
        /// TITLE
        ///
        ImGuiToolkit::PushFont(ImGuiToolkit::FONT_LARGE);
        ImGui::SetCursorPosY(0.5f * (iconsize.y - ImGui::GetTextLineHeight()));
        ImGui::Text("Source");

        // index indicator
        ImGui::SetCursorPos(ImVec2(pannel_width_ - 2.8f * ImGui::GetTextLineHeightWithSpacing(), IMGUI_TOP_ALIGN));

        // NB: a source of a hidden ViewSpace is shown in pannel without being current
        if (Mixer::manager().indexCurrentSource() < 0
            && Mixer::manager().viewSpaceShown(s->viewSpace()))
            Mixer::manager().setCurrentIndex(selected_index);
        ImGui::TextDisabled("#%d", selected_index);

        ImGui::PopFont();

        // name
        std::string sname = s->name();
        ImGui::SetCursorPosY(width_ - style.WindowPadding.x);
        ImGui::SetNextItemWidth(IMGUI_RIGHT_ALIGN);
        if (ImGuiToolkit::InputText("Name", &sname) ){
            Mixer::manager().renameSource(s, sname);
        }

        ///
        /// Source pannel
        ///
        static ImGuiVisitor v;
        if (reset)
            v.reset();
        s->accept(v);

        ///
        /// Transcoding panel for media player and MultiFileSource
        /// (no transcoding of audio files)
        ///
        if (!s->failed()) {
            MultiFileSource* mfs = dynamic_cast<MultiFileSource*>(s);
            MediaSource* ms = dynamic_cast<MediaSource*>(s);
            if (mfs != nullptr) {
                if (renderTranscodingPanelMultifile(mfs->id(), mfs))
                    v.reset();
            }
            else if (ms != nullptr && ms->hasImage()) {
                if (renderTranscodingPanel(ms->id(), ms->mediaplayer()))
                    v.reset();
            }
        }

        ///
        /// ACTION BUTTONS PANEL if not loading
        ///
        ImGui::Text(" ");
        if (s->ready() || s->failed()) {

            ImVec2 size = ImVec2(ImGui::GetContentRegionAvail().x, 0);

            ImGuiToolkit::PushDisabled(Draft::manager().active());

            // clone button (not for sources without image)
            if ( s->hasImage() ) {
                if ( s->failed() )
                    ImGuiToolkit::ButtonDisabled( ICON_FA_SHARE_SQUARE " Clone & Filter", size);
                else if ( ImGui::Button( ICON_FA_SHARE_SQUARE " Clone & Filter", size) ) {
                    Mixer::manager().addSource ( (Source *) Mixer::manager().createSourceClone() );
                    UserInterface::manager().showPannel(  Mixer::manager().numSource() );
                }
            }

            // replace button
            if ( ImGui::Button( ICON_FA_PLUS_SQUARE " Replace", ImVec2((size.x - IMGUI_SAME_LINE)/2.f, 0)) ) {

                // prepare panel for new source of same type
                std::string_view t = s->type();
                if ( t == SOURCE_TYPE_MEDIA || t == SOURCE_TYPE_AUDIO || t == SOURCE_TYPE_CLONE )
                    Settings::application.source.new_type = Navigator::SOURCE_FILE;
                else if ( t == SOURCE_TYPE_MULTI_FILE || t == SOURCE_TYPE_SPLIT_MEDIA )
                    Settings::application.source.new_type = Navigator::SOURCE_SEQUENCE;
                else if ( t == SOURCE_TYPE_PATTERN || t == SOURCE_TYPE_TEXT
                          || t == SOURCE_TYPE_GENERIC_STREAM || t == SOURCE_TYPE_SHADER )
                    Settings::application.source.new_type = Navigator::SOURCE_GENERATED;
                else
                    Settings::application.source.new_type = Navigator::SOURCE_CONNECTED;

                // switch to panel new source
                navigator->showPannelSource(NAV_NEW);
                // set source to be replaced
                navigator->setSourceToReplace(s);
            }

            // delete button
            ImGui::SameLine(0, IMGUI_SAME_LINE);
            if ( ImGui::Button( ACTION_DELETE, ImVec2((size.x - IMGUI_SAME_LINE)/2.f, 0)) ) {
                Mixer::manager().deleteSource(s);
                Action::manager().store(sname + std::string(": Deleted"));
            }

            ImGuiToolkit::PopDisabled(Draft::manager().active());

            // delete all button
            if ( Mixer::manager().session()->failedSources().size() > 1 &&
                Mixer::manager().session()->find(s) != Mixer::manager().session()->end() && s->failed()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(IMGUI_COLOR_FAILED, 1.));
                if ( ImGui::Button( ICON_FA_REDO_ALT " Retry all", ImVec2((size.x - IMGUI_SAME_LINE)/2.f, 0)) ) {
                    auto failedsources = Mixer::manager().session()->failedSources();
                    for (auto sit = failedsources.cbegin(); sit != failedsources.cend(); ++sit) {
                        Source *s = Mixer::manager().findSource( (*sit)->id() );
                        if (s)
                            Mixer::manager().recreateSource( s );
                    }
                }
                ImGui::SameLine(0, IMGUI_SAME_LINE);
                if ( ImGui::Button( ICON_FA_BACKSPACE " Delete all", ImVec2((size.x - IMGUI_SAME_LINE)/2.f, 0)) ) {
                    auto failedsources = Mixer::manager().session()->failedSources();
                    for (auto sit = failedsources.cbegin(); sit != failedsources.cend(); ++sit) {
                        Mixer::manager().deleteSource( Mixer::manager().findSource( (*sit)->id() ) );
                    }
                }
                ImGui::PopStyleColor(1);
            }
        }
        ImGui::End();
    }
}
