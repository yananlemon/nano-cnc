#include "Gui.h"
#include "imgui.h"
#include "CncController.h"
#include <string>
#include <math.h>
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>

std::string OpenFileDialog() {
    OPENFILENAMEA ofn;
    char szFile[260] = {0};
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = NULL;
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = sizeof(szFile);
    ofn.lpstrFilter = "G-Code Files\0*.nc;*.gcode;*.txt;*.cnc\0All Files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFileTitle = NULL;
    ofn.nMaxFileTitle = 0;
    ofn.lpstrInitialDir = NULL;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    
    if (GetOpenFileNameA(&ofn) == TRUE) {
        return std::string(ofn.lpstrFile);
    }
    return "";
}
#elif defined(__APPLE__)
#include <stdio.h>

std::string OpenFileDialog() {
    char buffer[1024];
    std::string result = "";
    FILE* pipe = popen("osascript -e 'POSIX path of (choose file with prompt \"Select G-Code File\")'", "r");
    if (!pipe) return "";
    while (fgets(buffer, sizeof(buffer), pipe) != NULL) {
        result += buffer;
    }
    pclose(pipe);
    if (!result.empty() && result[result.length()-1] == '\n') {
        result.erase(result.length()-1);
    }
    return result;
}
#else
std::string OpenFileDialog() {
    return "";
}
#endif

namespace Gui {

ImFont* g_font_normal = nullptr;
ImFont* g_font_large = nullptr;
ImFont* g_font_huge = nullptr;

static CncController g_controller;
static bool g_minimal_mode = false;

static void ToggleButton(const char* str_id, bool* v)
{
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* draw_list = ImGui::GetWindowDrawList();

    float height = ImGui::GetFrameHeight();
    float width = height * 1.55f;
    float radius = height * 0.50f;

    ImGui::InvisibleButton(str_id, ImVec2(width, height));
    if (ImGui::IsItemClicked())
        *v = !*v;

    float t = *v ? 1.0f : 0.0f;

    ImU32 col_bg;
    if (*v) {
        col_bg = ImGui::IsItemHovered() ? IM_COL32(50, 150, 255, 255) : IM_COL32(25, 125, 230, 255);
    } else {
        col_bg = ImGui::IsItemHovered() ? IM_COL32(100, 100, 100, 255) : IM_COL32(70, 70, 70, 255);
    }

    draw_list->AddRectFilled(p, ImVec2(p.x + width, p.y + height), col_bg, height * 0.5f);
    draw_list->AddCircleFilled(ImVec2(p.x + radius + t * (width - radius * 2.0f), p.y + radius), radius - 1.5f, IM_COL32(255, 255, 255, 255));
}

static std::vector<std::string> ports;
static int current_port = 0;
static const char* baud_rates[] = { "115200", "9600", "57600" };
static int current_baud = 0;

static std::string loaded_file_path = "未选择";
static std::string loaded_file_size = "0.00 MB";
static int loaded_file_lines = 0;
static bool ignore_empty = true;
static bool ignore_comment = true;
static bool diag_modal_open = false;

static void DrawDiagnosisModal();

static void BeginPanel(const char* id, const char* title, float height = 0) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.13f, 0.16f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 12.0f));
    ImGuiChildFlags child_flags = (height == 0) ? ImGuiChildFlags_AutoResizeY : 0;
    ImGui::BeginChild(id, ImVec2(0, height), child_flags, ImGuiWindowFlags_NoScrollbar);
    ImGui::TextColored(ImVec4(0.3f, 0.6f, 1.0f, 1.0f), "%s", title);
    ImGui::Separator();
    ImGui::Spacing();
}

static void EndPanel() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::Spacing();
}

static void DrawLeftPanel() {
    BeginPanel("ConnPanel", "连接", 0);
    
    if (ports.empty()) {
        ports = g_controller.GetAvailablePorts();
        if (ports.empty()) ports.push_back("COM5 - USB-Serial CH340");
    }
    
    ImGui::AlignTextToFramePadding();
    ImGui::Text("串口"); ImGui::SameLine(80);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 40);
    const char* preview = (current_port >= 0 && current_port < ports.size()) ? ports[current_port].c_str() : "";
    if (ImGui::BeginCombo("##串口", preview)) {
        for (int i = 0; i < ports.size(); i++) {
            if (ImGui::Selectable(ports[i].c_str(), current_port == i)) current_port = i;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("R", ImVec2(30, 0))) {
        ports = g_controller.GetAvailablePorts();
        current_port = 0;
        if (ports.empty()) ports.push_back("COM5 - USB-Serial CH340");
    }
    
    ImGui::AlignTextToFramePadding();
    ImGui::Text("波特率"); ImGui::SameLine(80);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::Combo("##波特率", &current_baud, baud_rates, IM_ARRAYSIZE(baud_rates));
    
    ImGui::Spacing();
    if (g_controller.IsConnected()) {
        if (ImGui::Button("断开连接", ImVec2(-FLT_MIN, 30))) g_controller.Disconnect();
        ImGui::TextColored(ImVec4(0.2f, 0.8f, 0.2f, 1.0f), "● 已连接");
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.48f, 1.00f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.10f, 0.55f, 1.00f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.00f, 0.40f, 0.90f, 1.0f));
        if (ImGui::Button("连接", ImVec2(-FLT_MIN, 30))) {
            if (current_port >= 0 && current_port < ports.size()) {
                g_controller.Connect(ports[current_port], std::stoi(baud_rates[current_baud]));
            }
        }
        ImGui::PopStyleColor(3);
        ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "● 未连接");
        ImGui::Spacing();
        if (ImGui::Button("🔍 一键诊断", ImVec2(-FLT_MIN, 28))) {
            g_controller.StartDiagnosis();
            diag_modal_open = true;
        }
    }
    EndPanel();

    BeginPanel("GCodePanel", "G-code 文件", 0);
    
    // Use fixed width for label to align values
    ImGui::Text("路径:"); ImGui::SameLine(65); 
    
    // Truncate long paths for display
    std::string display_path = loaded_file_path;
    if (display_path.length() > 25) {
        display_path = "..." + display_path.substr(display_path.length() - 22);
    }
    ImGui::Text("%s", display_path.c_str());
    if (ImGui::IsItemHovered() && loaded_file_path != "未选择") {
        ImGui::SetTooltip("%s", loaded_file_path.c_str()); // Show full path on hover
    }
    
    ImGui::Text("大 小:"); ImGui::SameLine(65); ImGui::Text("%s", loaded_file_size.c_str());
    ImGui::Text("行 数:"); ImGui::SameLine(65); ImGui::Text("%d", loaded_file_lines);
    
    float min_x, max_x, min_y, max_y;
    if (g_controller.GetBoundingBox(min_x, max_x, min_y, max_y)) {
        ImGui::Text("尺 寸:"); ImGui::SameLine(65);
        ImGui::Text("%.1f x %.1f mm", max_x - min_x, max_y - min_y);
    }
    
    ImGui::Spacing();
    if (ImGui::Button("打开文件", ImVec2(-FLT_MIN, 30))) {
        std::string path = OpenFileDialog();
        if (!path.empty()) {
            loaded_file_path = path;
            g_controller.LoadGCode(path, ignore_empty, ignore_comment);
            loaded_file_lines = g_controller.GetQueue().size();
            
            FILE* f = fopen(path.c_str(), "rb");
            if (f) {
                fseek(f, 0, SEEK_END);
                long size = ftell(f);
                fclose(f);
                char size_buf[32];
                snprintf(size_buf, sizeof(size_buf), "%.2f MB", size / (1024.0 * 1024.0));
                loaded_file_size = size_buf;
            }
        }
    }
    
    ImGui::Spacing();
    
    bool has_bbox = g_controller.GetBoundingBox(min_x, max_x, min_y, max_y);
    bool can_frame = has_bbox && g_controller.IsConnected() && (g_controller.GetState().status == "Idle");
    
    if (!can_frame) ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.5f, 0.8f, 1.0f));
    if (ImGui::Button("走边框 (Frame)", ImVec2(-FLT_MIN, 30))) {
        g_controller.Frame();
    }
    ImGui::PopStyleColor();
    if (!can_frame) ImGui::EndDisabled();

    ImGui::Spacing();
    ImGui::Spacing();
    ToggleButton("ignore_empty", &ignore_empty); ImGui::SameLine(); ImGui::Text("忽略空行"); ImGui::SameLine(160);
    ToggleButton("ignore_comment", &ignore_comment); ImGui::SameLine(); ImGui::Text("忽略注释行");
    EndPanel();

    BeginPanel("TaskPanel", "任务控制", 0);
    
    ImGui::Spacing(); float btn_w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 3) / 4.0f;
    
    if (!g_controller.IsConnected()) ImGui::BeginDisabled();
    
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.65f, 0.27f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.70f, 0.30f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.10f, 0.55f, 0.20f, 1.0f));
    if (ImGui::Button("开始", ImVec2(btn_w, 40))) g_controller.StartJob();
    ImGui::PopStyleColor(3); ImGui::SameLine();
    
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.99f, 0.49f, 0.08f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.00f, 0.55f, 0.15f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.90f, 0.40f, 0.05f, 1.0f));
    if (ImGui::Button("暂停", ImVec2(btn_w, 40))) g_controller.PauseJob();
    ImGui::PopStyleColor(3); ImGui::SameLine();
    
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.48f, 1.00f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.10f, 0.55f, 1.00f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.00f, 0.40f, 0.90f, 1.0f));
    if (ImGui::Button("继续", ImVec2(btn_w, 40))) g_controller.ResumeJob();
    ImGui::PopStyleColor(3); ImGui::SameLine();
    
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.86f, 0.21f, 0.27f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.90f, 0.25f, 0.30f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.75f, 0.15f, 0.20f, 1.0f));
    if (ImGui::Button("停止", ImVec2(btn_w, 40))) g_controller.StopJob();
    ImGui::PopStyleColor(3);
    
    if (!g_controller.IsConnected()) ImGui::EndDisabled();

    EndPanel();

    BeginPanel("ProgressPanel", "进度信息", -1); // take remaining space
    auto q = g_controller.GetQueue();
    int total = q.size();
    int sent = g_controller.GetSentLines();
    float prog = total > 0 ? (float)sent / total : 0;
    
    ImGui::Text("当前行:"); ImGui::SameLine(100); ImGui::Text("%d / %d", sent, total);
    ImGui::Text("已发送行:"); ImGui::SameLine(100); ImGui::Text("%d", sent);
    ImGui::Text("进度:"); ImGui::SameLine(100); ImGui::Text("%.1f%%", prog * 100);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.00f, 0.48f, 1.00f, 1.0f));
    ImGui::ProgressBar(prog, ImVec2(-FLT_MIN, 0));
    ImGui::PopStyleColor();
    ImGui::Spacing();
    
    auto format_time = [](double seconds) -> std::string {
        int h = (int)(seconds / 3600);
        int m = (int)(seconds / 60) % 60;
        int s = (int)seconds % 60;
        char buf[64];
        snprintf(buf, sizeof(buf), "%02d:%02d:%02d", h, m, s);
        return std::string(buf);
    };
    
    ImGui::Text("已用时间:"); ImGui::SameLine(100); ImGui::Text("%s", format_time(g_controller.GetElapsedSeconds()).c_str());
    ImGui::Text("预计剩余:"); ImGui::SameLine(100); ImGui::Text("%s", format_time(g_controller.GetEstimatedRemainingSeconds()).c_str());
    EndPanel();
}

static void DrawCenterPanel() {
    float height = g_minimal_mode ? 0 : 330;
    ImGui::BeginChild("CenterUpper", ImVec2(0, height), false);
    if (ImGui::BeginTable("CenterUpperLayout", 2, ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableNextColumn();
        
        // Jog
        BeginPanel("JogPanel", "手动控制 (Jog)");
        ImGui::Text("步进 (mm)"); ImGui::SameLine(150); ImGui::Text("Jog 速度 (mm/min)");
        
        if (!g_controller.IsConnected()) ImGui::BeginDisabled();
        
        static int current_step_idx = 3; // 1mm
        const char* step_options[] = { "0.01", "0.1", "0.5", "1", "5", "10", "100", "连续 (Continuous)" };
        ImGui::SetNextItemWidth(120);
        ImGui::Combo("##Step", &current_step_idx, step_options, IM_ARRAYSIZE(step_options));
        
        float step_val = 1.0f;
        bool is_continuous = false;
        if (current_step_idx == 7) {
            is_continuous = true;
            step_val = 10000.0f;
        } else {
            step_val = std::stof(step_options[current_step_idx]);
        }
        
        ImGui::SameLine(150);
        static int current_speed = 1000;
        ImGui::SetNextItemWidth(100);
        ImGui::InputInt("##Speed", &current_speed, 100, 500);
        if (current_speed < 10) current_speed = 10;
        if (current_speed > 10000) current_speed = 10000;
        
        ImGui::Spacing(); ImGui::Spacing();
        
        float cx = ImGui::GetCursorPosX();
        float btnSize = 40;
        float spacing = 5;
        
        auto HandleJogBtn = [&](const char* label, float dx, float dy, float dz) {
            bool clicked = ImGui::Button(label, ImVec2(btnSize, btnSize));
            if (is_continuous) {
                if (ImGui::IsItemActivated()) g_controller.Jog(dx * step_val, dy * step_val, dz * step_val, current_speed);
                if (ImGui::IsItemDeactivated()) g_controller.JogCancel();
            } else {
                if (clicked) g_controller.Jog(dx * step_val, dy * step_val, dz * step_val, current_speed);
            }
        };

        // Row 1
        ImGui::SetCursorPosX(cx + btnSize + spacing);
        HandleJogBtn("Y+", 0, 1, 0);
        
        // Row 2
        ImGui::SetCursorPosX(cx);
        HandleJogBtn("X-", -1, 0, 0);
        ImGui::SameLine(0, spacing);
        if (ImGui::Button("H", ImVec2(btnSize, btnSize))) g_controller.Home();
        ImGui::SameLine(0, spacing);
        HandleJogBtn("X+", 1, 0, 0);
        ImGui::SameLine(0, spacing * 4);
        HandleJogBtn("Z+", 0, 0, 1);
        
        // Row 3
        ImGui::SetCursorPosX(cx + btnSize + spacing);
        HandleJogBtn("Y-", 0, -1, 0);
        ImGui::SameLine(0, spacing + btnSize + spacing * 4);
        HandleJogBtn("Z-", 0, 0, -1);
        
        ImGui::Spacing(); ImGui::Spacing();
        ImGui::Text("工作零点设置:");
        if (ImGui::Button("X=0", ImVec2(40, 25))) g_controller.SetZero("X"); ImGui::SameLine();
        if (ImGui::Button("Y=0", ImVec2(40, 25))) g_controller.SetZero("Y"); ImGui::SameLine();
        if (ImGui::Button("Z=0", ImVec2(40, 25))) g_controller.SetZero("Z"); ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6f, 0.2f, 0.2f, 1.0f));
        if (ImGui::Button("全部清零", ImVec2(70, 25))) g_controller.SetZero("ALL");
        ImGui::PopStyleColor();
        
        if (!g_controller.IsConnected()) ImGui::EndDisabled();
        
        EndPanel();

        ImGui::TableNextColumn();
        
        // Coords
        BeginPanel("CoordPanel", "位置 (坐标)");
        if (g_minimal_mode) ImGui::SetWindowFontScale(2.5f);
        if (ImGui::BeginTable("Coords", 5, ImGuiTableFlags_None)) {
            ImGui::TableSetupColumn("轴", ImGuiTableColumnFlags_WidthFixed, g_minimal_mode ? 50 : 30);
            ImGui::TableSetupColumn("机床(MPos)", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("状态", ImGuiTableColumnFlags_WidthFixed, g_minimal_mode ? 80 : 40);
            ImGui::TableSetupColumn("工作(WPos)", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("状态", ImGuiTableColumnFlags_WidthFixed, g_minimal_mode ? 80 : 40);
            ImGui::TableHeadersRow();
            
            GrblState state = g_controller.GetState();
            const char* axes[] = {"X", "Y", "Z"};
            for (int i = 0; i < 3; i++) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0); ImGui::Text("%s", axes[i]);
                ImGui::TableSetColumnIndex(1); ImGui::TextColored(ImVec4(0,1,0,1), "%.3f", state.mpos[i]);
                ImGui::TableSetColumnIndex(2); ImGui::TextColored(ImVec4(0,1,0,1), "●");
                ImGui::TableSetColumnIndex(3); ImGui::TextColored(ImVec4(0,1,0,1), "%.3f", state.wpos[i]);
                ImGui::TableSetColumnIndex(4); ImGui::TextColored(ImVec4(0,1,0,1), "●");
            }
            ImGui::EndTable();
        }
        if (g_minimal_mode) ImGui::SetWindowFontScale(1.0f);
        EndPanel();
        
        ImGui::EndTable();
    }
    ImGui::EndChild();
    
    if (!g_minimal_mode) {
        // G-Code Queue Table
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.12f, 0.15f, 1.0f));
    ImGui::BeginChild("GCodeQueuePanel", ImVec2(0, 0), true);
    
    static bool auto_scroll_queue = true;
    ImGui::Checkbox("自动滚动跟踪机床", &auto_scroll_queue);
    
    if (ImGui::BeginTable("GCodeQueue", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 40.0f);
        ImGui::TableSetupColumn("Command", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 100.0f);
        ImGui::TableSetupColumn("Response", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        
        auto q = g_controller.GetQueue();
        
        static int last_sent = 0;
        int current_sent = g_controller.GetSentLines();
        bool should_scroll = auto_scroll_queue && (current_sent > last_sent);
        last_sent = current_sent;
        
        ImGuiListClipper clipper;
        clipper.Begin(q.size());
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
                const auto& cmd = q[i];
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0); ImGui::Text("%d", cmd.id);
                ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(cmd.text.c_str());
                ImGui::TableSetColumnIndex(2); 
                if (cmd.state == "Processed") ImGui::TextColored(ImVec4(0,1,0,1), "%s", cmd.state.c_str());
                else if (cmd.state == "Sent") ImGui::TextColored(ImVec4(0.3f, 0.6f, 1.0f, 1.0f), "%s", cmd.state.c_str());
                else ImGui::TextColored(ImVec4(1,0.8f,0,1), "%s", cmd.state.c_str());
                ImGui::TableSetColumnIndex(3); ImGui::TextUnformatted(cmd.response.c_str());
                
                if (should_scroll && i == current_sent - 1) {
                    ImGui::SetScrollHereY(0.5f); // scroll to center
                    should_scroll = false;
                }
            }
        }
        
        // If the sent line was not in the display range during clipper, 
        // we force scroll using the item height manually.
        if (should_scroll && current_sent > 0 && current_sent <= q.size()) {
            ImGui::SetScrollY((current_sent - 1) * ImGui::GetTextLineHeightWithSpacing());
        }
        
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    } // end if (!g_minimal_mode)
}

static void DrawRightPanel() {
    BeginPanel("CtrlPanel", "控制", 170);
    
    if (g_minimal_mode) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.6f, 1.0f, 1.0f));
        if (ImGui::Button("退出免打扰模式", ImVec2(-FLT_MIN, 35))) g_minimal_mode = false;
        ImGui::PopStyleColor();
    } else {
        if (ImGui::Button("进入免打扰模式", ImVec2(-FLT_MIN, 35))) g_minimal_mode = true;
    }
    ImGui::Spacing(); ImGui::Spacing();
    
    if (!g_controller.IsConnected()) ImGui::BeginDisabled();
    
    float btn_w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3.0f;
    if (ImGui::Button("解锁 (X)", ImVec2(btn_w, 40))) g_controller.Unlock(); ImGui::SameLine();
    if (ImGui::Button("软复位", ImVec2(btn_w, 40))) g_controller.SoftReset(); ImGui::SameLine();
    if (ImGui::Button("回零 (H)", ImVec2(btn_w, 40))) g_controller.Home();
    
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.86f, 0.21f, 0.27f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.90f, 0.25f, 0.30f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.75f, 0.15f, 0.20f, 1.0f));
    if (ImGui::Button("急停 / 保持进给 (Feed Hold)", ImVec2(-FLT_MIN, 40))) {
        g_controller.PauseJob();
    }
    ImGui::PopStyleColor(3);
    
    if (!g_controller.IsConnected()) ImGui::EndDisabled();
    
    EndPanel();
    
    BeginPanel("StatePanel", "实时状态", 190);
    GrblState state = g_controller.GetState();
    ImGui::Text("GRBL 状态:"); ImGui::SameLine(); 
    ImGui::TextColored(ImVec4(0,1,0,1), "%s", state.status.c_str());
    ImGui::Spacing();
    
    ImGui::Text("进给 (F): %d", state.feed_rate); 
    // Assuming max feedrate might be something like 3000 for a small CNC, scale the progress bar 
    ImGui::ProgressBar(std::min((float)state.feed_rate / 3000.0f, 1.0f), ImVec2(-FLT_MIN, 0));
    
    ImGui::Text("主轴 (S): %d", state.spindle_speed); 
    ImGui::ProgressBar(std::min((float)state.spindle_speed / 10000.0f, 1.0f), ImVec2(-FLT_MIN, 0));
    ImGui::Text("进给倍率: 100%%"); ImGui::ProgressBar(1.0f, ImVec2(-FLT_MIN, 0));
    ImGui::Text("主轴倍率: 100%%"); ImGui::ProgressBar(1.0f, ImVec2(-FLT_MIN, 0));
    EndPanel();
    
    BeginPanel("ConsolePanel", "日志 / 控制台", -1);
    if (ImGui::Button("清空", ImVec2(60, 25))) g_controller.ClearLogs(); ImGui::SameLine();
    if (ImGui::Button("复制", ImVec2(60, 25))) {
        std::string all_logs;
        for (const auto& log : g_controller.GetLogs()) {
            all_logs += log + "\n";
        }
        ImGui::SetClipboardText(all_logs.c_str());
    }
    ImGui::SameLine();
    static bool auto_scroll = true;
    ImGui::Checkbox("自动滚动", &auto_scroll);
    
    ImGui::BeginChild("LogScrollRegion", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
    auto logs = g_controller.GetLogs();
    for (const auto& log : logs) {
        if (log.find(">>") != std::string::npos) ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f), "%s", log.c_str());
        else ImGui::TextColored(ImVec4(0.4f, 0.8f, 0.4f, 1.0f), "%s", log.c_str());
    }
    if (auto_scroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
        ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
    EndPanel();
}

static void DrawMinimalGui() {
    float window_w = ImGui::GetContentRegionAvail().x;
    float window_h = ImGui::GetContentRegionAvail().y;

    if (ImGui::BeginTable("MinimalGrid", 3, ImGuiTableFlags_None)) {
        ImGui::TableSetupColumn("Left", ImGuiTableColumnFlags_WidthFixed, window_w * 0.25f);
        ImGui::TableSetupColumn("Center", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Right", ImGuiTableColumnFlags_WidthFixed, window_w * 0.25f);
        
        ImGui::TableNextRow();
        
        // --- Left Column ---
        ImGui::TableNextColumn();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.12f, 0.12f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(15.0f, 15.0f));
        ImGui::BeginChild("MinLeft", ImVec2(0, window_h), true);
        
        // Connection Section
        ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "CONNECTION STATUS");
        ImGui::Separator(); ImGui::Spacing();
        if (g_controller.IsConnected()) {
            ImGui::TextColored(ImVec4(0.2f, 0.8f, 0.2f, 1.0f), "● ONLINE");
            ImGui::Text("COM: %s", (current_port >= 0 && current_port < ports.size()) ? ports[current_port].c_str() : "N/A");
            ImGui::Text("BAUD: %s", baud_rates[current_baud]);
            ImGui::Spacing();
            if (ImGui::Button("DISCONNECT", ImVec2(-FLT_MIN, 40))) g_controller.Disconnect();
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "● OFFLINE");
            ImGui::Spacing();
            
            if (ports.empty()) ports = g_controller.GetAvailablePorts();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##MinPort", (current_port >= 0 && current_port < ports.size()) ? ports[current_port].c_str() : "Select Port")) {
                for (int i = 0; i < ports.size(); i++) {
                    if (ImGui::Selectable(ports[i].c_str(), current_port == i)) current_port = i;
                }
                ImGui::EndCombo();
            }
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::Combo("##MinBaud", &current_baud, baud_rates, IM_ARRAYSIZE(baud_rates));
            ImGui::Spacing();
            if (ImGui::Button("CONNECT", ImVec2(-FLT_MIN, 40))) {
                if (!ports.empty() && current_port < ports.size()) g_controller.Connect(ports[current_port], std::stoi(baud_rates[current_baud]));
            }
            ImGui::Spacing();
            if (ImGui::Button("REFRESH PORTS", ImVec2(-FLT_MIN, 30))) {
                ports = g_controller.GetAvailablePorts();
                current_port = 0;
            }
            ImGui::Spacing();
            if (ImGui::Button("DIAGNOSE", ImVec2(-FLT_MIN, 30))) {
                g_controller.StartDiagnosis();
                diag_modal_open = true;
            }
        }
        ImGui::Spacing(); ImGui::Spacing(); ImGui::Spacing();
        
        // G-Code File Section
        ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "G-CODE FILE");
        ImGui::Separator(); ImGui::Spacing();
        std::string d_path = loaded_file_path;
        if (d_path.length() > 25) d_path = "..." + d_path.substr(d_path.length() - 22);
        ImGui::TextColored(ImVec4(0.3f, 0.6f, 1.0f, 1.0f), "%s", d_path.c_str());
        ImGui::Text("%s", loaded_file_size.c_str());
        ImGui::Text("%d LINES", loaded_file_lines);
        
        float min_x, max_x, min_y, max_y;
        if (g_controller.GetBoundingBox(min_x, max_x, min_y, max_y)) {
            ImGui::Text("SIZE: %.1f x %.1f mm", max_x - min_x, max_y - min_y);
        }
        
        ImGui::Spacing();
        if (ImGui::Button("OPEN", ImVec2(-FLT_MIN, 40))) {
            std::string path = OpenFileDialog();
            if (!path.empty()) {
                loaded_file_path = path;
                g_controller.LoadGCode(path, ignore_empty, ignore_comment);
                loaded_file_lines = g_controller.GetQueue().size();
                FILE* f = fopen(path.c_str(), "rb");
                if (f) {
                    fseek(f, 0, SEEK_END);
                    double sz = ftell(f) / (1024.0 * 1024.0);
                    fclose(f);
                    char buf[32];
                    snprintf(buf, sizeof(buf), "%.2f MB", sz);
                    loaded_file_size = buf;
                }
            }
        }
        
        ImGui::Spacing();
        
        bool has_bbox = g_controller.GetBoundingBox(min_x, max_x, min_y, max_y);
        bool can_frame = has_bbox && g_controller.IsConnected() && (g_controller.GetState().status == "Idle");
        
        if (!can_frame) ImGui::BeginDisabled();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.5f, 0.8f, 1.0f));
        if (ImGui::Button("FRAME", ImVec2(-FLT_MIN, 40))) {
            g_controller.Frame();
        }
        ImGui::PopStyleColor();
        if (!can_frame) ImGui::EndDisabled();
        
        ImGui::Spacing(); ImGui::Spacing(); ImGui::Spacing();
        
        // Progress Section
        ImGui::SetCursorPosY(window_h - 130);
        ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "PROGRESS BAR");
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 120);
        GrblState state = g_controller.GetState();
        if (state.status == "Run") ImGui::TextColored(ImVec4(0.3f, 0.6f, 1.0f, 1.0f), "STATUS: RUNNING");
        else if (state.status == "Hold") ImGui::TextColored(ImVec4(0.9f, 0.5f, 0.1f, 1.0f), "STATUS: PAUSED");
        else ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "STATUS: IDLE");
        
        ImGui::Separator(); ImGui::Spacing();
        
        auto q = g_controller.GetQueue();
        int total = q.size();
        int sent = g_controller.GetSentLines();
        float prog = total > 0 ? (float)sent / total : 0;
        
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.00f, 0.48f, 1.00f, 1.0f));
        ImGui::ProgressBar(prog, ImVec2(-FLT_MIN, 35), "");
        ImGui::PopStyleColor();
        
        auto format_time = [](double seconds) -> std::string {
            int h = (int)(seconds / 3600);
            int m = (int)(seconds / 60) % 60;
            int s = (int)seconds % 60;
            char buf[64];
            snprintf(buf, sizeof(buf), "%02d:%02d:%02d", h, m, s);
            return std::string(buf);
        };
        ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "ELAPSED: "); ImGui::SameLine(100); ImGui::Text("%s", format_time(g_controller.GetElapsedSeconds()).c_str());
        ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "REMAINING: "); ImGui::SameLine(100); ImGui::Text("%s", format_time(g_controller.GetEstimatedRemainingSeconds()).c_str());
        
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        // --- Center Column ---
        ImGui::TableNextColumn();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.15f, 0.15f, 0.15f, 1.0f));
        ImGui::BeginChild("MinCenter", ImVec2(0, window_h), true);
        
        ImGui::SetCursorPosX((ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("MACHINE STATUS").x) * 0.5f);
        ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "MACHINE STATUS");
        ImGui::Separator();
        
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 10);
        state = g_controller.GetState(); // Update state
        
        if (g_font_huge) ImGui::PushFont(g_font_huge);
        ImGui::SetWindowFontScale(0.6f);
        std::string st_str = state.status;
        std::string st_str_up = st_str;
        for (auto & c: st_str_up) c = toupper(c);
        
        ImVec4 st_col = ImVec4(0.7f, 0.7f, 0.7f, 1.0f);
        if (st_str_up == "RUN") st_col = ImVec4(0.2f, 0.8f, 0.2f, 1.0f);
        else if (st_str_up == "HOLD") st_col = ImVec4(0.9f, 0.5f, 0.1f, 1.0f);
        else if (st_str_up == "ALARM") st_col = ImVec4(1.0f, 0.2f, 0.2f, 1.0f);
        
        ImGui::SetCursorPosX((ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(st_str_up.c_str()).x) * 0.5f);
        ImGui::TextColored(st_col, "%s", st_str_up.c_str());
        ImGui::SetWindowFontScale(1.0f);
        if (g_font_huge) ImGui::PopFont();

        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 5);
        char fs_buf[64];
        snprintf(fs_buf, sizeof(fs_buf), "FEED: %d   SPINDLE: %d", state.feed_rate, state.spindle_speed);
        ImGui::SetCursorPosX((ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(fs_buf).x) * 0.5f);
        ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "%s", fs_buf);
        
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 20);
        char buf[128];
        if (g_font_huge) ImGui::PushFont(g_font_huge);
        else ImGui::SetWindowFontScale(5.0f);
        
        snprintf(buf, sizeof(buf), "X: %.3f", state.wpos[0]);
        ImGui::SetCursorPosX((ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(buf).x) * 0.5f);
        ImGui::TextColored(ImVec4(1,1,1,1), buf);
        
        snprintf(buf, sizeof(buf), "Y: %.3f", state.wpos[1]);
        ImGui::SetCursorPosX((ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(buf).x) * 0.5f);
        ImGui::TextColored(ImVec4(1,1,1,1), buf);
        
        snprintf(buf, sizeof(buf), "Z: %.3f", state.wpos[2]);
        ImGui::SetCursorPosX((ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(buf).x) * 0.5f);
        ImGui::TextColored(ImVec4(1,1,1,1), buf);
        
        if (g_font_huge) ImGui::PopFont();
        else ImGui::SetWindowFontScale(1.0f);
        
        // Minimal Jog
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 60);
        float jbtn = 75.0f;
        float jspc = 15.0f;
        float jstart_x = (ImGui::GetContentRegionAvail().x - (jbtn*3 + jspc*2)) * 0.5f;
        
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.22f, 0.25f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.3f, 0.35f, 0.4f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.4f, 0.45f, 0.5f, 1.0f));
        
        if (!g_controller.IsConnected()) ImGui::BeginDisabled();
        
        ImGui::SetCursorPosX(jstart_x + jbtn + jspc);
        if (ImGui::Button("Y+", ImVec2(jbtn, jbtn))) g_controller.Jog(0, 10, 0, 1000);
        
        ImGui::SetCursorPosX(jstart_x);
        if (ImGui::Button("X-", ImVec2(jbtn, jbtn))) g_controller.Jog(-10, 0, 0, 1000);
        ImGui::SameLine(0, jspc);
        if (ImGui::Button("H", ImVec2(jbtn, jbtn))) g_controller.Home();
        ImGui::SameLine(0, jspc);
        if (ImGui::Button("X+", ImVec2(jbtn, jbtn))) g_controller.Jog(10, 0, 0, 1000);
        
        ImGui::SetCursorPosX(jstart_x + jbtn + jspc);
        if (ImGui::Button("Y-", ImVec2(jbtn, jbtn))) g_controller.Jog(0, -10, 0, 1000);
        
        // Zero Buttons
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 40);
        float zbtn_w = (ImGui::GetContentRegionAvail().x - 3*jspc) / 4.0f;
        if (ImGui::Button("ZERO X", ImVec2(zbtn_w, 40))) g_controller.SetZero("X"); ImGui::SameLine(0, jspc);
        if (ImGui::Button("ZERO Y", ImVec2(zbtn_w, 40))) g_controller.SetZero("Y"); ImGui::SameLine(0, jspc);
        if (ImGui::Button("ZERO Z", ImVec2(zbtn_w, 40))) g_controller.SetZero("Z"); ImGui::SameLine(0, jspc);
        
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6f, 0.2f, 0.2f, 1.0f));
        if (ImGui::Button("ZERO ALL", ImVec2(zbtn_w, 40))) g_controller.SetZero("ALL");
        ImGui::PopStyleColor();
        
        if (!g_controller.IsConnected()) ImGui::EndDisabled();
        
        ImGui::PopStyleColor(3);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        
        // --- Right Column ---
        ImGui::TableNextColumn();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.12f, 0.12f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(15.0f, 15.0f));
        ImGui::BeginChild("MinRight", ImVec2(0, window_h), true);
        
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.3f, 0.3f, 0.3f, 1.0f));
        if (ImGui::Button("退出免打扰模式", ImVec2(-FLT_MIN, 40))) g_minimal_mode = false;
        ImGui::PopStyleColor();
        
        ImGui::Spacing(); ImGui::Spacing(); ImGui::Spacing();
        
        if (!g_controller.IsConnected()) ImGui::BeginDisabled();
        
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.22f, 0.25f, 1.0f));
        if (ImGui::Button("UNLOCK", ImVec2(-FLT_MIN, 50))) g_controller.Unlock();
        if (ImGui::Button("HOME", ImVec2(-FLT_MIN, 50))) g_controller.Home();
        if (ImGui::Button("SOFT RESET", ImVec2(-FLT_MIN, 50))) g_controller.SoftReset();
        ImGui::PopStyleColor();
        
        ImGui::Spacing(); ImGui::Spacing(); ImGui::Spacing();
        
        if (g_font_huge) ImGui::PushFont(g_font_huge);
        if (g_font_huge) ImGui::SetWindowFontScale(0.4f);
        else ImGui::SetWindowFontScale(2.0f);
        
        float b_h = (window_h - ImGui::GetCursorPosY() - 15.0f) / 4.0f - 10.0f;
        if (b_h < 60.0f) b_h = 60.0f;
        
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.65f, 0.27f, 1.0f));
        if (ImGui::Button("START", ImVec2(-FLT_MIN, b_h))) g_controller.StartJob();
        ImGui::PopStyleColor();
        
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.99f, 0.49f, 0.08f, 1.0f));
        if (ImGui::Button("PAUSE", ImVec2(-FLT_MIN, b_h))) g_controller.PauseJob();
        ImGui::PopStyleColor();
        
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.48f, 1.00f, 1.0f));
        if (ImGui::Button("RESUME", ImVec2(-FLT_MIN, b_h))) g_controller.ResumeJob();
        ImGui::PopStyleColor();
        
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.86f, 0.21f, 0.27f, 1.0f));
        if (ImGui::Button("STOP", ImVec2(-FLT_MIN, b_h))) g_controller.StopJob();
        ImGui::PopStyleColor();
        
        if (!g_controller.IsConnected()) ImGui::EndDisabled();
        
        if (g_font_huge) ImGui::PopFont();
        ImGui::SetWindowFontScale(1.0f);
        
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        
        ImGui::EndTable();
    }
}

void Init() {}

void Render() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGuiWindowFlags window_flags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar 
        | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove 
        | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
    ImGui::Begin("MainLayout", nullptr, window_flags);

    float status_bar_height = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().FramePadding.y * 2.0f;
    ImGui::BeginChild("Workspace", ImVec2(0, -status_bar_height - 10.0f), false, ImGuiWindowFlags_None);

    if (g_minimal_mode) {
        DrawMinimalGui();
    } else {
        if (ImGui::BeginTable("MainGrid", 3, ImGuiTableFlags_Resizable)) {
            ImGui::TableSetupColumn("Left", ImGuiTableColumnFlags_WidthStretch, 0.22f);
            ImGui::TableSetupColumn("Center", ImGuiTableColumnFlags_WidthStretch, 0.53f);
            ImGui::TableSetupColumn("Right", ImGuiTableColumnFlags_WidthStretch, 0.25f);
            
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); DrawLeftPanel();
            ImGui::TableNextColumn(); DrawCenterPanel();
            ImGui::TableNextColumn(); DrawRightPanel();

            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    // Status Bar
    ImGui::Separator();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(30.0f, 0.0f));
    
    if (g_controller.IsConnected()) {
        ImGui::TextColored(ImVec4(0,1,0,1), "● 已连接");
    } else {
        ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "● 未连接");
    }
    ImGui::SameLine();
    
    ImGui::Text("RX 缓冲区: %d / 127", g_controller.GetRxBufferFill()); ImGui::SameLine();
    ImGui::Text("已发送行: %d", g_controller.GetSentLines());
    
    ImGui::PopStyleVar();

    // Diagnosis modal (must be at root level)
    DrawDiagnosisModal();

    ImGui::End();
    ImGui::PopStyleVar();
}

void Shutdown() {}

static void DrawDiagnosisModal() {
    static bool was_open = false;
    if (diag_modal_open && !was_open) {
        ImGui::OpenPopup("串口诊断");
    }
    was_open = diag_modal_open;

    // Always check for the popup in this frame
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(480, 0), ImGuiCond_Appearing);
    
    if (ImGui::BeginPopupModal("串口诊断", &diag_modal_open, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
        DiagResult result = g_controller.GetDiagResult();
        
        ImGui::Spacing();
        
        for (int i = 0; i < (int)result.steps.size(); i++) {
            auto& step = result.steps[i];
            
            // Status icon
            switch (step.status) {
                case DiagStep::OK:
                    ImGui::TextColored(ImVec4(0.2f, 0.85f, 0.3f, 1.0f), "\xe2\x9c\x85"); // checkmark
                    break;
                case DiagStep::Fail:
                    ImGui::TextColored(ImVec4(0.95f, 0.25f, 0.25f, 1.0f), "\xe2\x9d\x8c"); // cross
                    break;
                case DiagStep::Running:
                    ImGui::TextColored(ImVec4(0.3f, 0.6f, 1.0f, 1.0f), "\xe2\x8f\xb3"); // hourglass
                    break;
                default:
                    ImGui::TextColored(ImVec4(0.4f, 0.4f, 0.4f, 1.0f), "\xe2\x97\x8b"); // circle
                    break;
            }
            
            ImGui::SameLine();
            ImGui::Text("%s", step.label.c_str());
            
            if (!step.detail.empty()) {
                ImGui::SameLine(280);
                if (step.status == DiagStep::OK) {
                    ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "%s", step.detail.c_str());
                } else if (step.status == DiagStep::Fail) {
                    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", step.detail.c_str());
                } else {
                    ImGui::TextColored(ImVec4(0.6f, 0.7f, 0.9f, 1.0f), "%s", step.detail.c_str());
                }
            }
            
            if (!step.sub_info.empty()) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 30);
                ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "%s", step.sub_info.c_str());
            }
            
            if (step.status == DiagStep::Running) {
                // Animated progress bar
                float progress = (float)(ImGui::GetTime() * 0.4);
                progress = progress - (int)progress; // 0..1
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 30);
                ImGui::ProgressBar(progress, ImVec2(200, 6), "");
            }
            
            ImGui::Spacing();
        }
        
        // Summary section
        if (result.finished) {
            ImGui::Separator();
            ImGui::Spacing();
            
            if (result.success) {
                ImGui::TextColored(ImVec4(0.2f, 0.85f, 0.3f, 1.0f), "%s", result.summary.c_str());
            } else {
                ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "%s", result.summary.c_str());
                ImGui::PopTextWrapPos();
            }
            
            ImGui::Spacing();
            
            if (result.success) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.65f, 0.27f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.75f, 0.30f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.12f, 0.55f, 0.22f, 1.0f));
                if (ImGui::Button("立即连接", ImVec2(120, 32))) {
                    // Find port index and set baud
                    for (int i = 0; i < (int)ports.size(); i++) {
                        // Match by port name prefix (e.g. "COM5")
                        if (ports[i].find(result.found_port) == 0) {
                            current_port = i;
                            break;
                        }
                    }
                    // Set baud rate
                    for (int i = 0; i < IM_ARRAYSIZE(baud_rates); i++) {
                        if (std::stoi(baud_rates[i]) == result.found_baud) {
                            current_baud = i;
                            break;
                        }
                    }
                    g_controller.Connect(result.found_port, result.found_baud);
                    diag_modal_open = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopStyleColor(3);
                ImGui::SameLine();
            } else {
                if (ImGui::Button("重新诊断", ImVec2(120, 32))) {
                    g_controller.StartDiagnosis();
                }
                ImGui::SameLine();
            }
            
            if (ImGui::Button("关闭", ImVec2(80, 32))) {
                diag_modal_open = false;
                ImGui::CloseCurrentPopup();
            }
        }
        
        ImGui::EndPopup();
    }
}

} // namespace Gui
