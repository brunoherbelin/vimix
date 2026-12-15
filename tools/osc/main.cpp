/*
 * vimix-osc : tester of the OSC Triggers of the Input Mapping of vimix
 *
 * Minimal graphical interface (Dear ImGui) with a 4 x 4 grid of buttons. Each
 * button sends an OSC message '/vimix/!{i}/value' to vimix, with {i} the index
 * of the button (0 to 15) and a float argument: the value of the vertical slider
 * at the right of the button (0.0 to 1.0, default 1.0) when the button is pressed
 * and 0.0 when it is released (a trigger is active as long as its value is not 0).
 *
 * In vimix, open the Input Mapping window, select 'OSC Triggers' and assign
 * an action to a trigger: pressing the matching button here activates it.
 * vimix must listen to OSC (Settings > OSC, port 7000 by default).
 *
 * The messages are sent to 1 to 5 destinations (IP, Port) at the same time,
 * e.g. to test several instances of vimix. Use [+] and [-] in the top panel
 * to add or remove a destination.
 *
 * Usage:
 *    vimix-osc [IP [PORT]]
 *
 * The OSC destination can also be changed in the top panel of the window
 * (apply with Enter or by leaving the field).
 *
 * GPL-3.0-or-later, same license as vimix.
 */

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include "osc/OscOutboundPacketStream.h"
#include "ip/UdpSocket.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>

#define OSC_PREFIX            "/vimix"      // same as vimix (NetworkToolkit.h)
#define OSC_TRIGGER           "/!"          // same as vimix (ControlManager.h)
#define OSC_TRIGGER_VALUE     "/value"

#define DEFAULT_IP            "127.0.0.1"
#define DEFAULT_PORT          7000          // default OSC receive port of vimix

#define MAX_TARGETS           5
#define GRID_SIZE             4
#define WINDOW_MIN            300
#define WINDOW_MAX            500
#define WINDOW_START          400

// ---------------------------------------------------------------------------
// OSC sender
// ---------------------------------------------------------------------------

class TriggerSender
{
public:
    // (Re)create the socket of the target of given index; returns false on error
    bool connect(int index, const std::string &ip, int port)
    {
        if (index < 0 || index >= MAX_TARGETS)
            return false;
        sockets_[index].reset();
        if (port < 1 || port > 65535) {
            status_ = "Invalid port " + std::to_string(port);
            return false;
        }
        try {
            sockets_[index] = std::make_unique<UdpTransmitSocket>(IpEndpointName(ip.c_str(), port));
            status_ = "Target " + std::to_string(index + 1) + ": " + ip + ":" + std::to_string(port);
        }
        catch (const std::exception &e) {
            sockets_[index].reset();
            status_ = std::string("Cannot connect to ") + ip + ":" + std::to_string(port);
        }
        return sockets_[index] != nullptr;
    }

    // Close the socket of the target of given index (removed target)
    void disconnect(int index)
    {
        if (index >= 0 && index < MAX_TARGETS)
            sockets_[index].reset();
    }

    // true if the target of given index has a valid socket
    bool connected(int index) const
    {
        return index >= 0 && index < MAX_TARGETS && sockets_[index] != nullptr;
    }

    // Send /vimix/!{index}/value {value} to the first 'count' targets
    void send(int index, float value, int count)
    {
        char target[64];
        snprintf(target, sizeof(target), OSC_PREFIX OSC_TRIGGER "%d" OSC_TRIGGER_VALUE, index);

        char buffer[256];
        osc::OutboundPacketStream p(buffer, sizeof(buffer));
        p << osc::BeginMessage(target) << value << osc::EndMessage;

        int sent = 0;
        for (int t = 0; t < count && t < MAX_TARGETS; ++t) {
            if (!sockets_[t])
                continue;
            try {
                sockets_[t]->Send(p.Data(), p.Size());
                ++sent;
            }
            catch (const std::exception &e) {
                // counted as not sent
            }
        }

        char msg[128];
        if (sent == count)
            snprintf(msg, sizeof(msg), "Sent %s %.2f to %d target%s", target, value, sent, sent > 1 ? "s" : "");
        else
            snprintf(msg, sizeof(msg), "Sent %s %.2f to %d of %d targets", target, value, sent, count);
        status_ = msg;
    }

    const std::string &status() const { return status_; }

private:
    std::unique_ptr<UdpTransmitSocket> sockets_[MAX_TARGETS];
    std::string status_ = "Not connected";
};

// ---------------------------------------------------------------------------
// GUI
// ---------------------------------------------------------------------------

struct Target {
    char ip[64]  = DEFAULT_IP;
    char port[8] = "7000";
    int  portNum() const { return atoi(port); }
};

struct Settings {
    Target targets[MAX_TARGETS];
    int    count = 1;               // number of targets in use, from 1 to MAX_TARGETS
    float  values[GRID_SIZE * GRID_SIZE];   // value sent when pressing each button, from 0.0 to 1.0

    Settings() { std::fill(std::begin(values), std::end(values), 1.f); }
};

static void glfw_error_callback(int error, const char *description)
{
    fprintf(stderr, "Glfw Error %d: %s\n", error, description);
}

static void draw(GLFWwindow *window, Settings &settings, TriggerSender &sender)
{
    // the interface scales with the window (reference: 400 px)
    int w = 0, h = 0;
    glfwGetWindowSize(window, &w, &h);
    ImGuiIO &io = ImGui::GetIO();
    io.FontGlobalScale = std::max(1.f, (float)std::min(w, h) / (float)WINDOW_START);

    ImGui::SetNextWindowPos(ImVec2(0.f, 0.f));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##vimix-osc", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                 ImGuiWindowFlags_NoScrollWithMouse);

    const ImGuiStyle &style = ImGui::GetStyle();
    const float spacing = style.ItemSpacing.x;
    const float width   = ImGui::GetContentRegionAvail().x;

    // --- Top panel : OSC settings (IP, Port) of 1 to MAX_TARGETS targets, one line each
    const float port_width  = ImGui::CalcTextSize("00000").x + 2.f * style.FramePadding.x;
    const float button_size = ImGui::GetFrameHeight();
    const float label_ip    = ImGui::CalcTextSize("IP").x + spacing;
    const float label_port  = ImGui::CalcTextSize("Port").x + spacing;
    // same widths on every line, with room for the [-] [+] buttons at the end
    const float ip_width    = std::max(40.f, width - label_ip - label_port - port_width - 2.5f * button_size - 4.f * spacing);

    int  to_apply = -1;
    for (int t = 0; t < settings.count; ++t) {
        Target &target = settings.targets[t];
        ImGui::PushID(t);

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("IP");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ip_width);
        if (ImGui::InputText("##ip", target.ip, sizeof(target.ip),
                             ImGuiInputTextFlags_CharsNoBlank | ImGuiInputTextFlags_EnterReturnsTrue))
            to_apply = t;
        if (ImGui::IsItemDeactivatedAfterEdit())
            to_apply = t;

        ImGui::SameLine();
        ImGui::TextUnformatted("Port");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(port_width);
        if (ImGui::InputText("##port", target.port, sizeof(target.port),
                             ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue))
            to_apply = t;
        if (ImGui::IsItemDeactivatedAfterEdit())
            to_apply = t;

        // [-] [+] on the first line
        if (t == 0) {
            ImGui::SameLine();
            ImGui::Text("|");
            ImGui::SameLine();
            const bool can_remove = settings.count > 1;
            if (!can_remove) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.4f);
            if (ImGui::Button("-", ImVec2(button_size, button_size)) && can_remove) {
                --settings.count;
                sender.disconnect(settings.count);
            }
            if (!can_remove) ImGui::PopStyleVar();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Remove the last target");

            ImGui::SameLine();
            const bool can_add = settings.count < MAX_TARGETS;
            if (!can_add) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.4f);
            if (ImGui::Button("+", ImVec2(button_size, button_size)) && can_add) {
                // the new target starts as a copy of the previous one, on the next port
                // (to not send twice the same message to the same address)
                settings.targets[settings.count] = settings.targets[settings.count - 1];
                const int next_port = settings.targets[settings.count].portNum() + 2;
                if (next_port <= 65535)
                    snprintf(settings.targets[settings.count].port, sizeof(settings.targets[settings.count].port), "%d", next_port);
                to_apply = settings.count;
                ++settings.count;
            }
            if (!can_add) ImGui::PopStyleVar();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Add a target (max %d)", MAX_TARGETS);
        }

        ImGui::PopID();
    }

    if (to_apply >= 0)
        sender.connect(to_apply, settings.targets[to_apply].ip, settings.targets[to_apply].portNum());

    ImGui::Separator();

    // --- 4 x 4 grid of buttons filling the remaining space (minus a status line)
    const float status_height = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    // each cell is a button with a vertical slider on its right
    const float slider_width = std::max(10.f, ImGui::GetFrameHeight() * 0.6f);
    const float cell_width   = (avail.x - (GRID_SIZE - 1) * spacing) / GRID_SIZE;
    const float bw = cell_width - slider_width - style.ItemInnerSpacing.x;
    const float bh = (avail.y - status_height - (GRID_SIZE - 1) * style.ItemSpacing.y) / GRID_SIZE;

    // large buttons: rounded corners with a border, and a text size proportional to the button
    const float base_font_size = ImGui::GetFontSize();
    const float label_scale = std::max(1.5f, std::min(bw, bh) * 0.2f / base_font_size);
    const float rounding = std::max(4.f, std::min(bw, bh) * 0.1f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.5f);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.7f, 0.7f, 0.7f, 0.6f));

    for (int i = 0; i < GRID_SIZE * GRID_SIZE; ++i) {
        ImGui::PushID(i);

        char label[16];
        snprintf(label, sizeof(label), "%d", i);
        ImGui::SetWindowFontScale(label_scale);
        ImGui::Button(label, ImVec2(bw, bh));
        ImGui::SetWindowFontScale(1.f);

        // pressed : value of the slider ; released : value 0
        if (ImGui::IsItemActivated())
            sender.send(i, settings.values[i], settings.count);
        if (ImGui::IsItemDeactivated())
            sender.send(i, 0.f, settings.count);

        // value sent by the button
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
        ImGui::SameLine(0.f, style.ItemInnerSpacing.x);
        ImGui::VSliderFloat("##value", ImVec2(slider_width, bh), &settings.values[i], 0.f, 1.f, "");
        if (ImGui::IsItemActive() || ImGui::IsItemHovered())
            ImGui::SetTooltip("%.2f", settings.values[i]);
        ImGui::PopStyleVar(1);

        ImGui::PopID();
        if ((i + 1) % GRID_SIZE != 0)
            ImGui::SameLine();
    }

    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);

    // --- Status line (red if a target is not connected)
    bool all_connected = true;
    for (int t = 0; t < settings.count; ++t)
        all_connected = all_connected && sender.connected(t);
    ImGui::PushStyleColor(ImGuiCol_Text, all_connected ? ImVec4(0.7f, 0.7f, 0.7f, 1.f)
                                                      : ImVec4(1.f, 0.4f, 0.3f, 1.f));
    ImGui::TextUnformatted(sender.status().c_str());
    ImGui::PopStyleColor();

    ImGui::End();
}

int main(int argc, char **argv)
{
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        printf("Usage: %s [IP [PORT]]\n"
               "Sends OSC /vimix/!{i}/value (i = 0..15) to vimix (default %s:%d)\n",
               argv[0], DEFAULT_IP, DEFAULT_PORT);
        return 0;
    }

    Settings settings;
    if (argc > 1)
        snprintf(settings.targets[0].ip, sizeof(settings.targets[0].ip), "%s", argv[1]);
    if (argc > 2)
        snprintf(settings.targets[0].port, sizeof(settings.targets[0].port), "%d", atoi(argv[2]));

    // --- Window
    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit())
        return 1;

#if defined(__APPLE__)
    const char *glsl_version = "#version 150";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#else
    const char *glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#endif

    GLFWwindow *window = glfwCreateWindow(WINDOW_START, WINDOW_START, "Vimix OSC triggers test", nullptr, nullptr);
    if (window == nullptr) {
        glfwTerminate();
        return 1;
    }
    // square window only, from WINDOW_MIN to WINDOW_MAX pixels
    glfwSetWindowSizeLimits(window, WINDOW_MIN, WINDOW_MIN, WINDOW_MAX, WINDOW_MAX);
    glfwSetWindowAspectRatio(window, 1, 1);

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    if (!gladLoadGL((GLADloadfunc) glfwGetProcAddress)) {
        fprintf(stderr, "Failed to initialize OpenGL loader (glad)\n");
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    // --- Dear ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;       // no imgui.ini
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    // --- OSC
    TriggerSender sender;
    sender.connect(0, settings.targets[0].ip, settings.targets[0].portNum());

    // --- Main loop
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        draw(window, settings, sender);

        ImGui::Render();
        int fbw, fbh;
        glfwGetFramebufferSize(window, &fbw, &fbh);
        glViewport(0, 0, fbw, fbh);
        glClearColor(0.1f, 0.1f, 0.1f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
