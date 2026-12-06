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

#include <ctime>
#include <cstring>
#include <set>
#include <algorithm>
#include <functional>
#include <iomanip>
#include <sstream>

#include <glad/glad.h>
#include <glib.h>
#include <gst/gst.h>
#include <gst/app/gstappsrc.h>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <tinyxml2.h>

#include "imgui.h"

#include "defines.h"
#include "Log.h"
#include "Toolkit/SystemToolkit.h"
#include "SessionCreator.h"

#include "MediaPreviews.h"

// #define MEDIAPREVIEW_DEBUG

// file names in settings folder
#define MEDIA_PREVIEW_FOLDER "previews"
#define MEDIA_PREVIEW_INDEX "index.xml"
// version of stored previews (previous versions are discarded)
#define MEDIA_PREVIEW_VERSION 2
// remove previews not used for 90 days
#define MEDIA_PREVIEW_UNUSED_DELAY (90UL * 24UL * 3600UL)
// maximum number of previews stored
#define MEDIA_PREVIEW_MAX_STORED 2000
// maximum number of previews uploaded to GPU per frame
#define MEDIA_PREVIEW_MAX_UPLOAD 8
// size of the atlas texture (if supported)
#define MEDIA_PREVIEW_ATLAS_SIZE 2048
// timeout for GStreamer operations (in units of 100 ms)
#define MEDIA_PREVIEW_TIMEOUT 50

// previews fit in maximum size, keeping aspect ratio
#define MEDIA_PREVIEW_CAPS "video/x-raw,format=RGB,width=[1," G_STRINGIFY(MEDIA_PREVIEW_WIDTH) \
                           "],height=[1," G_STRINGIFY(MEDIA_PREVIEW_HEIGHT) "],pixel-aspect-ratio=1/1"

//
// GStreamer helpers
//

// get the error message on the bus of a pipeline, if any (empty otherwise)
static std::string pipelineError(GstElement *pipeline)
{
    std::string ret;
    GstBus *bus = gst_element_get_bus(pipeline);
    GstMessage *msg = gst_bus_pop_filtered(bus, GST_MESSAGE_ERROR);
    if (msg) {
        GError *error = nullptr;
        gst_message_parse_error(msg, &error, NULL);
        ret = error ? error->message : "error";
        g_clear_error(&error);
        gst_message_unref(msg);
    }
    gst_object_unref(bus);
    return ret;
}

// wait for the asynchronous state change of the pipeline to complete
// returns false on error, timeout or if stop is requested
static bool waitState(GstElement *pipeline, const std::atomic<bool> &stop)
{
    for (int t = 0; t < MEDIA_PREVIEW_TIMEOUT && !stop; ++t) {
        GstStateChangeReturn ret = gst_element_get_state(pipeline, NULL, NULL, 100 * GST_MSECOND);
        if (ret == GST_STATE_CHANGE_SUCCESS || ret == GST_STATE_CHANGE_NO_PREROLL)
            return true;
        if (ret == GST_STATE_CHANGE_FAILURE || !pipelineError(pipeline).empty())
            return false;
    }
    return false;
}

// copy the RGB image of a sample (at most MEDIA_PREVIEW_WIDTH x MEDIA_PREVIEW_HEIGHT)
static bool sampleToImage(GstSample *sample, MediaPreviewImage &image)
{
    bool ret = false;
    GstVideoInfo info;
    GstCaps *caps = gst_sample_get_caps(sample);
    GstBuffer *buffer = gst_sample_get_buffer(sample);
    if (caps && buffer && gst_video_info_from_caps(&info, caps)
        && GST_VIDEO_INFO_FORMAT(&info) == GST_VIDEO_FORMAT_RGB
        && GST_VIDEO_INFO_WIDTH(&info) > 0 && GST_VIDEO_INFO_WIDTH(&info) <= MEDIA_PREVIEW_WIDTH
        && GST_VIDEO_INFO_HEIGHT(&info) > 0 && GST_VIDEO_INFO_HEIGHT(&info) <= MEDIA_PREVIEW_HEIGHT) {
        GstVideoFrame frame;
        if (gst_video_frame_map(&frame, &info, buffer, GST_MAP_READ)) {
            image.width = GST_VIDEO_INFO_WIDTH(&info);
            image.height = GST_VIDEO_INFO_HEIGHT(&info);
            // copy line by line (stride can be larger than the line)
            const size_t line = image.width * 3;
            const guint8 *data = (const guint8 *) GST_VIDEO_FRAME_PLANE_DATA(&frame, 0);
            const gint stride = GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0);
            image.rgb.resize(line * image.height);
            for (int l = 0; l < image.height; ++l)
                memcpy(image.rgb.data() + l * line, data + l * stride, line);
            gst_video_frame_unmap(&frame);
            ret = true;
        }
    }
    return ret;
}

///
/// Pipeline with an appsrc and an appsink, kept alive to convert successive images
/// (e.g. jpeg encoding or decoding)
///
struct ImagePipeline
{
    std::string description_;
    std::string caps_;
    GstElement *pipeline_;
    GstAppSrc *src_;
    GstAppSink *sink_;
    guint64 count_;

    ImagePipeline(const std::string &description, const std::string &caps)
        : description_(description), caps_(caps), pipeline_(nullptr), src_(nullptr), sink_(nullptr), count_(0)
    {
    }

    ~ImagePipeline()
    {
        close();
    }

    bool open()
    {
        GError *error = NULL;
        pipeline_ = gst_parse_launch(("appsrc name=src ! " + description_ + " ! appsink name=sink").c_str(), &error);
        if (error != NULL) {
            Log::Warning("MediaPreviews: Could not create pipeline: %s", error->message);
            g_clear_error(&error);
            close();
            return false;
        }
        src_  = GST_APP_SRC( gst_bin_get_by_name(GST_BIN(pipeline_), "src") );
        sink_ = GST_APP_SINK( gst_bin_get_by_name(GST_BIN(pipeline_), "sink") );
        if (!src_ || !sink_) {
            close();
            return false;
        }

        // source of images in time format
        g_object_set(G_OBJECT(src_), "format", GST_FORMAT_TIME, "is-live", FALSE, NULL);
        GstCaps *caps = gst_caps_from_string(caps_.c_str());
        gst_app_src_set_caps(src_, caps);
        gst_caps_unref(caps);
        // get images as soon as converted
        g_object_set(G_OBJECT(sink_), "sync", FALSE, NULL);

        count_ = 0;
        if (gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
            close();
            return false;
        }
        return true;
    }

    void close()
    {
        if (src_)
            gst_object_unref(src_);
        if (sink_)
            gst_object_unref(sink_);
        if (pipeline_) {
            gst_element_set_state(pipeline_, GST_STATE_NULL);
            gst_object_unref(pipeline_);
        }
        pipeline_ = nullptr;
        src_ = nullptr;
        sink_ = nullptr;
    }

    // convert data (with the given caps, if any)
    // returns the converted sample (to unref), or nullptr on failure
    GstSample *convert(const unsigned char *data, size_t size, const std::atomic<bool> &stop,
                       const std::string &caps = std::string())
    {
        GstSample *sample = nullptr;

        // change caps of data
        if (!caps.empty() && caps != caps_) {
            caps_ = caps;
            if (src_) {
                GstCaps *c = gst_caps_from_string(caps_.c_str());
                gst_app_src_set_caps(src_, c);
                gst_caps_unref(c);
            }
        }

        // (re)open pipeline if needed
        if (pipeline_ == nullptr && !open())
            return sample;

        // push a buffer with the data
        GstBuffer *buffer = gst_buffer_new_allocate(NULL, size, NULL);
        gst_buffer_fill(buffer, 0, data, size);
        GST_BUFFER_PTS(buffer) = count_ * GST_SECOND;
        GST_BUFFER_DURATION(buffer) = GST_SECOND;
        ++count_;
        if (gst_app_src_push_buffer(src_, buffer) == GST_FLOW_OK) {
            // wait for the converted sample
            for (int t = 0; t < MEDIA_PREVIEW_TIMEOUT && !stop && sample == nullptr; ++t) {
                sample = gst_app_sink_try_pull_sample(sink_, 100 * GST_MSECOND);
                if (sample == nullptr) {
                    std::string error = pipelineError(pipeline_);
                    if (!error.empty()) {
                        Log::Info("MediaPreviews: %s", error.c_str());
                        break;
                    }
                }
            }
        }

        // reset pipeline after failure
        if (sample == nullptr)
            close();

        return sample;
    }
};

// grab a frame of a video or an image file, scaled and letterboxed to the preview size
static bool grabFrame(const std::string &path, MediaPreviewImage &image, const std::atomic<bool> &stop)
{
    bool ret = false;

    // pipeline uridecodebin -> videoconvert -> videoscale -> RGB caps -> appsink
    GstElement *pipeline = gst_pipeline_new("preview");
    GstElement *decoder  = gst_element_factory_make("uridecodebin", NULL);
    GstElement *convert  = gst_element_factory_make("videoconvert", NULL);
    GstElement *scale    = gst_element_factory_make("videoscale", NULL);
    GstElement *filter   = gst_element_factory_make("capsfilter", NULL);
    GstElement *sink     = gst_element_factory_make("appsink", NULL);
    if (!pipeline || !decoder || !convert || !scale || !filter || !sink) {
        for (GstElement *e : { pipeline, decoder, convert, scale, filter, sink })
            if (e)
                gst_object_unref(e);
        return ret;
    }
    gst_bin_add_many(GST_BIN(pipeline), decoder, convert, scale, filter, sink, NULL);
    gst_element_link_many(convert, scale, filter, sink, NULL);

    // output size fitting in preview size; videoscale keeps aspect ratio
    GstCaps *caps = gst_caps_from_string(MEDIA_PREVIEW_CAPS);
    g_object_set(G_OBJECT(filter), "caps", caps, NULL);
    gst_caps_unref(caps);
    g_object_set(G_OBJECT(sink), "sync", FALSE, "max-buffers", 1, NULL);

    // uri of the file, decoded in software
    gchar *uri = gst_filename_to_uri(path.c_str(), NULL);
    g_object_set(G_OBJECT(decoder), "uri", uri, NULL);
    g_free(uri);
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(decoder), "force-sw-decoders"))
        g_object_set(G_OBJECT(decoder), "force-sw-decoders", TRUE, NULL);

    // link only the first video stream of the decoder
    g_signal_connect(decoder, "pad-added", G_CALLBACK(+[](GstElement *, GstPad *pad, gpointer data) {
        GstPad *sinkpad = gst_element_get_static_pad(GST_ELEMENT(data), "sink");
        if (!gst_pad_is_linked(sinkpad)) {
            GstCaps *padcaps = gst_pad_get_current_caps(pad);
            if (padcaps == nullptr)
                padcaps = gst_pad_query_caps(pad, NULL);
            if (padcaps) {
                if (gst_caps_get_size(padcaps) > 0
                    && g_str_has_prefix(gst_structure_get_name(gst_caps_get_structure(padcaps, 0)), "video/"))
                    gst_pad_link(pad, sinkpad);
                gst_caps_unref(padcaps);
            }
        }
        gst_object_unref(sinkpad);
    }), convert);

    // preroll
    gst_element_set_state(pipeline, GST_STATE_PAUSED);
    if (waitState(pipeline, stop)) {

        // for videos, seek a little forward to avoid black first frames
        gint64 duration = 0;
        if (gst_element_query_duration(pipeline, GST_FORMAT_TIME, &duration)
            && duration > 2 * (gint64) GST_SECOND) {
            if (gst_element_seek_simple(pipeline, GST_FORMAT_TIME,
                                        (GstSeekFlags) (GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT),
                                        duration / 10))
                waitState(pipeline, stop);
        }

        // get the prerolled frame
        GstSample *sample = gst_app_sink_try_pull_preroll(GST_APP_SINK(sink), GST_SECOND);
        if (sample) {
            ret = sampleToImage(sample, image);
            gst_sample_unref(sample);
        }
    }

    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);

    return ret;
}

// create the preview of a media file
static bool generatePreview(const std::string &path, ImagePipeline &decoder,
                            MediaPreviewImage &image, const std::atomic<bool> &stop)
{
    // session file: decode its thumbnail
    if (SystemToolkit::has_extension(path, VIMIX_FILE_EXT)) {
        std::vector<unsigned char> jpeg = SessionCreator::thumbnailJpeg(path);
        if (jpeg.empty())
            return false;
        GstSample *sample = decoder.convert(jpeg.data(), jpeg.size(), stop);
        if (sample == nullptr)
            return false;
        bool ret = sampleToImage(sample, image);
        gst_sample_unref(sample);
        return ret;
    }

    // other media file: grab a frame
    return grabFrame(path, image, stop);
}

//
// MediaPreviews
//

MediaPreviews::MediaPreviews() : stop_(true), atlas_(0), atlas_size_(0),
    atlas_columns_(0), atlas_rows_(0), last_frame_(-1)
{
}

void MediaPreviews::init()
{
    if (worker_.joinable())
        return;

    // folder where to store previews
    folder_ = SystemToolkit::full_filename(SystemToolkit::settings_path(), MEDIA_PREVIEW_FOLDER);
    if ( !SystemToolkit::file_exists(folder_) && !SystemToolkit::create_directory(folder_) ) {
        Log::Warning("MediaPreviews: Cannot create folder %s", folder_.c_str());
        folder_.clear();
    }

    // start background thread
    stop_ = false;
    worker_ = std::thread(&MediaPreviews::work, this);
}

void MediaPreviews::terminate()
{
    // stop background thread
    if (worker_.joinable()) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        condition_.notify_all();
        worker_.join();

        // save the stored previews
        saveIndex();
    }

    // free GPU memory
    if (atlas_)
        glDeleteTextures(1, &atlas_);
    atlas_ = 0;
    slots_.clear();
    items_.clear();
}

bool MediaPreviews::preview(const std::string &path, unsigned int *texture, ImVec2 *uv0, ImVec2 *uv1, float *aspect)
{
    // once per frame, upload the previews created in background
    const int frame = ImGui::GetFrameCount();
    if (frame != last_frame_) {
        last_frame_ = frame;
        uploadResults();
    }

    Item &item = items_[path];
    item.last_drawn = frame;

    // preview is in the atlas
    if (item.state == PREVIEW_RESIDENT) {
        // texture coordinates of the image in its slot (inset by half a texel to avoid bleeding)
        const float x = (float) ((item.slot % atlas_columns_) * MEDIA_PREVIEW_WIDTH);
        const float y = (float) ((item.slot / atlas_columns_) * MEDIA_PREVIEW_HEIGHT);
        const float s = (float) atlas_size_;
        *texture = atlas_;
        *uv0 = ImVec2( (x + 0.5f) / s, (y + 0.5f) / s );
        *uv1 = ImVec2( (x + item.width - 0.5f) / s, (y + item.height - 0.5f) / s );
        *aspect = (float) item.width / (float) item.height;
        return true;
    }

    // request the preview
    if (item.state == PREVIEW_UNKNOWN && worker_.joinable()) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            requests_.push_back(path);
        }
        condition_.notify_one();
        item.state = PREVIEW_QUEUED;
    }

    return false;
}

void MediaPreviews::createAtlas()
{
    // size of the atlas, a grid of slots of preview size
    GLint max_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
    atlas_size_ = MINI(MEDIA_PREVIEW_ATLAS_SIZE, (int) max_size);
    atlas_columns_ = atlas_size_ / MEDIA_PREVIEW_WIDTH;
    atlas_rows_ = atlas_size_ / MEDIA_PREVIEW_HEIGHT;
    slots_.assign(atlas_columns_ * atlas_rows_, std::string());

    glGenTextures(1, &atlas_);
    glBindTexture(GL_TEXTURE_2D, atlas_);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGB8, atlas_size_, atlas_size_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
}

int MediaPreviews::freeSlot()
{
    // an empty slot
    auto empty = std::find(slots_.begin(), slots_.end(), std::string());
    if (empty != slots_.end())
        return (int) (empty - slots_.begin());

    // otherwise the slot least recently drawn
    int slot = -1;
    int oldest = last_frame_ + 1;
    for (size_t s = 0; s < slots_.size(); ++s) {
        const int drawn = items_[slots_[s]].last_drawn;
        if (drawn < oldest) {
            oldest = drawn;
            slot = (int) s;
        }
    }

    // its preview is no longer in the atlas (will be loaded again if needed)
    if (slot >= 0) {
        Item &evicted = items_[slots_[slot]];
        evicted.state = PREVIEW_UNKNOWN;
        evicted.slot = -1;
        slots_[slot].clear();
    }

    return slot;
}

void MediaPreviews::uploadResults()
{
    // get some of the results of the background thread
    std::list<Result> ready;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        while (!results_.empty() && ready.size() < MEDIA_PREVIEW_MAX_UPLOAD) {
            ready.splice(ready.end(), results_, results_.begin());
        }
    }
    if (ready.empty())
        return;

    if (atlas_ == 0)
        createAtlas();

    // (lines of RGB images are not aligned)
    GLint alignment = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glBindTexture(GL_TEXTURE_2D, atlas_);
    for (const Result &r : ready) {
        Item &item = items_[r.path];
        // no preview possible
        if (r.image.rgb.empty()) {
            item.state = PREVIEW_FAILED;
            continue;
        }
        // copy preview in a slot of the atlas (top left corner)
        int slot = freeSlot();
        if (slot < 0) {
            item.state = PREVIEW_UNKNOWN;
            continue;
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0,
                        (slot % atlas_columns_) * MEDIA_PREVIEW_WIDTH,
                        (slot / atlas_columns_) * MEDIA_PREVIEW_HEIGHT,
                        r.image.width, r.image.height,
                        GL_RGB, GL_UNSIGNED_BYTE, r.image.rgb.data());
        slots_[slot] = r.path;
        item.slot = slot;
        item.width = r.image.width;
        item.height = r.image.height;
        item.state = PREVIEW_RESIDENT;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
}

//
// Background thread
//

void MediaPreviews::work()
{
    // get stored previews, and remove obsolete ones
    loadIndex();
    cleanup();

    // jpeg encoder and decoder for previews
    ImagePipeline encoder("videoconvert ! jpegenc quality=85",
                          "video/x-raw,format=RGB,width=" G_STRINGIFY(MEDIA_PREVIEW_WIDTH)
                          ",height=" G_STRINGIFY(MEDIA_PREVIEW_HEIGHT) ",framerate=0/1");
    ImagePipeline decoder("jpegdec ! videoconvert ! videoscale ! " MEDIA_PREVIEW_CAPS,
                          "image/jpeg,parsed=(boolean)true,framerate=0/1");

    while (true) {

        // wait for a request (most recent first)
        std::string path;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            condition_.wait(lock, [this]{ return stop_ || !requests_.empty(); });
            if (stop_)
                break;
            path = requests_.back();
            requests_.pop_back();
        }

#ifdef MEDIAPREVIEW_DEBUG
        gint64 start = g_get_monotonic_time();
        const char *action = "Failed";
#endif
        Result result;
        result.path = path;

        // the media file exists
        const unsigned long mtime = SystemToolkit::file_modification_time(path);
        if (mtime > 0) {
            IndexEntry &entry = index_[path];
            const bool uptodate = !entry.id.empty() && entry.mtime == mtime;
            const std::string jpegfile = SystemToolkit::full_filename(folder_, entry.id + ".jpg");

            // load the stored preview
            if (uptodate && !entry.failed && !folder_.empty()) {
                gchar *contents = NULL;
                gsize length = 0;
                if (g_file_get_contents(jpegfile.c_str(), &contents, &length, NULL)) {
                    GstSample *sample = decoder.convert((const unsigned char *) contents, length, stop_);
                    if (sample) {
                        sampleToImage(sample, result.image);
                        gst_sample_unref(sample);
                    }
                    g_free(contents);
#ifdef MEDIAPREVIEW_DEBUG
                    action = "Loaded";
#endif
                }
            }

            // otherwise create the preview (unless known to fail)
            if (result.image.rgb.empty() && !(uptodate && entry.failed) && !stop_) {
                if (entry.id.empty())
                    entry.id = newId(path);
                entry.mtime = mtime;
                entry.failed = !generatePreview(path, decoder, result.image, stop_);
#ifdef MEDIAPREVIEW_DEBUG
                action = entry.failed ? "Failed" : "Generated";
#endif
                // store the new preview as jpeg file
                if (!entry.failed && !folder_.empty()) {
                    const std::string caps = "video/x-raw,format=RGB,framerate=0/1,width="
                                             + std::to_string(result.image.width)
                                             + ",height=" + std::to_string(result.image.height);
                    GstSample *sample = encoder.convert(result.image.rgb.data(), result.image.rgb.size(),
                                                        stop_, caps);
                    if (sample) {
                        GstMapInfo map;
                        GstBuffer *buffer = gst_sample_get_buffer(sample);
                        if (buffer && gst_buffer_map(buffer, &map, GST_MAP_READ)) {
                            const std::string file = SystemToolkit::full_filename(folder_, entry.id + ".jpg");
                            g_file_set_contents(file.c_str(), (const gchar *) map.data, map.size, NULL);
                            gst_buffer_unmap(buffer, &map);
                        }
                        gst_sample_unref(sample);
                    }
                }
            }

            entry.used = (unsigned long) std::time(nullptr);
        }

#ifdef MEDIAPREVIEW_DEBUG
        Log::Info("MediaPreviews: %s %s in %.1f ms", action, path.c_str(),
                  (double) (g_get_monotonic_time() - start) / 1000.0);
#endif

        // give the result to the rendering thread (even if failed)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            results_.push_back(std::move(result));
        }
    }
}

std::string MediaPreviews::newId(const std::string &path) const
{
    // hexadecimal hash of the path
    std::ostringstream oss;
    oss << std::hex << std::setw(16) << std::setfill('0') << std::hash<std::string>{}(path);
    std::string id = oss.str();

    // ensure the id is unique (very unlikely collision of hash)
    std::set<std::string> ids;
    for (const auto &e : index_)
        ids.insert(e.second.id);
    int suffix = 0;
    while (ids.count(id) > 0)
        id = oss.str() + "_" + std::to_string(++suffix);

    return id;
}

void MediaPreviews::loadIndex()
{
    if (folder_.empty())
        return;

    tinyxml2::XMLDocument doc;
    const std::string filename = SystemToolkit::full_filename(folder_, MEDIA_PREVIEW_INDEX);
    if (doc.LoadFile(filename.c_str()) != tinyxml2::XML_SUCCESS)
        return;

    // ignore previews of previous versions (removed in cleanup)
    const tinyxml2::XMLElement *root = doc.FirstChildElement("vimixpreviews");
    if (root == nullptr || root->IntAttribute("version") < MEDIA_PREVIEW_VERSION)
        return;

    for (const tinyxml2::XMLElement *e = root->FirstChildElement("entry"); e != nullptr;
         e = e->NextSiblingElement("entry")) {
        const char *path = e->Attribute("path");
        const char *id = e->Attribute("id");
        if (path == nullptr || id == nullptr)
            continue;
        IndexEntry entry;
        entry.id = id;
        entry.mtime = (unsigned long) e->Unsigned64Attribute("mtime");
        entry.used = (unsigned long) e->Unsigned64Attribute("used");
        entry.failed = e->BoolAttribute("failed");
        index_[path] = entry;
    }
}

void MediaPreviews::saveIndex()
{
    if (folder_.empty())
        return;

    tinyxml2::XMLDocument doc;
    doc.InsertEndChild( doc.NewDeclaration() );
    tinyxml2::XMLElement *root = doc.NewElement("vimixpreviews");
    root->SetAttribute("version", MEDIA_PREVIEW_VERSION);
    doc.InsertEndChild(root);

    for (const auto &e : index_) {
        tinyxml2::XMLElement *entry = doc.NewElement("entry");
        entry->SetAttribute("id", e.second.id.c_str());
        entry->SetAttribute("path", e.first.c_str());
        entry->SetAttribute("mtime", (uint64_t) e.second.mtime);
        entry->SetAttribute("used", (uint64_t) e.second.used);
        if (e.second.failed)
            entry->SetAttribute("failed", true);
        root->InsertEndChild(entry);
    }

    const std::string filename = SystemToolkit::full_filename(folder_, MEDIA_PREVIEW_INDEX);
    if (doc.SaveFile(filename.c_str()) != tinyxml2::XML_SUCCESS)
        Log::Warning("MediaPreviews: Cannot save %s", filename.c_str());
}

void MediaPreviews::cleanup()
{
    if (folder_.empty())
        return;

    // remove previews of deleted media files, or not used for long
    const unsigned long now = (unsigned long) std::time(nullptr);
    for (auto it = index_.begin(); it != index_.end(); ) {
        if ( it->second.used + MEDIA_PREVIEW_UNUSED_DELAY < now || !SystemToolkit::file_exists(it->first) )
            it = index_.erase(it);
        else
            ++it;
    }

    // limit the number of previews: remove the least recently used
    if (index_.size() > MEDIA_PREVIEW_MAX_STORED) {
        std::vector< std::pair<unsigned long, std::string> > used;
        for (const auto &e : index_)
            used.emplace_back(e.second.used, e.first);
        std::sort(used.begin(), used.end());
        for (size_t i = 0; i < used.size() - MEDIA_PREVIEW_MAX_STORED; ++i)
            index_.erase(used[i].second);
    }

    // remove image files not in index
    std::set<std::string> ids;
    for (const auto &e : index_)
        ids.insert(e.second.id);
    for (const std::string &file : SystemToolkit::list_directory(folder_, { "*.jpg" })) {
        if (ids.count(SystemToolkit::base_filename(file)) == 0)
            SystemToolkit::remove_file(file);
    }
}
