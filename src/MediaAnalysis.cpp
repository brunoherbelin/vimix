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
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <stdexcept>

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
#include <immintrin.h>
#define VIMIX_X86 1
#endif

#if defined(__aarch64__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define VIMIX_NEON 1
#endif

#include <gst/gst.h>
#include <gst/app/gstappsink.h>

#include "Log.h"
#include "Toolkit/SystemToolkit.h"

#include "MediaAnalysis.h"

namespace
{

// size of the gray images used for the analysis
constexpr int W = 64;
constexpr int H = 36;
// decode S times larger, then average
constexpr int S = 5;

// cuts: change above threshold, shots of at least this duration (s)
constexpr float CUT_THRESHOLD = 0.07f;
constexpr double SHOT_MIN_DURATION = 0.2;

// loops: duration (s), accepted jump in usual frame steps, number of results
constexpr double LOOP_MIN_DURATION = 0.5;
constexpr double LOOP_MAX_DURATION = 30.0;
constexpr float LOOP_TOLERANCE = 2.5f;
constexpr size_t LOOP_COUNT = 5;
// image comparisons for a pair of frames in the loop search (estimate)
constexpr double COMPARISONS_PER_PAIR = 1.33;


struct Frame
{
    GstClockTime time = 0;
    size_t section = 0;         // index of the section of the timeline
    std::vector<uint8_t> gray;  // W x H pixels
    float diff = 0.f;           // mean difference with previous frame, 0 to 1
    float change = 0.f;         // same, after compensating movements (for cuts)
};

inline double seconds(GstClockTime t)
{
    return double(t) / GST_SECOND;
}

// keep the decoding light, so that it does not disturb the live rendering
void limit_threads(GstBin *, GstBin *, GstElement *element, gpointer)
{
    GParamSpec *p = g_object_class_find_property(G_OBJECT_GET_CLASS(element), "max-threads");
    if (p != nullptr && p->value_type == G_TYPE_INT)
        g_object_set(element, "max-threads", 2, nullptr);
}

//
// A pipeline uridecodebin -> small gray images -> appsink
//
struct Reader
{
    GstElement *pipeline = nullptr;
    GstElement *sink = nullptr;

    explicit Reader(const std::string &uri)
    {
        // scale before converting colors (faster); only video is accepted, so the
        // audio stream stays unconnected.
        // NB: do not set caps="video/x-raw" on uridecodebin to skip the audio,
        // it also excludes the hardware decoders which output GPU memory.
        const std::string description =
            "uridecodebin name=dec ! "
            "videoscale method=bilinear2 add-borders=false ! videoconvert ! "
            "videoscale method=bilinear2 add-borders=false ! "
            "video/x-raw,format=GRAY8,width=" + std::to_string(S * W) +
            ",height=" + std::to_string(S * H) +
            " ! appsink name=sink sync=false max-buffers=4";

        GError *error = nullptr;
        pipeline = gst_parse_launch(description.c_str(), &error);
        if (error != nullptr) {
            const std::string message = error->message;
            g_clear_error(&error);
            if (pipeline)
                gst_object_unref(pipeline);
            throw std::runtime_error(message);
        }

        // set as property to avoid escaping the URI in the description
        GstElement *decoder = gst_bin_get_by_name(GST_BIN(pipeline), "dec");
        g_object_set(decoder, "uri", uri.c_str(), nullptr);
        gst_object_unref(decoder);
        sink = gst_bin_get_by_name(GST_BIN(pipeline), "sink");

        g_signal_connect(pipeline, "deep-element-added", G_CALLBACK(limit_threads), nullptr);
    }

    ~Reader()
    {
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(sink);
        gst_object_unref(pipeline);
    }

    // throw the error posted on the bus, if any
    void check()
    {
        GstBus *bus = gst_element_get_bus(pipeline);
        GstMessage *msg = gst_bus_pop_filtered(bus, GST_MESSAGE_ERROR);
        gst_object_unref(bus);
        if (msg) {
            GError *error = nullptr;
            gst_message_parse_error(msg, &error, nullptr);
            const std::string message = error ? error->message : "unknown error";
            g_clear_error(&error);
            gst_message_unref(msg);
            throw std::runtime_error(message);
        }
    }

    // wait for the end of a change of state (preroll), and throw if it failed
    void wait()
    {
        const GstStateChangeReturn ret = gst_element_get_state(pipeline, nullptr, nullptr,
                                                               10 * GST_SECOND);
        check();
        if (ret == GST_STATE_CHANGE_FAILURE)
            throw std::runtime_error("cannot read the video");
    }
};

// sum of absolute differences of two uint8 buffers; returns true and stops as
// soon as the sum exceeds abort (early exit), otherwise accumulates the full sum
[[maybe_unused]] inline bool sad_scalar(const uint8_t *a, const uint8_t *b, size_t n, uint32_t &sum, uint64_t abort)
{
    for (size_t i = 0; i < n; ++i) {
        sum += a[i] > b[i] ? uint32_t(a[i] - b[i]) : uint32_t(b[i] - a[i]);
        if (sum > abort)
            return true;
    }
    return false;
}

#if defined(VIMIX_X86) && (defined(__SSE2__) || defined(_M_X64))
// SSE2 is part of the x86-64 baseline
inline bool sad_sse2(const uint8_t *a, const uint8_t *b, size_t n, uint32_t &sum, uint64_t abort)
{
    __m128i acc = _mm_setzero_si128();
    size_t i = 0;
    int k = 0;
    for (; i + 16 <= n; i += 16, ++k) {
        acc = _mm_add_epi64(acc, _mm_sad_epu8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(a + i)),
                                              _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + i))));
        if (k % 8 == 7) {  // check every 128 bytes
            uint64_t lanes[2];
            _mm_storeu_si128(reinterpret_cast<__m128i *>(lanes), acc);
            if (lanes[0] + lanes[1] > abort) {
                sum = uint32_t(lanes[0] + lanes[1]);
                return true;
            }
        }
    }
    uint64_t lanes[2];
    _mm_storeu_si128(reinterpret_cast<__m128i *>(lanes), acc);
    sum = uint32_t(lanes[0] + lanes[1]);
    for (; i < n; ++i) {
        sum += a[i] > b[i] ? uint32_t(a[i] - b[i]) : uint32_t(b[i] - a[i]);
        if (sum > abort)
            return true;
    }
    return false;
}
#endif

#if defined(VIMIX_X86) && (defined(__AVX2__) || (defined(__GNUC__) && defined(__SSE2__)))
#if defined(__AVX2__)
#define VIMIX_TARGET_AVX2
#else
#define VIMIX_TARGET_AVX2 __attribute__((target("avx2")))
#endif
VIMIX_TARGET_AVX2
inline bool sad_avx2(const uint8_t *a, const uint8_t *b, size_t n, uint32_t &sum, uint64_t abort)
{
    __m256i acc = _mm256_setzero_si256();
    size_t i = 0;
    int k = 0;
    for (; i + 32 <= n; i += 32, ++k) {
        acc = _mm256_add_epi64(acc, _mm256_sad_epu8(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(a + i)),
                                                    _mm256_loadu_si256(reinterpret_cast<const __m256i *>(b + i))));
        if (k % 4 == 3) {  // check every 128 bytes
            uint64_t lanes[4];
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(lanes), acc);
            if (lanes[0] + lanes[1] + lanes[2] + lanes[3] > abort) {
                sum = uint32_t(lanes[0] + lanes[1] + lanes[2] + lanes[3]);
                return true;
            }
        }
    }
    uint64_t lanes[4];
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(lanes), acc);
    sum = uint32_t(lanes[0] + lanes[1] + lanes[2] + lanes[3]);
    for (; i < n; ++i) {
        sum += a[i] > b[i] ? uint32_t(a[i] - b[i]) : uint32_t(b[i] - a[i]);
        if (sum > abort)
            return true;
    }
    return false;
}
#endif

#if defined(VIMIX_NEON)
// NEON is part of the ARM64 (Apple Silicon) baseline
inline bool sad_neon(const uint8_t *a, const uint8_t *b, size_t n, uint32_t &sum, uint64_t abort)
{
    uint32x4_t acc = vdupq_n_u32(0);
    size_t i = 0;
    int k = 0;
    for (; i + 16 <= n; i += 16, ++k) {
        const uint8x16_t d = vabdq_u8(vld1q_u8(a + i), vld1q_u8(b + i));
        acc = vpadalq_u16(acc, vmovl_u8(vget_low_u8(d)));
        acc = vpadalq_u16(acc, vmovl_u8(vget_high_u8(d)));
        if (k % 8 == 7) {  // check every 128 bytes
            uint32_t lanes[4];
            vst1q_u32(lanes, acc);
            if (uint64_t(lanes[0]) + lanes[1] + lanes[2] + lanes[3] > abort) {
                sum = lanes[0] + lanes[1] + lanes[2] + lanes[3];
                return true;
            }
        }
    }
    uint32_t lanes[4];
    vst1q_u32(lanes, acc);
    sum = lanes[0] + lanes[1] + lanes[2] + lanes[3];
    for (; i < n; ++i) {
        sum += a[i] > b[i] ? uint32_t(a[i] - b[i]) : uint32_t(b[i] - a[i]);
        if (sum > abort)
            return true;
    }
    return false;
}
#endif

using SadFn = bool (*)(const uint8_t *, const uint8_t *, size_t, uint32_t &, uint64_t);

// fastest available implementation on this CPU
inline bool sad(const uint8_t *a, const uint8_t *b, size_t n, uint32_t &sum, uint64_t abort)
{
#if defined(VIMIX_X86) && defined(__SSE2__) && defined(__GNUC__) \
    && (!defined(__has_builtin) || __has_builtin(__builtin_cpu_supports))
    static const SadFn fn = [] {
        if (__builtin_cpu_supports("avx2"))
            return sad_avx2;
        return sad_sse2;
    }();
    return fn(a, b, n, sum, abort);
#elif defined(VIMIX_X86) && defined(__AVX2__)
    return sad_avx2(a, b, n, sum, abort);
#elif defined(VIMIX_X86) && (defined(__SSE2__) || defined(_M_X64))
    return sad_sse2(a, b, n, sum, abort);
#elif defined(VIMIX_NEON)
    return sad_neon(a, b, n, sum, abort);
#else
    return sad_scalar(a, b, n, sum, abort);
#endif
}

// mean absolute difference of two images, 0 to 1
float difference(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b)
{
    uint32_t sum = 0;
    sad(a.data(), b.data(), a.size(), sum, UINT64_MAX);
    return float(sum) / (255.f * a.size());
}

// true if the mean absolute difference of two images is strictly greater than
// limit, 0 to 1 (early exit: most pairs rejected in the loop search stop early)
bool difference_above(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, float limit)
{
    const size_t n = a.size();
    // margin so that an early exit can never change the decision of the full comparison
    const uint64_t abort = uint64_t(double(limit) * 255.0 * double(n) * (1.0 + 1e-6) + 1.0);
    uint32_t sum = 0;
    if (sad(a.data(), b.data(), n, sum, abort))
        return true;
    return float(sum) / (255.f * n) > limit;
}

// difference remaining when every block of image b is searched around the same
// place in image a: movements of camera or subjects are explained, cuts are not
float residual(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b)
{
    constexpr int BLOCK = 8, RANGE = 4;
    uint32_t total = 0;

    for (int y = 0; y < H; y += BLOCK)
        for (int x = 0; x < W; x += BLOCK) {
            const int w = std::min(BLOCK, W - x), h = std::min(BLOCK, H - y);
            uint32_t best = UINT32_MAX;
            for (int dy = std::max(-RANGE, -y); dy <= std::min(RANGE, H - h - y); ++dy)
                for (int dx = std::max(-RANGE, -x); dx <= std::min(RANGE, W - w - x); ++dx) {
                    uint32_t sum = 0;
                    for (int v = y; v < y + h; ++v)
                        for (int u = x; u < x + w; ++u)
                            sum += std::abs(int(a[(v + dy) * W + u + dx]) - int(b[v * W + u]));
                    best = std::min(best, sum);
                }
            total += best;
        }
    return float(total) / (255.f * W * H);
}

// decode the sections of the video into small gray frames, as fast as allowed
// (throws std::runtime_error, empty if aborted)
std::vector<Frame> read(const std::string &uri, const TimeIntervalSet &sections,
                        const std::atomic<bool> &abort,
                        const std::function<void(double, size_t)> &progress)
{
    Reader reader(uri);

    // paused, to seek to each section
    gst_element_set_state(reader.pipeline, GST_STATE_PAUSED);
    reader.wait();

    GstClockTime total = 0, done = 0;
    for (const TimeInterval &s : sections)
        total += s.duration();

    std::vector<Frame> frames;
    size_t index = 0;
    for (const TimeInterval &s : sections) {

        // play the section only
        if (!gst_element_seek(reader.pipeline, 1.0, GST_FORMAT_TIME,
                              GstSeekFlags(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE),
                              GST_SEEK_TYPE_SET, s.begin, GST_SEEK_TYPE_SET, s.end))
            throw std::runtime_error("cannot seek in the video");
        reader.wait();
        gst_element_set_state(reader.pipeline, GST_STATE_PLAYING);

        while (!gst_app_sink_is_eos(GST_APP_SINK(reader.sink))) {
            if (abort)
                return {};
            GstSample *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(reader.sink), 100 * GST_MSECOND);
            reader.check();
            if (sample == nullptr)
                continue;

            GstBuffer *buffer = gst_sample_get_buffer(sample);
            const GstClockTime t = gst_segment_to_stream_time(gst_sample_get_segment(sample),
                                                              GST_FORMAT_TIME, GST_BUFFER_PTS(buffer));
            GstMapInfo map;
            if (GST_CLOCK_TIME_IS_VALID(t) && t < s.end &&
                gst_buffer_map(buffer, &map, GST_MAP_READ)) {
                if (map.size >= size_t(S * W * S * H)) {
                    Frame frame;
                    frame.time = t;
                    frame.section = index;
                    frame.gray.resize(W * H);
                    for (int y = 0; y < H; ++y)
                        for (int x = 0; x < W; ++x) {
                            uint32_t block = 0;
                            for (int v = 0; v < S; ++v)
                                for (int u = 0; u < S; ++u)
                                    block += map.data[(y * S + v) * S * W + x * S + u];
                            frame.gray[y * W + x] = uint8_t(block / (S * S));
                        }
                    // compare with the previous frame of the same section
                    if (!frames.empty() && frames.back().section == index) {
                        frame.diff = difference(frame.gray, frames.back().gray);
                        // both ways: something disappearing counts as much as appearing
                        frame.change = std::max(residual(frames.back().gray, frame.gray),
                                                residual(frame.gray, frames.back().gray));
                    }
                    frames.push_back(std::move(frame));
                }
                gst_buffer_unmap(buffer, &map);
                if (total > 0 && t > s.begin)
                    progress(double(done + t - s.begin) / double(total), frames.size());
            }
            gst_sample_unref(sample);
        }

        done += s.duration();
        ++index;
    }

    if (frames.empty())
        throw std::runtime_error("no video frame could be read");
    return frames;
}

// first frames of shots, after abrupt changes above threshold (also jump cuts)
std::vector<GstClockTime> find_cuts(const std::vector<Frame> &frames, float threshold, double min_duration)
{
    std::vector<GstClockTime> result;
    const size_t n = frames.size();
    GstClockTime begin = frames.front().time;

    for (size_t i = 1; i < n; ++i) {
        // a new section begins a new shot, but it is not a cut
        const size_t section = frames[i].section;
        if (section != frames[i - 1].section) {
            begin = frames[i].time;
            continue;
        }
        if (frames[i].change < threshold || seconds(frames[i].time - begin) < min_duration)
            continue;

        // a cut stands out from its neighbours; a fast movement does not
        // (median, so that other cuts close by do not count)
        std::vector<float> around;
        for (size_t k = (i > 8 ? i - 8 : 1); k < std::min(n, i + 9); ++k)
            if (k != i && frames[k].section == section)
                around.push_back(frames[k].change);
        if (!around.empty()) {
            std::nth_element(around.begin(), around.begin() + around.size() / 2, around.end());
            if (frames[i].change < 2.5f * around[around.size() / 2])
                continue;
        }

        result.push_back(frames[i].time);
        begin = frames[i].time;
    }
    return result;
}

// time of a comparison of two gray images (s), measured on this computer
double comparison_time()
{
    std::vector<uint8_t> a(W * H), b(W * H);
    for (size_t i = 0; i < a.size(); ++i) {
        a[i] = uint8_t(i * 7);
        b[i] = uint8_t(i * 13);
    }
    constexpr int N = 2000;
    volatile float sum = 0.f;
    const GstClockTime start = gst_util_get_timestamp();
    for (int k = 0; k < N; ++k) {
        b[k % b.size()] = uint8_t(k);
        sum = sum + difference(a, b);
    }
    return seconds(gst_util_get_timestamp() - start) / N;
}

// number of comparisons of the loop search: every frame with the frames
// following it in its section, up to the maximum duration of a loop
double comparisons(const TimeIntervalSet &sections, double fps, double max_duration)
{
    const double w = fps * max_duration;
    double count = 0.0;
    for (const TimeInterval &s : sections) {
        const double n = fps * seconds(s.duration());
        count += n <= w ? n * n / 2.0 : w * (n - w) + w * w / 2.0;
    }
    return count;
}

// segments whose movement can be repeated: the jump from end to begin must not
// exceed tolerance times the usual change between two frames
// (empty if aborted)
std::vector<MediaAnalysis::Loop> find_loops(const std::vector<Frame> &frames, double min_duration,
                                            double max_duration, float tolerance, size_t count,
                                            const std::atomic<bool> &abort,
                                            const std::function<void(double)> &progress)
{
    const int n = int(frames.size());

    // sum of the changes from one frame to the next, to get the usual step of a segment
    std::vector<double> steps(n, 0.0);
    for (int i = 1; i < n; ++i)
        steps[i] = steps[i - 1] + frames[i].diff;

    // number of frames compared to each frame i, for the progress
    std::vector<double> compared(n + 1, 0.0);
    for (int i = 0, e = 0; i < n; ++i) {
        e = std::max(e, i + 1);
        while (e < n && frames[e].section == frames[i].section
               && seconds(frames[e].time - frames[i].time) <= max_duration)
            ++e;
        compared[i + 1] = compared[i] + double(e - i - 1);
    }

    std::vector<MediaAnalysis::Loop> candidates;
    for (int i = 0; i < n; ++i) {
        if (abort)
            return {};
        if (compared[n] > 0.0)
            progress(compared[i] / compared[n]);

        const size_t section = frames[i].section;
        std::vector<MediaAnalysis::Loop> ends;  // possible ends of a loop starting at i
        float movement = 0.f;                   // how far the images go away from the first one
        float lowest = tolerance;
        int next = i + 1;
        for (int j = i + 1; j < n; ++j) {
            // a loop never spans two sections
            if (frames[j].section != section)
                break;
            const double duration = seconds(frames[j].time - frames[i].time);
            if (duration > max_duration)
                break;
            if (j >= next) {
                movement = std::max(movement, difference(frames[i].gray, frames[j].gray));
                next = j + 3;
            }
            if (duration < min_duration)
                continue;
            // usual change between two frames of the segment
            const float step = std::max(0.001f, float((steps[j] - steps[i]) / (j - i)));
            if (difference_above(frames[i].gray, frames[j].gray, tolerance * step))
                continue;
            // frame j should look like frame i, so should their neighbours
            // (same image AND same movement)
            float sum = 0.f;
            int c = 0;
            for (int k = -2; k <= 2; ++k)
                if (i + k >= 0 && j + k < n && frames[i + k].section == section
                    && frames[j + k].section == section) {
                    sum += difference(frames[i + k].gray, frames[j + k].gray);
                    ++c;
                }
            const float score = sum / c;
            // something must happen in between (rejects still images)
            if (score <= tolerance * step && movement > 0.004f && movement > 2.f * score) {
                ends.push_back({TimeInterval(frames[i].time, frames[j].time), score / step});
                lowest = std::min(lowest, score / step);
            }
        }
        // the shortest of the almost best ones: one cycle rather than several
        for (const MediaAnalysis::Loop &l : ends)
            if (l.score <= 1.15f * lowest) {
                candidates.push_back(l);
                break;
            }
    }

    // best first, without near duplicates
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const MediaAnalysis::Loop &a, const MediaAnalysis::Loop &b) { return a.score < b.score; });
    std::vector<MediaAnalysis::Loop> result;
    for (const MediaAnalysis::Loop &l : candidates) {
        const bool similar = std::any_of(result.begin(), result.end(), [&](const MediaAnalysis::Loop &r) {
            const GstClockTime b = std::max(l.span.begin, r.span.begin);
            const GstClockTime e = std::min(l.span.end, r.span.end);
            return e > b && e - b > std::min(l.span.duration(), r.span.duration()) / 2;
        });
        if (!similar)
            result.push_back(l);
        if (result.size() >= count)
            break;
    }
    return result;
}

}

MediaAnalysis::MediaAnalysis(const std::string &uri, const TimeIntervalSet &sections)
    : uri_(uri)
    , sections_(sections)
    , progress_(0.0)
    , duration_(0.0)
    , started_(false)
    , abort_(false)
    , finished_(false)
    , success_(false)
{
}

MediaAnalysis::~MediaAnalysis()
{
    stop();
    if (worker_.joinable())
        worker_.join();
}

void MediaAnalysis::start()
{
    if (started_)
        return;
    started_ = true;
    worker_ = std::thread(&MediaAnalysis::run, this);
}

void MediaAnalysis::run()
{
    const GstClockTime start = gst_util_get_timestamp();
    std::vector<GstClockTime> cuts;
    std::vector<Loop> loops;
    std::string error;

    try {
        if (sections_.empty())
            throw std::runtime_error("nothing to analyse");

        // progress weighted by the estimated time of reading and of searching loops:
        // the time left to read is extrapolated from the time spent, the time of
        // the search from the number of frames (per second) and a comparison time
        const double comparison = COMPARISONS_PER_PAIR * comparison_time();
        GstClockTime total = 0;
        for (const TimeInterval &s : sections_)
            total += s.duration();
        const GstClockTime read_start = gst_util_get_timestamp();
        const std::vector<Frame> frames = read(uri_, sections_, abort_, [&](double p, size_t count) {
            if (p <= 0.0 || count < 2)
                return;
            const double elapsed = seconds(gst_util_get_timestamp() - read_start);
            const double fps = double(count) / (p * seconds(total));
            const double search = comparison * comparisons(sections_, fps, LOOP_MAX_DURATION);
            const double estimate = elapsed / (elapsed / p + search);
            if (estimate > progress_)
                progress_ = estimate;
            // the first second is too short to extrapolate the reading time
            if (elapsed > 1.0)
                duration_ = elapsed / p + search;
        });
        if (!abort_) {
            cuts = find_cuts(frames, CUT_THRESHOLD, SHOT_MIN_DURATION);
            // the search takes the rest of the progress
            const double read_progress = progress_;
            loops = find_loops(frames, LOOP_MIN_DURATION, LOOP_MAX_DURATION, LOOP_TOLERANCE,
                               LOOP_COUNT, abort_, [this, read_progress](double p) {
                progress_ = read_progress + (1.0 - read_progress) * p;
            });
        }
    }
    catch (const std::exception &e) {
        error = e.what();
    }

    gchar *unescaped = g_uri_unescape_string(SystemToolkit::filename(uri_).c_str(), nullptr);
    const std::string name = unescaped ? unescaped : SystemToolkit::filename(uri_);
    g_free(unescaped);
    if (abort_)
        error = "Cancelled";
    else if (!error.empty())
        Log::Warning("Cannot analyse %s (%s).", name.c_str(), error.c_str());
    else
        Log::Info("MediaAnalysis: %d cuts and %d loops found in %s (%.1f s)", (int) cuts.size(),
                  (int) loops.size(), name.c_str(), seconds(gst_util_get_timestamp() - start));

    {
        std::lock_guard<std::mutex> lock(mutex_);
        cuts_ = cuts;
        loops_ = loops;
        error_message_ = error;
    }
    success_ = error.empty();
    finished_ = true;
}

void MediaAnalysis::stop()
{
    if (started_ && !finished_)
        abort_ = true;
}

double MediaAnalysis::progress() const
{
    return finished_ ? 1.0 : progress_.load();
}

std::string MediaAnalysis::error() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return error_message_;
}

std::vector<GstClockTime> MediaAnalysis::cuts() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return cuts_;
}

std::vector<MediaAnalysis::Loop> MediaAnalysis::loops() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return loops_;
}
