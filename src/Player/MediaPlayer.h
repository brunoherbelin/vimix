#ifndef __GST_MEDIA_PLAYER_H_
#define __GST_MEDIA_PLAYER_H_

#include <string>
#include <vector>
#include <list>
#include <mutex>
#include <future>
#include <memory>
#include <atomic>

// GStreamer
#include <gst/pbutils/gstdiscoverer.h>
#include <gst/pbutils/pbutils.h>
#include <gst/app/gstappsink.h>

#include "Timeline.h"
#include "Metronome.h"

// Forward declare classes referenced
class Visitor;

#define MAX_PLAY_SPEED 20.0
#define MIN_PLAY_SPEED 0.1
#define N_VFRAME 10
#define DISCOVER_TIMOUT 15
#define EVALUATE_TIMEOUT 15
#define MAX_KEYFRAME_STORED 10000

struct MediaInfo {

    guint width;
    guint par_width;  // width to match pixel aspect ratio
    guint height;
    guint bitrate;
    guint framerate_n;
    guint framerate_d;
    std::string codec_name;
    bool isimage;
    bool interlaced;
    bool seekable;
    bool valid;
    GstClockTime dt;
    GstClockTime end;
    std::string log;
    bool hasaudio;
    std::vector<GstClockTime> segments; // start time of each file of a split media (empty otherwise)

    MediaInfo() {
        width = par_width = 1;
        height = 1;
        bitrate = 0;
        framerate_n = 0;
        framerate_d = 1;
        codec_name = "Undefined";
        isimage = false;
        interlaced = false;
        seekable = false;
        valid = false;
        hasaudio = false;
        dt  = GST_CLOCK_TIME_NONE;
        end = GST_CLOCK_TIME_NONE;
        log = "";
    }
};

struct MediaEvaluation {

    bool done;
    std::string log;

    // Frame-level timing & structure
    guint64 frame_count;
    guint64 keyframe_count;
    std::vector<GstClockTime> keyframe_pts;  // capped at MAX_KEYFRAME_STORED

    // GOP size distribution (in frames between consecutive keyframes)
    guint gop_size_min;
    guint gop_size_max;

    // PTS range
    GstClockTime pts_first;
    GstClockTime pts_last;

    // B-frame presence (DTS ≠ PTS implies reordering, i.e. B-frames)
    bool has_bframes;

    // Stream health indicators
    guint discontinuity_count;
    guint corrupted_count;

    MediaEvaluation() {
        done = false;
        frame_count = 0;
        keyframe_count = 0;
        gop_size_min = 0;
        gop_size_max = 0;
        pts_first = GST_CLOCK_TIME_NONE;
        pts_last = GST_CLOCK_TIME_NONE;
        has_bframes = false;
        discontinuity_count = 0;
        corrupted_count = 0;
    }
};

class MediaPlayer {

public:

    /**
     * Constructor of a GStreamer Media Player
     */
    MediaPlayer();
    /**
     * Destructor.
     */
    virtual ~MediaPlayer();
    /**
     * Get unique id
     */
    inline uint64_t id() const { return id_; }
    /**
     * Open a media using gstreamer URI
     * */
    void open ( const std::string &filename, const std::string &uri = "");
    void reopen ();
    /**
     * Get name of the media
     * */
    std::string uri() const;
    /**
     * Get name of the file
     * */
    virtual std::string filename() const;
    /**
     * Get all info on the media
     * */
    const MediaInfo &media() const;
    /**
     * True if a media was oppenned
     * */
    bool isOpen() const;
    /**
     * True if problem occurred
     * */
    bool failed() const;
    /**
     * Close the Media
     * */
    void close();
    /**
     * Update texture with latest frame
     * Must be called in rendering update loop
     * */
    void update();
    /**
     * Enable / Disable
     * Suspend playing activity
     * (restores playing state when re-enabled)
     * */
    void enable(bool on);
    /**
     * True if enabled
     * */
    bool isEnabled() const;
    /**
     * True if its an image
     * */
    bool isImage() const;
    /**
     * True if it has only one frame
     * */
    bool singleFrame() const;
    /**
     * Pause / Play
     * Can play backward if play speed is negative
     * */
    void play(bool on);
    /**
     * Get Pause / Play status
     * Performs a full check of the Gstreamer pipeline if testpipeline is true
     * */
    bool isPlaying(bool testpipeline = false) const;
    /**
     * Speed factor for playing
     * Can be negative.
     * */
    double playSpeed() const;
    /**
     * Set the speed factor for playing
     * Can be negative.
     * */
    void setRate(double s);
    void setPlaySpeed(double s);
    /**
     * Loop Mode: Behavior when reaching an extremity
     * */
    typedef enum {
        LOOP_NONE = 0,
        LOOP_REWIND = 1,
        LOOP_BIDIRECTIONAL = 2,
        LOOP_BLACKOUT = 3
    } LoopMode;
    /**
     * Get the current loop mode
     * */
    LoopMode loop() const;
    /**
     * Set the loop mode
     * */
    void setLoop(LoopMode mode);

    typedef enum { LOOP_STATUS_DEFAULT = 0,
                   LOOP_STATUS_STOPPED = 1,
                   LOOP_STATUS_BLACKOUT = 2
    } LoopStatus;
    LoopStatus loopStatus() const { return loop_status_; }
    /**
     * Step when paused
     * (aka next frame)
     * Can go backward if play speed is negative
     * */
    void step(uint milisecond = 0);
    /**
     * Step forward when playing
     * (aka fast-forward)
     * Can go backward if play speed is negative
     * */
    void jump(uint milisecond = 200);
    /**
     * Seek to zero
     * */
    void rewind(bool force = false);
    /**
     * pending
     * */
    bool pending() const { return pending_; }
    /**
     * Get position time
     * */
    GstClockTime position();
    /**
     * go to a valid position in media timeline
     * pos in nanoseconds.
     * return true if seek is performed
     * */
    bool go_to(GstClockTime pos);
    /**
     * Seek to any position in media
     * pos in nanoseconds.
     * */
    void seek(GstClockTime pos);
    /**
     * @brief timeline contains all info on timing:
     * - start position : timeline.start()
     * - end position   : timeline.end()
     * - duration       : timeline.duration()
     * - frame duration : timeline.step()
     */
    Timeline *timeline();
    void setTimeline(const Timeline &tl);
    /**
     * Get fading value at current time
     * */
    float currentTimelineFading();
    /**
     * Get fading mode
     * */
    typedef enum { FADING_COLOR = 0, FADING_ALPHA = 1 } FadingMode;
    FadingMode timelineFadingMode() { return fading_mode_; }
    /**
     * Set fading mode
     * */
    void setTimelineFadingMode(FadingMode m) { fading_mode_ = m; }
    /**
     * go to a flag position in media timeline.
     * return true if seek is performed
     * */
    bool go_to_flag(TimeInterval flag);
    /**
     * Set / Get the flag where media player currently is.
     * Flag is invalid if player is not currenlty on a flag.
     * */
    void setCurrentFlag(TimeInterval flag) { current_flag_ = flag; }
    TimeInterval currentFlag() const { return current_flag_; };
    /**
     * Get framerate of the media
     * */
    double frameRate() const;
    /**
     * Get rendering update framerate
     * measured during play
     * */
    double updateFrameRate() const;
    /**
     * Get frame width
     * */
    guint width() const;
    /**
     * Get frame height
     * */
    guint height() const;
    /**
     * Get frames display aspect ratio
     * NB: can be different than width() / height()
     * */
    float aspectRatio() const;
    /**
     * Get the OpenGL texture
     * Must be called in OpenGL context
     * */
    guint texture() const;
    /**
     * Get the name of the decoder used,
     * return 'software' if no hardware decoder is used
     * NB: perform request on pipeline on first call
     * */
    std::string decoderName();
    /**
     * Forces open using software decoding
     * (i.e. without hadrware decoding)
     * NB: this reopens the video and reset decoder name
     * */
    virtual void setSoftwareDecodingForced(bool on);
    virtual bool softwareDecodingForced();
    /**
     * Option to synchronize with metronome
     * */
    inline void setSyncToMetronome(Metronome::Synchronicity s) { metro_sync_ = s; }
    inline Metronome::Synchronicity syncToMetronome() const { return metro_sync_; }
    /**
     * Adds a video effect into the gstreamer pipeline
     * NB: setVideoEffect reopens the video
     * */
    void setVideoEffect(const std::string &pipeline_element);
    inline std::string videoEffect() { return video_filter_; }
    inline bool videoEffectAvailable() { return video_filter_available_; }
    /**
     * audio implementation
     * */
    inline bool audioAvailable() const { return media_.hasaudio; }
    virtual void setAudioEnabled(bool on);
    void setAudioVolume(gdouble v);
    gdouble audioVolume() const;

    /**
     * Accept visitors
     * */
    void accept(Visitor& v);

    /**
     * @brief registered
     * @return list of media players currently registered
     */
    static std::list<GstElement*> registered() { return registered_; }

    /**
     * Discoverer to check uri and get media info
     * */
    static MediaInfo UriDiscoverer(const std::string &uri);
    std::string log() const { return media_.log; }

    /**
     * Evaluator: headless pipeline scan filling MediaEvaluation
     * */
    static MediaEvaluation UriEvaluator(const std::string &uri, std::shared_ptr<std::atomic<bool>> cancelled);
    MediaEvaluation evaluation() const;


protected:

    // GstPlayFlags flags from playbin. It is the policy of GStreamer to
    // not publicly expose element-specific enums. That's why this
    // GstPlayFlags enum has been copied here.
    // https://gstreamer.freedesktop.org/documentation/playback/playsink.html?gi-language=c#GstPlayFlags
    typedef enum {
        GST_PLAY_FLAG_VIDEO         = 0x00000001,
        GST_PLAY_FLAG_AUDIO         = 0x00000002,
        GST_PLAY_FLAG_TEXT          = 0x00000004,
        GST_PLAY_FLAG_VIS           = 0x00000008,
        GST_PLAY_FLAG_SOFT_VOLUME   = 0x00000010,
        GST_PLAY_FLAG_NATIVE_AUDIO  = 0x00000020,
        GST_PLAY_FLAG_NATIVE_VIDEO  = 0x00000040,
        GST_PLAY_FLAG_DOWNLOAD      = 0x00000080,
        GST_PLAY_FLAG_BUFFERING     = 0x00000100,
        GST_PLAY_FLAG_DEINTERLACE   = 0x00000200,
        GST_PLAY_FLAG_SW_COLOR      = 0x00000400,
        GST_PLAY_FLAG_FORCE_FILTER  = 0x00000800,
        GST_PLAY_FLAG_SW_DECODER    = 0x00001000
    } GstPlayFlags;

    // hooks for sub-classes
    // start async discovery (and evaluation) of uri_, called by open()
    virtual void startDiscovery();
    // configure the gstreamer pipeline_ just created, called by execute_open()
    virtual void setupPipeline() {}

    // video player description
    uint64_t id_;
    std::string filename_;
    std::string uri_;
    guint textureindex_;

    // general properties of media
    MediaInfo media_;
    Timeline timeline_;
    FadingMode fading_mode_;
    std::future<MediaInfo> discoverer_;
    bool audio_enabled_;

    // async evaluation
    MediaEvaluation evaluation_;
    std::future<MediaEvaluation> evaluator_;
    std::shared_ptr<std::atomic<bool>> evaluator_cancel_;

    // GST & Play status
    GstClockTime position_;
    GstClockTime segment_limit_;  // end of the section played (in the direction of play)
    gint64 display_time_;  // monotonic time when the last frame was displayed
    gint64 hold_until_;    // monotonic time to display the first frame after a jump
    gint64 frame_duration_us() const; // display duration of a frame
    LoopMode loop_;
    LoopStatus loop_status_;
    TimeInterval current_flag_;
    GstState desired_state_;
    GstElement *pipeline_;
    GstBus *bus_;
    std::atomic<bool> opened_;
    std::atomic<bool> failed_;
    bool force_update_;
    bool pending_;
    bool seeking_;
    bool enabled_;
    bool force_software_decoding_;
    std::string decoder_name_;
    bool video_filter_available_;
    std::string video_filter_;

    // Play speed
    gdouble rate_;
    typedef enum  {
        RATE_CHANGE_NONE = 0,
        RATE_CHANGE_INSTANT = 1,
        RATE_CHANGE_FLUSH = 2
    } RateChangeMode;
    RateChangeMode rate_change_;

    Metronome::Synchronicity metro_sync_;

    // fps counter
    struct TimeCounter {
        GTimer *timer;
        gdouble fps;
    public:
        TimeCounter();
        ~TimeCounter();
        void tic();
        inline gdouble frameRate() const { return fps; }
    };
    TimeCounter timecount_;

    // frame stack
    typedef enum  {
        SAMPLE = 0,
        PREROLL = 1,
        EOS = 2,
        INVALID = 3
    } FrameStatus;

    struct Frame {
        GstBuffer *buffer;
        FrameStatus status;
        bool is_new;
        GstClockTime position;
        std::mutex access;

        Frame() {
            buffer = NULL;
            is_new = false;
            status = INVALID;
            position = GST_CLOCK_TIME_NONE;
        }
    };
    Frame frame_[N_VFRAME];
    guint write_index_;
    guint last_index_;
    std::mutex index_lock_;

    // for PBO
    guint pbo_[2];
    guint pbo_index_, pbo_next_index_;
    guint pbo_size_;

#ifdef USE_GST_OPENGL_SYNC_HANDLER
    // for GLMemory optimization
    bool use_gl_memory_;
#endif

    // gst pipeline control
    void execute_open();
    void execute_play_command(bool on);
    void execute_loop_command();
    void execute_seek_command(GstClockTime target = GST_CLOCK_TIME_NONE, bool force = false);

    // gst frame filling
    void init_texture(guint index);
    void fill_texture(guint index);
    bool fill_frame(GstBuffer *buf, FrameStatus status, const GstSegment *segment = nullptr);

    // gst callbacks
    static void callback_end_of_stream (GstAppSink *, gpointer);
    static GstFlowReturn callback_new_preroll (GstAppSink *, gpointer );
    static GstFlowReturn callback_new_sample  (GstAppSink *, gpointer);
    static GstBusSyncReply signal_handler(GstBus *, GstMessage *, gpointer);
    static void callback_element_setup (GstElement *pipeline, GstElement *element, MediaPlayer *mp);

    // global list of registered media player
    static void pipeline_terminate(GstElement *p, GstBus *b);
    static std::list<GstElement*> registered_;
};



#endif // __GST_MEDIA_PLAYER_H_
