#ifndef INPUTMAPPINGWINDOW_H
#define INPUTMAPPINGWINDOW_H

#include <string>
#include <array>

#include "Source/SourceList.h"
#include "WorkspaceWindow.h"

class SourceCallback;
class Session;

class InputMappingWindow : public WorkspaceWindow
{
    std::array< std::string, 6 > input_mode;
    std::array< uint, 6 > current_input_for_mode;
    uint current_input_;
    bool show_all_inputs_;

    Target ComboSelectTarget(const Target &current);
    uint ComboSelectCallback(uint current, bool imageprocessing, bool mediaplayer, bool kinetic = false);
    void SliderParametersCallback(SourceCallback *callback, const Target &target);
    void RenderAllInputs(Session *S);

public:
    InputMappingWindow();

    void Render();
    void setVisible(bool on);

    // from WorkspaceWindow
    bool Visible() const override;
};

#endif // INPUTMAPPINGWINDOW_H
