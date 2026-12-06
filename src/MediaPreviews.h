#ifndef MEDIAPREVIEWS_H
#define MEDIAPREVIEWS_H

#include <string>
#include <vector>
#include <deque>
#include <list>
#include <map>
#include <mutex>
#include <thread>
#include <atomic>
#include <condition_variable>

struct ImVec2;

// maximum size of preview images (images keep their aspect ratio)
#define MEDIA_PREVIEW_WIDTH 192
#define MEDIA_PREVIEW_HEIGHT 144

// RGB image of a preview (empty if none)
struct MediaPreviewImage {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgb;
};

///
/// Previews of media files (videos, images, sessions), e.g. to display in a file selector.
///
/// Previews are generated in a background thread (with GStreamer), stored on disk
/// in the settings folder (one jpeg per file, and an index), and kept in GPU memory
/// in an atlas texture (a grid of slots of fixed size).
///
class MediaPreviews
{
    // Private Constructor
    MediaPreviews();
    MediaPreviews(MediaPreviews const& copy) = delete;
    MediaPreviews& operator=(MediaPreviews const& copy) = delete;

public:

    static MediaPreviews& manager()
    {
        // The only instance
        static MediaPreviews _instance;
        return _instance;
    }

    // start the background thread (which first loads and cleans up the stored previews)
    void init();
    // stop the background thread, save the index and free the GPU memory
    void terminate();

    // get the texture, texture coordinates and aspect ratio of the preview of a media file
    // returns false if not (yet) available: the preview is then requested
    // (to call in the rendering thread, at every frame the preview is displayed)
    bool preview(const std::string &path, unsigned int *texture, ImVec2 *uv0, ImVec2 *uv1, float *aspect);

private:

    // Stored previews (shared with background thread)
    struct IndexEntry {
        std::string id;          // name of the jpeg file
        unsigned long mtime;     // modification time of the media file when preview was created
        unsigned long used;      // last time the preview was used
        bool failed;             // no preview can be created for this media file
        IndexEntry() : mtime(0), used(0), failed(false) {}
    };
    std::map<std::string, IndexEntry> index_;
    std::string folder_;

    // Requests and results (shared with background thread)
    struct Result {
        std::string path;
        MediaPreviewImage image; // empty if failed
    };
    std::deque<std::string> requests_;
    std::list<Result> results_;
    std::mutex mutex_;
    std::condition_variable condition_;
    std::atomic<bool> stop_;
    std::thread worker_;

    // Previews in the rendering thread
    typedef enum {
        PREVIEW_UNKNOWN = 0,
        PREVIEW_QUEUED,
        PREVIEW_RESIDENT,
        PREVIEW_FAILED
    } PreviewState;
    struct Item {
        PreviewState state;
        int slot;
        int width;
        int height;
        int last_drawn;
        Item() : state(PREVIEW_UNKNOWN), slot(-1), width(0), height(0), last_drawn(0) {}
    };
    std::map<std::string, Item> items_;
    // atlas texture, with path of media file in each slot
    unsigned int atlas_;
    int atlas_size_;
    int atlas_columns_;
    int atlas_rows_;
    std::vector<std::string> slots_;
    int last_frame_;

    void createAtlas();
    void uploadResults();
    int  freeSlot();

    // background thread
    void work();
    void loadIndex();
    void saveIndex();
    void cleanup();
    std::string newId(const std::string &path) const;
};

#endif // MEDIAPREVIEWS_H
