#ifndef __UI_MANAGER_H_
#define __UI_MANAGER_H_

#define NAV_COUNT 69
#define NAV_MAX   64
#define NAV_NEW   65
#define NAV_MENU  66
#define NAV_TRANS 67
#define NAV_BUNDLE 68

#define CHECKER_RESOLUTION 5000

#include <string>

#include "View/View.h"
#include "Toolkit/DialogToolkit.h"
#include "Window/SourceControlWindow.h"
#include "Window/OutputPreviewWindow.h"
#include "Window/TimerMetronomeWindow.h"
#include "Window/AutomatonControlWindow.h"
#include "Window/InputMappingWindow.h"
#include "Window/ShaderEditWindow.h"
#include "Playlist.h"
#include "Navigator/Navigator.h"


struct ImVec2;
class Stream;
void DrawInspector(uint texture, ImVec2 texturesize, ImVec2 cropsize, ImVec2 origin);

class ToolBox
{
    bool show_demo_window;
    bool show_icons_window;
    bool show_sandbox;

public:
    ToolBox();

    void Render();
};

class UserInterface
{
    friend class ImGuiVisitor;
    friend class Navigator;
    friend class SessionPanel;
    friend class PlaylistPanel;
    friend class StripView;
    friend class SettingsPanel;
    friend class OutputPreviewWindow;
    friend class SourceControlWindow;
    friend class AutomatonControlWindow;

    // Private Constructor
    UserInterface();
    UserInterface(UserInterface const& copy) = delete;
    UserInterface& operator=(UserInterface const& copy) = delete;

public:

    static UserInterface& manager()
    {
        // The only instance
        static UserInterface _instance;
        return _instance;
    }

    // pre-loop initialization
    bool Init(int font_size = 0);
    // loop update start new frame
    void NewFrame();
    // loop update rendering
    void Render();
    // try to close, return false if cannot
    bool TryClose();
    // Post-loop termination
    void Terminate();
    // Runtime
    uint64_t Runtime() const;

    // status querries
    inline bool keyboardAvailable() const { return keyboard_available; }
    inline bool ctrlModifier() const { return ctrl_modifier_active; }
    inline bool altModifier() const  { return alt_modifier_active; }
    inline bool shiftModifier() const  { return shift_modifier_active; }

    // keyboard actions callable from any window
    void togglePlay();
    typedef enum { NAV_PREVIOUS = 0, NAV_NEXT, NAV_UP, NAV_DOWN } NavigationTarget;
    void sessionNavigate(NavigationTarget target);

    void showPannel(int id = -1);
    void setSourceInPanel(int index);
    void setSourceInPanel(Source *s);
    Source *sourceInPanel();
    void showSourceEditor(Source *s);

    void StartScreenshot();

    // open a session (.mix) or a playlist (.lix) file
    void openFile(const std::string &path);

    // windows layouts: save current layout to slot, or load layout from slot
    void saveLayout(int slot);
    void loadLayout(int slot);

    // Favorites and playlists (used by the Navigator panels)
    Playlist favorites;
    std::string playlists_path;

protected:

    // internal
    char inifilepath[2048];
    uint64_t start_time;
    bool mousedown;
    bool ctrl_modifier_active;
    bool alt_modifier_active;
    bool shift_modifier_active;
    bool keyboard_available;
    bool show_vimix_about;
    bool show_imgui_about;
    bool show_gst_about;
    bool show_opengl_about;
    int  show_view_navigator;
    int  target_view_navigator;
    unsigned int screenshot_step;
    bool pending_save_on_exit;
    std::string pending_delete_file;
    typedef enum { PREVIEW_NONE = 0, PREVIEW_OUTPUT, PREVIEW_SOURCE } PreviewMode;
    PreviewMode show_preview;

    // windows layout to apply once main window geometry is stable
    int layout_pending_;
    int layout_pending_frames_;
    glm::vec2 layout_display_size_;
    void applyPendingLayout();

    // checkerboard background texture
    Stream *checker_background_;
    uint checkerboard() const;

    // Dialogs
    DialogToolkit::OpenFileDialog *sessionopendialog;
    DialogToolkit::OpenFileDialog *sessionimportdialog;
    DialogToolkit::SaveFileDialog *sessionsavedialog;
    DialogToolkit::SaveFileDialog *settingsexportdialog;
    DialogToolkit::OpenFileDialog *configimportdialog;
    DialogToolkit::SaveFileDialog *configexportdialog;
    DialogToolkit::yesCancelDialog *resetconfirmdialog;

    // objects and windows
    Navigator navigator;
    ToolBox toolbox;
    SourceControlWindow sourcecontrol;
    OutputPreviewWindow outputcontrol;
    TimerMetronomeWindow timercontrol;
    AutomatonControlWindow automatoncontrol;
    InputMappingWindow inputscontrol;
    ShaderEditWindow shadercontrol;

    void showMenuFile();
    void showMenuEdit();
    void showMenuWindows();
    void showMenuBundle();
    void RenderDraftIndicator();
    void showMenuConfig();
    bool saveOrSaveAs(bool force_versioning = false);
    void selectSaveFilename();
    void selectOpenFilename();

    void RenderMetrics (bool* p_open, int *p_mode);
    void RenderDraft (bool* p_open, int* p_corner);
    void RenderSourceToolbar(bool *p_open, int* p_border, int *p_mode);
    int  RenderViewNavigator(int* shift);
    void RenderPreview();
    void RenderLayoutManager();
    void RenderAbout(bool* p_open);
    void RenderNotes();
    void RenderHelp();

    void setView(View::Mode mode);
    void handleKeyboard();
    void handleMediaKeys();
    void handleMouse();
    void handleScreenshot();
};

#endif /* #define __UI_MANAGER_H_ */
