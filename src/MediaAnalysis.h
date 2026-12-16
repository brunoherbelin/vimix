#ifndef MEDIAANALYSIS_H
#define MEDIAANALYSIS_H

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Timeline.h"

/**
 * @brief Analysis of a video file to find cuts (shot changes) and loops
 *
 * Small helper for the user of the Player: the sections of the video are
 * decoded in a background thread into small gray images (classic signal
 * processing, no model), to find
 *   - cuts: abrupt changes of image, after compensating movements;
 *   - loops: segments whose movement can be repeated seamlessly.
 *
 * Driven like a SequenceTranscoder: start(), then poll finished() / progress().
 */
class MediaAnalysis
{
public:
    struct Loop {
        TimeInterval span;  // play [begin, end[ and jump back to begin
        float score;        // jump, compared to the usual step between two frames
    };

    /**
     * @brief Construct a new MediaAnalysis
     * @param uri URI of the video
     * @param sections Time intervals of the video to analyse (sections of a timeline)
     */
    MediaAnalysis(const std::string &uri, const TimeIntervalSet &sections);
    ~MediaAnalysis();

    void start();
    void stop();

    bool finished() const { return finished_; }
    bool success() const { return finished_ && success_; }
    double progress() const;
    /**
     * @brief Estimated duration of the whole analysis, in seconds (0 until known)
     */
    double duration() const { return duration_; }
    std::string error() const;

    /**
     * @brief Times of the first frame of every new shot; complete once success()
     */
    std::vector<GstClockTime> cuts() const;

    /**
     * @brief Best loops first; complete once success()
     */
    std::vector<Loop> loops() const;

private:
    void run();

    std::string uri_;
    TimeIntervalSet sections_;

    // written by the worker thread, read by the UI thread
    mutable std::mutex mutex_;
    std::vector<GstClockTime> cuts_;
    std::vector<Loop> loops_;
    std::string error_message_;
    std::atomic<double> progress_;
    std::atomic<double> duration_;

    std::thread worker_;
    std::atomic<bool> started_;
    std::atomic<bool> abort_;
    std::atomic<bool> finished_;
    std::atomic<bool> success_;
};

#endif // MEDIAANALYSIS_H
