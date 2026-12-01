#ifndef SYSTEMTOOLKIT_H
#define SYSTEMTOOLKIT_H

#ifdef WIN32
#define PATH_SEP '\\'
#elif defined(LINUX) or defined(APPLE)
#define PATH_SEP '/'
#endif

#include <string>
#include <list>
#include <vector>
#include <chrono>
#include <cstdint>

namespace SystemToolkit
{
    // get fixed length string (17 chars) YYYYMMDDHHmmssiii of the current time
    std::string date_time_string();

    // same for a given time (local time)
    std::string date_time_string(std::chrono::system_clock::time_point time);

    // get the time from a string YYYYMMDDHHmm[ss[iii]] (local time)
    // returns false if the string is not a valid date
    bool date_time_parse(const std::string &date, std::chrono::system_clock::time_point &time);

    // get a string to display, 'DD/MM/YYYY @ HH:mm', from a time (local time)
    // returns an empty string for the default time_point (epoch), i.e. an unknown date
    std::string readable_date_time_string(std::chrono::system_clock::time_point time);

    // get the OS dependent username
    std::string username();

    // get the OS dependent home path
    std::string home_path();

    // get the OS dependent location
    std::string cwd_path();

    // get the OS dependent path where to store settings
    std::string settings_path();

    // get the OS dependent path where to store temporary files
    std::string temp_path();

    // builds the OS dependent complete file name
    std::string full_filename(const std::string& path, const std::string& filename);

    // extract the filename from a full path / URI (e.g. file:://home/me/toto.mpg -> toto.mpg)
    std::string filename(const std::string& path);

    // extract the base filename from a full path / URI (e.g. file:://home/me/toto.mpg -> toto)
    std::string base_filename(const std::string& path);

    // extract the path of a filename from a full URI (e.g. file:://home/me/toto.mpg -> file:://home/me/)
    std::string path_filename(const std::string& path);

    // extract the extension of a filename
    std::string extension_filename(const std::string& filename);
    bool has_extension(const std::string& filename, const std::string& extension);

    // true if the extension of the file is a known image format (jpg, png, etc.)
    bool is_image_file(const std::string& filename);

    // true if the extension of the file is a GLSL shader code (glsl)
    bool is_shader_file(const std::string& filename);

    // groups files into runs of consecutively numbered files (e.g. img_01.png, img_02.png, img_03.png).
    // Files are grouped when they share directory, name (but for the last number), number of digits
    // and extension. Each run is sorted in numeric order; unnumbered files or isolated numbers
    // are returned as one-element lists. This is only a candidate generator: callers still validate.
    std::vector< std::list<std::string> > group_numbered_files(const std::list<std::string>& files);

    // tests if dir is a directory and return its path, empty string otherwise
    std::string path_directory(const std::string& path);

    // builds a path relative to 'relativeTo' to reach file at 'absolutePath' (e.g. /a/b/c/d rel to /a/b/e -> ../c/d)
    std::string path_relative_to_path(const std::string& absolutePath, const std::string& relativeTo);

    // builds the absolute path (starting with '/') of relativePath starting from relativeTo (e.g. ../c/d rel to /a/b/e -> /a/b/c/d)
    std::string path_absolute_from_path(const std::string& relativePath, const std::string& relativeTo);

    // generates a filename at given path, with basename and inerative suffix
    std::string filename_sequential(const std::string& path, const std::string& base, const std::string& extension);

    // generates a filename at given path, with basename and date prefix
    std::string filename_dateprefix(const std::string& path, const std::string& base, const std::string& extension);

    // Get modification time of file, as string YYYYMMDDHHmmss
    unsigned long file_modification_time(const std::string& path);
    std::string file_modification_time_string(const std::string& path);

    // Get file size in bytes, returns 0 if file doesn't exist or on error
    unsigned long long file_size(const std::string& path);


    typedef enum {
        ALPHA = 0,
        ALPHA_INVERSE = 1,
        DATE = 2,
        DATE_INVERSE = 3
    } Ordering;
    //
    void reorder_file_list(std::list<std::string> &filelist, Ordering m);

    // list all files of a directory mathing the given filter extension (if any)
    std::list<std::string> list_directory(const std::string& path, const std::list<std::string> &patterns, Ordering m = ALPHA);

    // true of file exists
    bool file_exists(const std::string& path);

    // create directory and return true on success
    bool create_directory(const std::string& path);

    // remove file and return true if the file does not exist after this call
    bool remove_file(const std::string& path);

    std::string get_text_content(const std::string& path);

    // try to open the file with system
    void open(const std::string& path);

    // directory containing the running executable, with a trailing separator (empty if unknown)
    // Platform specific: see linux/, osx/ and windows/ SystemToolkit_*.cpp
    std::string executable_directory();

    // find a program by name: next to the vimix executable (installation, macOS bundle),
    // in the build tree (tools/<name>/), then in the PATH. Returns an empty string if not found.
    std::string find_executable(const std::string& name);

    // try to execute a command
    void execute(const std::string& command);

    // return memory used by the program (in Kbytes)
    uint64_t memory_usage();

    // RAII redirect of stderr (fd 2) to /dev/null for its lifetime,
    // to suppressany third-party output (e.g. fprintf(stderr)). 
    // Only use it when the calling thread is the sole writer to stderr.
    class StderrSilencer {
    public:
        StderrSilencer();
        ~StderrSilencer();
        StderrSilencer(const StderrSilencer &) = delete;
        StderrSilencer &operator=(const StderrSilencer &) = delete;

    private:
        int saved_;
    };
}

#endif // SYSTEMTOOLKIT_H
