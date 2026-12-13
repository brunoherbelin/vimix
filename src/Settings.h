#ifndef __SETTINGS_H_
#define __SETTINGS_H_

#include <sys/types.h>
#include <string>
#include <map>
#include <vector>
#include <list>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "defines.h"

namespace Settings {

struct WidgetsConfig
{
    bool stats;
    int  stats_corner;
    int  stats_mode;
    bool logs;
    bool preview;
    int  preview_view;
    int  preview_output;
    bool media_player;
    int  media_player_view;
    int  media_player_timeline_editmode;
    int  media_player_timeline_flag;
    float media_player_slider;
    float draft_slider;
    bool draft;
    int  draft_corner;
    bool timer;
    int  timer_view;
    bool inputs;
    int  inputs_view;
    bool shader_editor;
    int  shader_editor_view;
    bool automatons;
    int  automatons_view;
    bool toolbox;
    bool help;
    bool source_toolbar;
    int  source_toolbar_border;
    int  source_toolbar_mode;
    bool pannel_always_visible;

    WidgetsConfig() {
        stats = false;
        stats_mode = 17;
        stats_corner = 1;
        logs = false;
        preview = false;
        preview_view = -1;
        preview_output = -1;
        media_player = false;
        media_player_view = -1;
        media_player_timeline_editmode = 0;
        media_player_timeline_flag = 1;
        media_player_slider = 0.f;
        draft_slider = 0.5f;
        draft = false;
        draft_corner = 1;
        toolbox = false;
        help = false;
        timer = false;
        timer_view = -1;
        shader_editor = false;
        shader_editor_view = -1;
        automatons = false;
        automatons_view = -1;
        inputs = false;
        inputs_view = -1;
        source_toolbar = false;
        source_toolbar_mode = 0;
        source_toolbar_border = 3;
        pannel_always_visible = false;
    }
};

struct WindowConfig
{
    std::string name;
    int  x,y;
    int  w,h;
    bool fullscreen;
    std::string monitor;

    WindowConfig() : name(APP_TITLE), x(0), y(0), w(1920), h(1080),
        fullscreen(false), monitor("")
    { }

    // copy position, size and fullscreen mode (not the name)
    void setGeometry(const WindowConfig &c) {
        x = c.x; y = c.y; w = c.w; h = c.h;
        fullscreen = c.fullscreen;
        monitor = c.monitor;
    }

};

#define MAX_WINDOWS_LAYOUT 4

// A windows layout is a snapshot of the configuration of the user interface:
// the configuration of widgets (which windows and toolbars are open, and their options),
// the geometry of the main window and the geometry of the ImGui windows.
// It is saved from, and restored to, the current configuration (application.widget,
// application.mainwindow and ImGui windows)
struct WindowsLayout
{
    // false if the layout was never saved by the user (empty slot)
    bool saved;
    // configuration of widgets
    WidgetsConfig widget;
    // position, size and fullscreen mode of the main window
    WindowConfig mainwindow;
    // geometry (x, y, width, height) of ImGui windows, indexed by window identifier
    std::map<std::string, glm::vec4> windows;

    WindowsLayout() : saved(false) { }
};

struct MonitorConfig
{
    bool active_output;
    glm::vec4 whitebalance;
    glm::mat4 nodes;
    float brightness, contrast;
    bool custom_geometry;

    MonitorConfig() : active_output(false), whitebalance(glm::vec4(1.f, 1.f, 1.f, 0.5f)),
        nodes(glm::zero<glm::mat4>()), brightness(0.f), contrast(0.f), custom_geometry(false)
    { }

};


struct ViewConfig
{
    std::string name;
    glm::vec3 default_scale;
    glm::vec3 default_translation;
    bool ignore_mix;

    ViewConfig() : name("") {
        default_scale = glm::vec3(1.f);
        default_translation = glm::vec3(0.f);
        ignore_mix = false;
    }
};

struct RecordConfig
{
    std::string path;
    int profile;
    uint timeout;
    int delay;
    int framerate_mode;
    int buffering_mode;
    int priority_mode;
    int naming_mode;
    std::string audio_device;

    RecordConfig() : path("") {
        profile = 0;
        timeout = RECORD_MAX_TIMEOUT;
        delay = 0;
        framerate_mode = 1;
        buffering_mode = 2;
        priority_mode = 1;
        naming_mode = 1;
        audio_device = "";
    }

};

struct History
{
    std::string path;
    std::list<std::string> filenames;
    bool front_is_valid;
    bool load_at_start;
    bool save_on_exit;
    bool changed;
    int  ordering;

    History() {
        path = "";
        front_is_valid = false;
        load_at_start = true;
        save_on_exit = true;
        changed = false;
        ordering = 3;
    }
    void push   (const std::string &filename);
    void remove (const std::string &filename);
    void assign (const std::string &filename);
    void validate();
};

struct KnownHosts
{
    std::string protocol;
    std::pair<std::string, std::string> default_host;
    std::list< std::pair<std::string, std::string> > hosts;

    KnownHosts() {}

    void push(const std::string &ip, const std::string &port = "");
    void remove(const std::string &ip);
};

struct TransitionConfig
{
    bool cross_fade;
    float duration;
    bool profile;

    TransitionConfig() {
        cross_fade = true;
        duration = 1.f;
        profile = false;
    }
};

struct RenderConfig
{
    bool disabled;
    int ratio;
    int res;
    int custom_width, custom_height;
    float fading;
    bool gpu_decoding;
    bool gpu_decoding_available;
    bool x11;   // Linux: force X11 (XWayland) instead of native Wayland

    RenderConfig() {
        disabled = false;
        ratio = 3;
        res = 1;
        custom_width = 1200;
        custom_height = 600;
        fading = 0.0;
        gpu_decoding = true;
        gpu_decoding_available = false;
        x11 = false;
    }
};

struct SourceConfig
{
    int new_type;
    int ratio;
    int res;
    std::string capture_path;
    int capture_naming;
    int capture_format;
    float inspector_zoom;
    int media_view;

    SourceConfig() {
        new_type = 0;
        ratio = 3;
        res = 6;
        capture_naming = 0;
        capture_format = 0; // GstToolkit::IMAGE_PNG
        inspector_zoom = 8.f;
        media_view = 0; // ImGuiToolkit::FILESELECTOR_GRID
    }
};

struct TimerConfig
{
    uint64_t mode;
    bool link_enabled;
    double link_tempo;
    double link_quantum;
    bool link_start_stop_sync;
    bool beat_detection;
    std::string beat_device;
    uint64_t stopwatch_duration;

    TimerConfig() {
        mode = 0;
        link_enabled = true;
        link_tempo = 120.;
        link_quantum = 4.;
        link_start_stop_sync = true;
        beat_detection = false;
        beat_device = "";
        stopwatch_duration = 60;
    }
};

struct InputMappingConfig
{
    uint64_t mode;
    uint current;
    bool disabled;

    InputMappingConfig() {
        mode = 0;
        current = 0;
        disabled = false;
    }
};

struct ControllerConfig
{
    int osc_port_receive;
    int osc_port_send;
    std::string osc_filename;

    ControllerConfig() {
        osc_port_receive = OSC_PORT_RECV_DEFAULT;
        osc_port_send = OSC_PORT_SEND_DEFAULT;
    }
};

struct Application
{
    // instance check
    bool fresh_start;
    int instance_id;

    // Verification
    std::string name;
    std::string executable;
    uint64_t total_runtime;
    bool request_factory_reset;

    // Global settings Application interface
    float scale;
    int  accent_color;
    bool save_version_snapshot;
    bool smooth_transition;
    float draft_duration;
    bool proportional_grid;
    int  mouse_pointer;
    bool mouse_pointer_lock;
    std::vector<float> mouse_pointer_strength;
    bool action_history_follow_view;
    bool show_tooptips;

    int  pannel_main_mode;
    int  pannel_playlist_mode;
    bool pannel_session[4];
    bool pannel_list_all_viewspaces;
    bool exclusive_header;
    bool pannel_settings[6];
    bool pannel_source[4];

    // connection settings
    bool accept_connections;
    int stream_protocol;
    int broadcast_port;
    KnownHosts recentSRT;
    int loopback_camera;
    int shm_method;
    std::string shm_socket_path;

    // audio
    bool accept_audio;
    bool media_keys;    // Linux: remote control by the desktop (MPRIS)

    // Kinetics (automatons) temporarily disabled (do not act on sources)
    bool automatons_disabled;

    // Settings of widgets
    WidgetsConfig widget;

    // Windows layouts, and index of layout to load at start (-1 for previous state)
    WindowsLayout layouts[MAX_WINDOWS_LAYOUT];
    int layout_at_start;

    // Settings of Views
    int current_view;
    std::map<int, ViewConfig> views;

    // settings brush texture paint
    glm::vec3 brush;
    int brush_pressure_mode;

    // settings render
    RenderConfig render;

    // settings exporters
    RecordConfig record;
    RecordConfig image_sequence;

    // settings new source
    SourceConfig source;

    // settings transition
    TransitionConfig transition;

    // settings controller
    ControllerConfig control;

    // main window config
    WindowConfig mainwindow;

    // Monitors config
    std::map<std::string, MonitorConfig> monitors;

    // recent files histories
    History recentSessions;
    History recentPlaylists;
    History recentExportFolder;
    History recentFolders;
    History recentImport;
    History recentImportFolders;
    History recentRecordings;
    History recentShaderCode;
    std::map< std::string, std::string > dialogRecentFolder;
    glm::ivec2 dialogPosition;

    // Metronome & stopwatch
    TimerConfig timer;

    // Inputs mapping (callbacks)
    InputMappingConfig mapping;
    int gamepad_1_id;
    int gamepad_2_id;
    // gamepad support
    std::string gamepad_mapping_filename;

    // transcoding options: [0] force_keyframes, [1] GstToolkit::Profile, [2] force_no_audio
    int transcode_options[3];
    // GstToolkit::Image format for transcoding a still image; kept apart from
    // transcode_options[1] so that switching between an image source and a
    // video source does not make one selection overwrite the other
    int transcode_image_format;
    // name of the selected UpscalerModel (Upscaler::NONE for no upscaling)
    std::string transcode_upscaler;
    // speed-up factor of transcoded videos (1 for none)
    int transcode_upspeed;
    bool export_options[3];

    Application() : fresh_start(false), instance_id(0), name(APP_NAME), executable(APP_NAME) {
        total_runtime = 0;
        request_factory_reset = false;
        scale = 1.f;
        accent_color = 0;
        smooth_transition = true;
        draft_duration = 1000.f;
        save_version_snapshot = false;
        proportional_grid = true;
        mouse_pointer = 1;
        mouse_pointer_lock = false;
        mouse_pointer_strength = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
        action_history_follow_view = false;
        show_tooptips = true;
        accept_connections = false;
        stream_protocol = 0;
        broadcast_port = 7070;
        recentSRT.protocol = "srt://";
        recentSRT.default_host = { "127.0.0.1", "7070"};
        loopback_camera = 0;
        shm_method = 0;
        shm_socket_path = "";
        pannel_main_mode = 0;
        pannel_list_all_viewspaces = true;
        pannel_playlist_mode = 0;
        pannel_session[0] = true;
        pannel_session[1] = false;
        pannel_session[2] = false;
        pannel_session[3] = false;
        exclusive_header = true;
        pannel_settings[0] = true;
        pannel_settings[1] = false;
        pannel_settings[2] = false;
        pannel_settings[3] = false;
        pannel_settings[4] = false;
        pannel_settings[5] = false;
        pannel_source[0] = true;
        pannel_source[1] = false;
        pannel_source[2] = false;
        pannel_source[3] = false;
        transcode_options[0] = 1;  // force_keyframes
        transcode_options[1] = 0;  // GstToolkit::H264_RT
        transcode_options[2] = 0;  // force_no_audio
        transcode_image_format = 0; // GstToolkit::IMAGE_PNG
        transcode_upscaler = "";   // no upscaling (Upscaler::NONE)
        transcode_upspeed = 1;     // no speed-up
        export_options[0] = true;
        export_options[1] = false;
        export_options[2] = false;
        current_view = 1;
        layout_at_start = -1;
        brush = glm::vec3(0.5f, 0.1f, 0.f);
        brush_pressure_mode = 0;
        accept_audio = true;
        media_keys = true;
        automatons_disabled = false;
        dialogPosition = glm::ivec2(-1, -1);
        image_sequence.framerate_mode = 15;
        gamepad_1_id = 0;
        gamepad_2_id = 1;
    }

};


// minimal implementation of settings
// Can be accessed r&w anywhere
extern Application application;

// Save and Load store settings in XML file
void terminate(uint64_t runtime = 0, const std::string &filename = "");
void init(const std::string &filename = "");
void Lock();
void Unlock();

}

#endif /* __SETTINGS_H_ */
