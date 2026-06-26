#include "CncController.h"
#include <chrono>
#include <sstream>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <regex>

CncController::CncController() {
    m_run_io_thread = true;
    m_io_thread = std::thread(&CncController::IoThread, this);
}

CncController::~CncController() {
    m_run_io_thread = false;
    if (m_io_thread.joinable()) {
        m_io_thread.join();
    }
    if (m_diag_thread.joinable()) {
        m_diag_thread.join();
    }
    if (m_serial.isOpen()) {
        m_serial.close();
    }
}

std::vector<std::string> CncController::GetAvailablePorts() {
    std::vector<std::string> ports;
    std::vector<serial::PortInfo> devices_found = serial::list_ports();
    for (const auto& device : devices_found) {
        ports.push_back(device.port);
    }
    return ports;
}

std::vector<serial::PortInfo> CncController::GetAvailablePortsDetailed() {
    return serial::list_ports();
}

bool CncController::Connect(const std::string& port, int baudrate) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_serial.isOpen()) {
        m_serial.close();
    }
    try {
        m_serial.setPort(port);
        m_serial.setBaudrate(baudrate);
        serial::Timeout to = serial::Timeout::simpleTimeout(50);
        m_serial.setTimeout(to);
        m_serial.open();
        
        m_connected = m_serial.isOpen();
        if (m_connected) {
            // Assert DTR/RTS to trigger hardware reset on Arduino-based boards
            m_serial.setDTR(true);
            m_serial.setRTS(true);
            
            // Sleep briefly to let the hardware reset take effect
            std::this_thread::sleep_for(std::chrono::milliseconds(100));

            // Send GRBL Soft Reset (Ctrl+X) as a fallback software reset
            uint8_t reset_cmd = 0x18;
            m_serial.write(&reset_cmd, 1);
            
            // Give it a moment to process the soft reset before sending wake-up
            std::this_thread::sleep_for(std::chrono::milliseconds(50));

            // Send wake-up sequence; IoThread handles the rest
            m_serial.write("\r\n\r\n");
            m_state.status = "Connecting";
        }
    } catch (std::exception& e) {
        m_connected = false;
        AddLog(std::string("Connection failed: ") + e.what(), false);
    }
    return m_connected;
}

void CncController::Disconnect() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_serial.isOpen()) {
        m_serial.close();
    }
    m_connected = false;
    m_state.status = "Disconnected";
    while (!m_priority_queue.empty()) m_priority_queue.pop();
    while (!m_blocking_queue.empty()) m_blocking_queue.pop();
    m_sent_commands.clear();
    m_buffer_fill = 0;
    m_job_running = false;
    m_job_paused = false;
    m_stream_error = false;
}

bool CncController::IsConnected() const {
    return m_connected;
}

void CncController::AddLog(const std::string& msg, bool is_tx) {
    auto now = std::chrono::system_clock::now();
    std::time_t now_c = std::chrono::system_clock::to_time_t(now);
    std::tm* parts = std::localtime(&now_c);
    
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "[%H:%M:%S] ", parts);
    
    std::string direction = is_tx ? ">> " : "<< ";
    m_logs.push_back(std::string(buffer) + direction + msg);
    
    if (m_logs.size() > 1000) {
        m_logs.erase(m_logs.begin());
    }
}

void CncController::QueueBlockingCommand(const std::string& cmd) {
    if (m_serial.isOpen()) {
        m_blocking_queue.push(cmd);
    }
}

void CncController::SendRealtimeCmd(uint8_t cmd) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_serial.isOpen()) {
        uint8_t data[1] = { cmd };
        m_serial.write(data, 1);
        if (cmd == '~') AddLog("~", true);
        else if (cmd == '!') AddLog("!", true);
        else if (cmd == 0x18) AddLog("Ctrl+X", true);
    }
}

void CncController::Jog(float dx, float dy, float dz, int feedrate) {
    std::stringstream ss;
    ss << "$J=G91";
    if (dx != 0.0f) ss << " X" << dx;
    if (dy != 0.0f) ss << " Y" << dy;
    if (dz != 0.0f) ss << " Z" << dz;
    ss << " F" << feedrate << "\n";
    
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_serial.isOpen()) {
        m_priority_queue.push(ss.str());
    }
}

void CncController::Home() {
    std::lock_guard<std::mutex> lock(m_mutex);
    QueueBlockingCommand("$H\n");
}

void CncController::Unlock() {
    std::lock_guard<std::mutex> lock(m_mutex);
    QueueBlockingCommand("$X\n");
}

void CncController::SoftReset() {
    SendRealtimeCmd(0x18);
}

void CncController::JogCancel() {
    SendRealtimeCmd(0x85);
}

void CncController::SetZero(const std::string& axis) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_serial.isOpen()) return;
    
    std::string cmd;
    if (axis == "ALL") {
        cmd = "G10 P0 L20 X0 Y0 Z0\n";
    } else {
        cmd = "G10 P0 L20 " + axis + "0\n";
    }
    if (m_job_running || !m_sent_commands.empty() || m_buffer_fill != 0) {
        AddLog("Set zero skipped: wait until the command buffer is idle.", false);
        return;
    }
    QueueBlockingCommand(cmd);
}

void CncController::LoadGCode(const std::string& filepath, bool ignore_empty, bool ignore_comment) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_queue.clear();
    m_current_line = 0;
    m_buffer_fill = 0;
    m_sent_commands.clear();
    while (!m_priority_queue.empty()) m_priority_queue.pop();
    while (!m_blocking_queue.empty()) m_blocking_queue.pop();
    m_sent_lines_count = 0;
    m_elapsed_seconds = 0;
    m_job_paused = false;
    m_stream_error = false;
    
    m_has_bbox = false;
    m_min_x = 999999.0f;
    m_max_x = -999999.0f;
    m_min_y = 999999.0f;
    m_max_y = -999999.0f;
    
    std::ifstream file(filepath);
    if (!file.is_open()) {
        AddLog("Failed to open file: " + filepath, false);
        return;
    }

    std::string line;
    int id = 1;
    
    float current_x = 0;
    float current_y = 0;
    bool is_absolute = true;

    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        
        // Trim leading spaces
        size_t start = line.find_first_not_of(" \t");
        if (start != std::string::npos) {
            line = line.substr(start);
        } else {
            line = "";
        }
        
        if (ignore_empty && line.empty()) continue;
        
        if (ignore_comment) {
            if (line.empty() || line[0] == ';' || line[0] == '(' || line[0] == '%') continue;
        }

        // Bounding box parsing
        std::string upper_line = line;
        for (char& c : upper_line) c = toupper(c);
        
        if (upper_line.find("G91") != std::string::npos) is_absolute = false;
        if (upper_line.find("G90") != std::string::npos) is_absolute = true;

        bool moved = false;
        size_t x_pos = upper_line.find('X');
        if (x_pos != std::string::npos) {
            try {
                float val = std::stof(upper_line.substr(x_pos + 1));
                current_x = is_absolute ? val : (current_x + val);
                moved = true;
            } catch(...) {}
        }
        size_t y_pos = upper_line.find('Y');
        if (y_pos != std::string::npos) {
            try {
                float val = std::stof(upper_line.substr(y_pos + 1));
                current_y = is_absolute ? val : (current_y + val);
                moved = true;
            } catch(...) {}
        }
        
        if (moved) {
            if (current_x < m_min_x) m_min_x = current_x;
            if (current_x > m_max_x) m_max_x = current_x;
            if (current_y < m_min_y) m_min_y = current_y;
            if (current_y > m_max_y) m_max_y = current_y;
            m_has_bbox = true;
        }

        GCodeCommand cmd;
        cmd.id = id++;
        cmd.text = line;
        cmd.state = "Pending";
        m_queue.push_back(cmd);
    }
}

bool CncController::GetBoundingBox(float& min_x, float& max_x, float& min_y, float& max_y) const {
    if (!m_has_bbox) return false;
    min_x = m_min_x;
    max_x = m_max_x;
    min_y = m_min_y;
    max_y = m_max_y;
    return true;
}

void CncController::Frame() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_serial.isOpen() || !m_has_bbox) return;
    
    // Send 5 points (bounding box) using safe speed or G0
    // Using G0 for quick framing, absolutely NO Z commands!
    m_priority_queue.push("G90\r\n");
    m_priority_queue.push("G0 X" + std::to_string(m_min_x) + " Y" + std::to_string(m_min_y) + "\r\n");
    m_priority_queue.push("G0 X" + std::to_string(m_max_x) + " Y" + std::to_string(m_min_y) + "\r\n");
    m_priority_queue.push("G0 X" + std::to_string(m_max_x) + " Y" + std::to_string(m_max_y) + "\r\n");
    m_priority_queue.push("G0 X" + std::to_string(m_min_x) + " Y" + std::to_string(m_max_y) + "\r\n");
    m_priority_queue.push("G0 X" + std::to_string(m_min_x) + " Y" + std::to_string(m_min_y) + "\r\n");
}

void CncController::StartJob() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_stream_error) {
        AddLog("Cannot start: stream is in error state. Stop/reset or reload G-code first.", false);
        return;
    }
    if (!m_blocking_queue.empty() || !m_sent_commands.empty() || m_buffer_fill != 0) {
        AddLog("Cannot start: waiting for pending command responses.", false);
        return;
    }
    if (m_queue.empty()) {
        AddLog("Cannot start: no G-code loaded.", false);
        return;
    }
    if (!m_job_running && !m_job_paused) {
        m_job_start_time = std::chrono::steady_clock::now() - std::chrono::milliseconds((int)(m_elapsed_seconds * 1000));
    } else if (m_job_paused) {
        m_job_start_time = std::chrono::steady_clock::now() - std::chrono::milliseconds((int)(m_elapsed_seconds * 1000));
    }
    m_job_running = true;
    m_job_paused = false;
}

void CncController::PauseJob() {
    SendRealtimeCmd('!'); // Feed Hold
    m_job_running = false;
    m_job_paused = true;
}

void CncController::ResumeJob() {
    SendRealtimeCmd('~'); // Cycle Start
    std::lock_guard<std::mutex> lock(m_mutex);
    m_job_start_time = std::chrono::steady_clock::now() - std::chrono::milliseconds((int)(m_elapsed_seconds * 1000));
    m_job_running = true;
    m_job_paused = false;
}

void CncController::StopJob() {
    m_job_running = false;
    m_job_paused = false;
    m_stream_error = false;
    SoftReset();
}

double CncController::GetElapsedSeconds() const {
    return m_elapsed_seconds;
}

double CncController::GetEstimatedRemainingSeconds() const {
    if (m_sent_lines_count == 0 || m_queue.empty()) return 0;
    double time_per_line = m_elapsed_seconds / m_sent_lines_count;
    int remaining_lines = m_queue.size() - m_sent_lines_count;
    return time_per_line * remaining_lines;
}

GrblState CncController::GetState() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_state;
}

std::vector<GCodeCommand> CncController::GetQueue() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_queue;
}

std::vector<std::string> CncController::GetLogs() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_logs;
}

void CncController::ClearLogs() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_logs.clear();
}

int CncController::GetRxBufferFill() const {
    return m_buffer_fill;
}

int CncController::GetSentLines() const {
    return m_sent_lines_count;
}

void CncController::ParseStatusReport(const std::string& line) {
    if (line.empty() || line[0] != '<') return;
    
    std::lock_guard<std::mutex> lock(m_mutex);
    
    size_t pipe1 = line.find('|');
    if (pipe1 != std::string::npos) {
        m_state.status = line.substr(1, pipe1 - 1);
        
        size_t wco_pos = line.find("WCO:");
        if (wco_pos != std::string::npos) {
            sscanf(line.c_str() + wco_pos + 4, "%f,%f,%f", &m_state.wco[0], &m_state.wco[1], &m_state.wco[2]);
        }

        size_t mpos_pos = line.find("MPos:");
        size_t wpos_pos = line.find("WPos:");
        
        if (mpos_pos != std::string::npos) {
            sscanf(line.c_str() + mpos_pos + 5, "%f,%f,%f", &m_state.mpos[0], &m_state.mpos[1], &m_state.mpos[2]);
            m_state.wpos[0] = m_state.mpos[0] - m_state.wco[0];
            m_state.wpos[1] = m_state.mpos[1] - m_state.wco[1];
            m_state.wpos[2] = m_state.mpos[2] - m_state.wco[2];
        } else if (wpos_pos != std::string::npos) {
            sscanf(line.c_str() + wpos_pos + 5, "%f,%f,%f", &m_state.wpos[0], &m_state.wpos[1], &m_state.wpos[2]);
            m_state.mpos[0] = m_state.wpos[0] + m_state.wco[0];
            m_state.mpos[1] = m_state.wpos[1] + m_state.wco[1];
            m_state.mpos[2] = m_state.wpos[2] + m_state.wco[2];
        } else if (wco_pos != std::string::npos) {
            m_state.wpos[0] = m_state.mpos[0] - m_state.wco[0];
            m_state.wpos[1] = m_state.mpos[1] - m_state.wco[1];
            m_state.wpos[2] = m_state.mpos[2] - m_state.wco[2];
        }
        
        size_t fs_pos = line.find("FS:");
        if (fs_pos != std::string::npos) {
            sscanf(line.c_str() + fs_pos + 3, "%d,%d", &m_state.feed_rate, &m_state.spindle_speed);
        } else {
            size_t f_pos = line.find("F:");
            if (f_pos != std::string::npos) {
                sscanf(line.c_str() + f_pos + 2, "%d", &m_state.feed_rate);
            }
        }
    }
}

void CncController::IoThread() {
    auto last_status_request = std::chrono::steady_clock::now();
    std::string read_buffer = "";
    
    while (m_run_io_thread) {
        if (!m_connected) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        // 1. Request status at 5Hz
        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_status_request).count() > 200) {
            SendRealtimeCmd('?');
            last_status_request = now;
            
            if (m_job_running) {
                m_elapsed_seconds = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_job_start_time).count() / 1000.0;
            }
        }
        
        // 2. Read from Serial
        try {
            std::string chunk;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_serial.isOpen() && m_serial.available() > 0) {
                    chunk = m_serial.read(m_serial.available());
                }
            }
            if (!chunk.empty()) {
                read_buffer += chunk;
                
                // Process lines
                size_t pos = 0;
                while ((pos = read_buffer.find('\n')) != std::string::npos) {
                    std::string line = read_buffer.substr(0, pos);
                    if (!line.empty() && line.back() == '\r') {
                        line.pop_back();
                    }
                    read_buffer.erase(0, pos + 1);
                    
                    if (line.empty()) continue;
                    
                    if (line[0] == '<') {
                        ParseStatusReport(line);
                    } else if (line == "ok" || line.rfind("error:", 0) == 0) {
                        const bool is_error = line.rfind("error:", 0) == 0;
                        std::lock_guard<std::mutex> lock(m_mutex);
                        AddLog(line, false);
                        
                        if (!m_sent_commands.empty()) {
                            auto sent = m_sent_commands.front();
                            if (sent.length <= m_buffer_fill) {
                                m_buffer_fill -= sent.length;
                            } else {
                                m_buffer_fill = 0;
                                AddLog("Protocol warning: RX byte counter underflow, reset to 0.", false);
                            }
                            m_sent_commands.erase(m_sent_commands.begin());
                            
                            if (sent.is_job_command && sent.job_line_index < m_queue.size()) {
                                m_queue[sent.job_line_index].state = is_error ? "Error" : "Processed";
                                m_queue[sent.job_line_index].response = line;

                                if (is_error) {
                                    m_job_running = false;
                                    m_job_paused = false;
                                    m_stream_error = true;

                                    uint8_t hold = '!';
                                    if (m_serial.isOpen()) {
                                        m_serial.write(&hold, 1);
                                        AddLog("!", true);
                                    }

                                    AddLog("Stream stopped on GRBL error at queued line " + std::to_string(sent.job_line_index + 1) + ": " + line, false);
                                }
                            } else if (sent.is_blocking_command && is_error) {
                                while (!m_blocking_queue.empty()) m_blocking_queue.pop();
                                AddLog("Blocking command failed: " + line, false);
                            }
                        } else {
                            AddLog("Protocol warning: response without pending command: " + line, false);
                        }
                    } else if (line.rfind("ALARM:", 0) == 0) {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        AddLog(line, false);
                        m_state.status = "Alarm";
                        m_job_running = false;
                        m_job_paused = true;
                        m_stream_error = true;
                    } else {
                        // Check for GRBL reset message
                        if (line.find("Grbl") != std::string::npos || line.find("GRBL") != std::string::npos) {
                            std::lock_guard<std::mutex> lock(m_mutex);
                            m_buffer_fill = 0;
                            m_sent_commands.clear();
                            while (!m_priority_queue.empty()) m_priority_queue.pop();
                            while (!m_blocking_queue.empty()) m_blocking_queue.pop();
                            m_job_running = false;
                            m_job_paused = false;
                            m_stream_error = false;
                        }
                        
                        std::lock_guard<std::mutex> lock(m_mutex);
                        AddLog(line, false);
                    }
                }
            }
            
            // 3. Send G-code if buffer has space
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_serial.isOpen()) {
                    while (true) {
                        if (!m_blocking_queue.empty()) {
                            if (!m_job_running && m_sent_commands.empty() && m_buffer_fill == 0) {
                                std::string cmd_text = m_blocking_queue.front();
                                m_serial.write(cmd_text);
                                m_buffer_fill += cmd_text.length();

                                SentCommand sc;
                                sc.length = (int)cmd_text.length();
                                sc.is_job_command = false;
                                sc.is_blocking_command = true;
                                sc.job_line_index = -1;
                                m_sent_commands.push_back(sc);

                                m_blocking_queue.pop();
                                AddLog(cmd_text.substr(0, cmd_text.length() - 1), true);
                            }
                            break;
                        } else if (!m_sent_commands.empty() && m_sent_commands.front().is_blocking_command) {
                            break;
                        } else if (!m_priority_queue.empty()) {
                            std::string cmd_text = m_priority_queue.front();
                            if (m_buffer_fill + cmd_text.length() <= 127) {
                                m_serial.write(cmd_text);
                                m_buffer_fill += cmd_text.length();
                                SentCommand sc;
                                sc.length = (int)cmd_text.length();
                                sc.is_job_command = false;
                                sc.is_blocking_command = false;
                                sc.job_line_index = -1;
                                m_sent_commands.push_back(sc);
                                m_priority_queue.pop();
                                AddLog(cmd_text.substr(0, cmd_text.length()-1), true);
                            } else {
                                break;
                            }
                        } else if (m_job_running && !m_stream_error && m_current_line < m_queue.size()) {
                            if (m_state.status == "Alarm") {
                                m_job_running = false;
                                m_job_paused = true;
                                m_stream_error = true;
                                AddLog("Auto-paused: Machine is in ALARM state.", false);
                                break;
                            }
                            std::string cmd_text = m_queue[m_current_line].text + "\n";
                            if (m_buffer_fill + cmd_text.length() <= 127) {
                                m_serial.write(cmd_text);
                                m_buffer_fill += cmd_text.length();
                                SentCommand sc;
                                sc.length = (int)cmd_text.length();
                                sc.is_job_command = true;
                                sc.is_blocking_command = false;
                                sc.job_line_index = m_current_line;
                                m_sent_commands.push_back(sc);
                                
                                m_queue[m_current_line].state = "Sent";
                                AddLog(m_queue[m_current_line].text, true);
                                
                                m_current_line++;
                                m_sent_lines_count++;
                            } else {
                                break;
                            }
                        } else {
                            if (m_job_running && m_current_line >= m_queue.size() && m_sent_commands.empty()) {
                                m_job_running = false;
                                AddLog("Job completed.", false);
                            }
                            break;
                        }
                    }
                }
            }
            
        } catch (std::exception& e) {
            m_connected = false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// --- One-click Diagnosis ---

DiagResult CncController::GetDiagResult() {
    std::lock_guard<std::mutex> lock(m_diag_mutex);
    return m_diag_result;
}

void CncController::StartDiagnosis() {
    // Don't start if already running
    {
        std::lock_guard<std::mutex> lock(m_diag_mutex);
        if (m_diag_result.running) return;
    }
    if (m_diag_thread.joinable()) {
        m_diag_thread.join();
    }
    // Initialize
    {
        std::lock_guard<std::mutex> lock(m_diag_mutex);
        m_diag_result = DiagResult();
        m_diag_result.running = true;
        m_diag_result.steps.resize(4);
        m_diag_result.steps[0].label = "\xe6\x89\xab\xe6\x8f\x8f\xe4\xb8\xb2\xe5\x8f\xa3\xe8\xae\xbe\xe5\xa4\x87"; // 鎵�弿涓插彛璁惧�
        m_diag_result.steps[1].label = "\xe6\xa3\x80\xe6\x9f\xa5\xe9\xa9\xb1\xe5\x8a\xa8\xe7\xa8\x8b\xe5\xba\x8f"; // 妫€鏌ラ┍鍔ㄧ▼搴�
        m_diag_result.steps[2].label = "\xe6\xb5\x8b\xe8\xaf\x95\xe7\xab\xaf\xe5\x8f\xa3\xe5\x8d\xa0\xe7\x94\xa8"; // 娴嬭瘯绔�彛鍗犵敤
        m_diag_result.steps[3].label = "\xe9\x80\x9a\xe4\xbf\xa1\xe6\x8f\xa1\xe6\x89\x8b\xe6\xb5\x8b\xe8\xaf\x95"; // 閫氫俊鎻℃墜娴嬭瘯
    }
    m_diag_thread = std::thread(&CncController::DiagThread, this);
}

static bool IsGarbled(const std::string& data) {
    if (data.empty()) return false;
    int bad = 0;
    for (unsigned char c : data) {
        if (c != '\n' && c != '\r' && (c < 0x20 || c > 0x7E)) {
            bad++;
        }
    }
    return ((double)bad / data.size()) > 0.3;
}

static bool IsCncChip(const std::string& hw_id) {
    // Check for common CNC USB-to-serial chip VID/PID
    // CH340: VID_1A86  CP2102: VID_10C4  FTDI: VID_0403  Arduino: VID_2341
    return hw_id.find("1A86") != std::string::npos ||
           hw_id.find("10C4") != std::string::npos ||
           hw_id.find("0403") != std::string::npos ||
           hw_id.find("2341") != std::string::npos;
}

static std::string ChipName(const std::string& hw_id) {
    if (hw_id.find("1A86") != std::string::npos) return "CH340";
    if (hw_id.find("10C4") != std::string::npos) return "CP2102";
    if (hw_id.find("0403") != std::string::npos) return "FTDI";
    if (hw_id.find("2341") != std::string::npos) return "Arduino";
    return "Unknown";
}

void CncController::DiagThread() {
    auto setStep = [this](int idx, DiagStep::Status s, const std::string& detail, const std::string& sub = "") {
        std::lock_guard<std::mutex> lock(m_diag_mutex);
        m_diag_result.steps[idx].status = s;
        m_diag_result.steps[idx].detail = detail;
        if (!sub.empty()) m_diag_result.steps[idx].sub_info = sub;
    };
    auto finish = [this](bool ok, const std::string& summary, const std::string& port = "", int baud = 0) {
        std::lock_guard<std::mutex> lock(m_diag_mutex);
        m_diag_result.running = false;
        m_diag_result.finished = true;
        m_diag_result.success = ok;
        m_diag_result.summary = summary;
        m_diag_result.found_port = port;
        m_diag_result.found_baud = baud;
    };

    // ---- Step 1: Scan ports ----
    setStep(0, DiagStep::Running, "\xe6\xad\xa3\xe5\x9c\xa8\xe6\x89\xab\xe6\x8f\x8f..."); // 姝ｅ湪鎵弿...
    std::this_thread::sleep_for(std::chrono::milliseconds(300));

    auto raw_ports = serial::list_ports();
    std::vector<serial::PortInfo> all_ports;
    for (auto& p : raw_ports) {
        if (p.port.find("Bluetooth") != std::string::npos ||
            p.port.find("debug-console") != std::string::npos ||
            p.port.find("wlan-debug") != std::string::npos) {
            continue;
        }
        all_ports.push_back(p);
    }
    
    if (all_ports.empty()) {
        std::string missing_driver_msg = CheckForMissingDriverDevices();
        if (!missing_driver_msg.empty()) {
            setStep(0, DiagStep::Fail, "\xe5\x8f\x91\xe7\x8e\xb0\xe7\xa1\xac\xe4\xbb\xb6\xef\xbc\x8c\xe7\xbc\xba\xe5\xa4\xb1\xe9\xa9\xb1\xe5\x8a\xa8"); // 发现硬件，缺失驱动
            finish(false, missing_driver_msg);
        } else {
            setStep(0, DiagStep::Fail, "\xe6\x9c\xaa\xe6\x89\xbe\xe5\x88\xb0\xe6\x9c\x89\xe6\x95\x88\xe4\xb8\xb2\xe5\x8f\xa3"); // 未找到有效串口
            finish(false, "\xe6\x9c\xaa\xe6\xa3\x80\xe6\xb5\x8b\xe5\x88\xb0 USB \xe7\xba\xbf\xe8\xbf\x9e\xe6\x8e\xa5\xe3\x80\x82\n\xe8\xaf\xb7\xe6\xa3\x80\xe6\x9f\xa5\xef\xbc\x9a\n1. USB \xe7\xba\xbf\xe6\x98\xaf\xe5\x90\xa6\xe6\x8f\x92\xe7\xb4\xa7\xef\xbc\x9b\n2. \xe6\x9c\xba\xe5\x99\xa8\xe7\x94\xb5\xe6\xba\x90\xe6\x98\xaf\xe5\x90\xa6\xe5\xb7\xb2\xe6\x89\x93\xe5\xbc\x80\xef\xbc\x9b\n3. Mac \xe7\x94\xa8\xe6\x88\xb7\xe5\x8f\xaf\xe8\x83\xbd\xe9\x9c\x80\xe8\xa6\x81\xe5\xae\x89\xe8\xa3\x85 CH340 \xe9\xa9\xb1\xe5\x8a\xa8\xe3\x80\x82"); // 未检测到 USB 线连接。请检查：1. USB 线是否插紧；2. 机器电源是否已打开；3. Mac 用户可能需要安装 CH340 驱动。
        }
        return;
    }

    std::string port_list_str;
    for (auto& p : all_ports) {
        if (!port_list_str.empty()) port_list_str += ", ";
        port_list_str += p.port;
    }
    setStep(0, DiagStep::OK,
        "\xe5\x8f\x91\xe7\x8e\xb0 " + std::to_string(all_ports.size()) + " \xe4\xb8\xaa\xe8\xae\xbe\xe5\xa4\x87", // 鍙戠幇 N 涓��澶�
        port_list_str);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // ---- Step 2: Check drivers (VID/PID whitelist) ----
    setStep(1, DiagStep::Running, "\xe6\xad\xa3\xe5\x9c\xa8\xe6\xa3\x80\xe6\x9f\xa5..."); // 姝ｅ湪妫€鏌�...
    setStep(1, DiagStep::Running, "\xe6\xad\xa3\xe5\x9c\xa8\xe6\xa3\x80\xe6\x9f\xa5..."); // 姝ｅ湪妫€鏌...
    std::this_thread::sleep_for(std::chrono::milliseconds(300));

    // Filter to known CNC chips
    std::vector<serial::PortInfo> cnc_ports;
    for (auto& p : all_ports) {
        if (IsCncChip(p.hardware_id) || 
            p.port.find("usbserial") != std::string::npos ||
            p.port.find("usbmodem") != std::string::npos ||
            p.port.find("ttyUSB") != std::string::npos ||
            p.port.find("ttyACM") != std::string::npos) {
            cnc_ports.push_back(p);
        }
    }

    if (cnc_ports.empty()) {
        // No recognized chips - try all ports as fallback
        setStep(1, DiagStep::OK, 
            "\xe6\x9c\xaa\xe5\x8f\x91\xe7\x8e\xb0\xe5\xb8\xb8\xe8\xa7\x81 CNC \xe8\x8a\xaf\xe7\x89\x87\xef\xbc\x8c\xe5\xb0\x86\xe6\xb5\x8b\xe8\xaf\x95\xe6\x89\x80\xe6\x9c\x89\xe7\xab\xaf\xe5\x8f\xa3", // 未发现常见 CNC 芯片，将测试所有端口
            "");
        cnc_ports = all_ports;
    } else {
        std::string chip_info = cnc_ports[0].port + " - " + ChipName(cnc_ports[0].hardware_id);
        setStep(1, DiagStep::OK,
            ChipName(cnc_ports[0].hardware_id) + " \xe9\xa9\xb1\xe5\x8a\xa8\xe6\xad\xa3\xe5\xb8\xb8", // 椹卞姩姝ｅ父
            chip_info);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // ---- Step 3 & 4: Try each candidate port ----
    for (auto& candidate : cnc_ports) {
        // Step 3: Test port availability
        setStep(2, DiagStep::Running, "\xe6\xad\xa3\xe5\x9c\xa8\xe6\xb5\x8b\xe8\xaf\x95 " + candidate.port + "..."); // 姝ｅ湪娴嬭瘯 COMx...

        serial::Serial test_serial;
        try {
            test_serial.setPort(candidate.port);
            test_serial.setBaudrate(115200);
            serial::Timeout to = serial::Timeout::simpleTimeout(100);
            test_serial.setTimeout(to);
            test_serial.open();
        } catch (std::exception&) {
            setStep(2, DiagStep::Fail, 
                candidate.port + " \xe8\xa2\xab\xe5\x8d\xa0\xe7\x94\xa8"); // 琚崰鐢
            finish(false, 
                "\xe7\xab\xaf\xe5\x8f\xa3 " + candidate.port + " \xe6\xad\xa3\xe5\x9c\xa8\xe8\xa2\xab\xe5\x85\xb6\xe4\xbb\x96\xe8\xbd\xaf\xe4\xbb\xb6\xe5\x8d\xa0\xe7\x94\xa8\xe3\x80\x82\n\xe8\xaf\xb7\xe5\x85\xb3\xe9\x97\xad Candle\xe3\x80\x81LaserGRBL \xe7\xad\x89\xe8\xbd\xaf\xe4\xbb\xb6\xe5\x90\x8e\xe9\x87\x8d\xe8\xaf\x95\xe3\x80\x82"); // 绔彛 COMx 姝ｅ湪琚叾浠栬蒋浠跺崰鐢ㄣ€
            return;
        }

        if (!test_serial.isOpen()) {
            setStep(2, DiagStep::Fail, candidate.port + " \xe6\x97\xa0\xe6\xb3\x95\xe6\x89\x93\xe5\xbc\x80"); // 鏃犳硶鎵撳紑
            finish(false, "\xe6\x97\xa0\xe6\xb3\x95\xe6\x89\x93\xe5\xbc\x80\xe7\xab\xaf\xe5\x8f\xa3 " + candidate.port); // 鏃犳硶鎵撳紑绔彛
            return;
        }

        setStep(2, DiagStep::OK, "\xe7\xab\xaf\xe5\x8f\xa3\xe7\xa9\xba\xe9\x97\xb2"); // 绔彛绌洪棽
        std::this_thread::sleep_for(std::chrono::milliseconds(200));

        // Step 4: Communication handshake
        int bauds[] = { 115200, 9600 };
        for (int baud : bauds) {
            setStep(3, DiagStep::Running,
                "\xe6\xb3\xa2\xe7\x89\xb9\xe7\x8e\x87 " + std::to_string(baud) + " \xe6\xad\xa3\xe5\x9c\xa8\xe7\xad\x89\xe5\xbe\x85\xe5\x93\x8d\xe5\xba\x94..."); // 娉㈢壒鐜 N 姝ｅ湪绛夊緟鍝嶅簲...

            test_serial.setBaudrate(baud);
            test_serial.flushInput();
            test_serial.flushOutput();

            // Hardware reset for Arduino-based boards
            test_serial.setDTR(true);
            test_serial.setRTS(true);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            test_serial.setDTR(false);
            test_serial.setRTS(false);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));

            // Soft reset (Ctrl+X)
            uint8_t reset_cmd = 0x18;
            test_serial.write(&reset_cmd, 1);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));

            // Send wake-up
            test_serial.write("\r\n\r\n");

            // Wait up to 1500ms, checking every 50ms
            auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
            std::string accumulated;
            bool got_grbl = false;

            while (std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                try {
                    size_t avail = test_serial.available();
                    if (avail > 0) {
                        accumulated += test_serial.read(avail);
                    }
                } catch (...) { break; }

                // Check for Grbl welcome message
                if (accumulated.find("Grbl") != std::string::npos ||
                    accumulated.find("GRBL") != std::string::npos) {
                    got_grbl = true;
                    break;
                }
            }

            // If no welcome message, send ? probe
            if (!got_grbl && !accumulated.empty() && !IsGarbled(accumulated)) {
                // Got some valid ASCII but not Grbl welcome - try ?
                try {
                    test_serial.write("?");
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    size_t avail = test_serial.available();
                    if (avail > 0) accumulated += test_serial.read(avail);
                } catch (...) {}
            } else if (!got_grbl && accumulated.empty()) {
                // No data at all, try ? as last resort
                try {
                    test_serial.write("?");
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    size_t avail = test_serial.available();
                    if (avail > 0) accumulated += test_serial.read(avail);
                } catch (...) {}
            }

            // Evaluate result
            if (got_grbl || accumulated.find("<") != std::string::npos ||
                accumulated.find("ok") != std::string::npos) {
                // Extract Grbl version if present
                std::string ver = "GRBL";
                auto pos = accumulated.find("Grbl ");
                if (pos != std::string::npos) {
                    auto end = accumulated.find('\n', pos);
                    if (end == std::string::npos) end = accumulated.size();
                    ver = accumulated.substr(pos, std::min((size_t)20, end - pos));
                }

                test_serial.close();
                setStep(3, DiagStep::OK,
                    ver + "  " + std::to_string(baud));
                finish(true,
                    "\xe8\xaf\x8a\xe6\x96\xad\xe5\xae\x8c\xe6\x88\x90\xef\xbc\x9a\xe4\xb8\x80\xe5\x88\x87\xe6\xad\xa3\xe5\xb8\xb8\xef\xbc\x8c\xe5\x8f\xaf\xe4\xbb\xa5\xe8\xbf\x9e\xe6\x8e\xa5\xe3\x80\x82", // 璇婃柇瀹屾垚锛氫竴鍒囨甯革紝鍙互杩炴帴銆
                    candidate.port, baud);
                return;
            }

            if (IsGarbled(accumulated)) {
                // Wrong baud rate, try next
                continue;
            }

            if (accumulated.empty()) {
                // No response at this baud, try next
                continue;
            }
        }

        // All baud rates failed for this port
        test_serial.close();
    }

    // All ports exhausted
    setStep(3, DiagStep::Fail, "\xe4\xb8\xbb\xe6\x9d\xbf\xe6\x8b\x92\xe7\xbb\x9d\xe6\xb2\x9f\xe9\x80\x9a"); // 主板拒绝沟通
    finish(false,
        "\xe5\xb7\xb2\xe6\x89\x93\xe5\xbc\x80\xe7\xab\xaf\xe5\x8f\xa3\xef\xbc\x8c\xe4\xbd\x86\xe5\xae\x8c\xe6\x95\xb4\xe5\x94\xa4\xe9\x86\x92\xe5\x90\x8e\xe6\x9c\xba\xe5\x99\xa8\xe4\xbe\x9d\xe7\x84\xb6\xe6\x97\xa0\xe5\x93\x8d\xe5\xba\x94\xe3\x80\x82\n\xe8\xaf\xb7\xe6\x8e\x92\xe6\x9f\xa5\xef\xbc\x9a\n1. \xe6\x82\xa8\xe7\x9a\x84 USB \xe7\xba\xbf\xe5\x8f\xaf\xe8\x83\xbd\xe5\x86\x85\xe9\x83\xa8\xe6\x96\xad\xe7\xba\xbf\xe6\x88\x96\xe4\xbb\x85\xe8\x83\xbd\xe5\x85\x85\xe7\x94\xb5\xef\xbc\x9b\n2. \xe9\x9b\x95\xe5\x88\xbb\xe6\x9c\xba\xe4\xb8\xbb\xe6\x9d\xbf\xe7\x9a\x84\xe5\x9b\xba\xe4\xbb\xb6\xe5\xb7\xb2\xe8\xa2\xab\xe6\x93\xa6\xe9\x99\xa4\xe6\x88\x96\xe4\xb8\xbb\xe6\x9d\xbf\xe5\xb7\xb2\xe6\x8d\x9f\xe5\x9d\x8f\xe3\x80\x82"); // 已打开端口，但完整唤醒后机器依然无响应。请排查：1. 您的 USB 线可能内部断线或仅能充电；2. 雕刻机主板的固件已被擦除或主板已损坏。
}

#ifdef _WIN32
#include <windows.h>
#include <setupapi.h>

std::string CncController::CheckForMissingDriverDevices() {
    std::string result = "";
    HDEVINFO hDevInfo = SetupDiGetClassDevsA(NULL, "USB", NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (hDevInfo == INVALID_HANDLE_VALUE) {
        return result;
    }

    SP_DEVINFO_DATA deviceInfoData;
    deviceInfoData.cbSize = sizeof(SP_DEVINFO_DATA);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(hDevInfo, i, &deviceInfoData); i++) {
        char hwid[1024];
        if (SetupDiGetDeviceRegistryPropertyA(hDevInfo, &deviceInfoData, SPDRP_HARDWAREID, NULL, (PBYTE)hwid, sizeof(hwid), NULL)) {
            std::string hwid_str(hwid);
            for (auto& c : hwid_str) c = toupper(c);
            
            std::string device_name = "";
            if (hwid_str.find("VID_1A86&PID_7523") != std::string::npos) device_name = "CH340";
            else if (hwid_str.find("VID_1A86&PID_5523") != std::string::npos) device_name = "CH341";
            else if (hwid_str.find("VID_10C4&PID_EA60") != std::string::npos) device_name = "CP2102";
            else if (hwid_str.find("VID_0403&PID_6001") != std::string::npos) device_name = "FT232";
            else if (hwid_str.find("VID_2341&PID_0043") != std::string::npos) device_name = "Arduino Uno";
            else if (hwid_str.find("VID_2341&PID_0042") != std::string::npos) device_name = "Arduino Mega";
            
            if (!device_name.empty()) {
                char driver[256];
                if (!SetupDiGetDeviceRegistryPropertyA(hDevInfo, &deviceInfoData, SPDRP_DRIVER, NULL, (PBYTE)driver, sizeof(driver), NULL)) {
                    result = "\xe8\xaf\x8a\xe6\x96\xad\xe5\x87\xba\xe7\x89\xa9\xe7\x90\x86\xe7\xa1\xac\xe4\xbb\xb6\xe5\xb7\xb2\xe8\xbf\x9e\xe6\x8e\xa5 (" + device_name + ")\xef\xbc\x8c\xe4\xbd\x86\xe6\x93\x8d\xe4\xbd\x9c\xe7\xb3\xbb\xe7\xbb\x9f\xe6\x9c\xaa\xe5\xae\x89\xe8\xa3\x85\xe7\x9b\xb8\xe5\xba\x94\xe7\x9a\x84\xe9\xa9\xb1\xe5\x8a\xa8\xe7\xa8\x8b\xe5\xba\x8f\xe3\x80\x82"; // 诊断出物理硬件已连接 (X)，但操作系统未安装相应的驱动程序。
                    break;
                }
            }
        }
    }
    SetupDiDestroyDeviceInfoList(hDevInfo);
    return result;
}
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>

std::string CncController::CheckForMissingDriverDevices() {
    std::string result = "";
    CFMutableDictionaryRef matchingDict = IOServiceMatching(kIOUSBDeviceClassName);
    if (!matchingDict) return result;

    io_iterator_t iter;
    kern_return_t kr = IOServiceGetMatchingServices(kIOMasterPortDefault, matchingDict, &iter);
    if (kr != KERN_SUCCESS) return result;

    io_service_t device;
    while ((device = IOIteratorNext(iter))) {
        CFNumberRef vendorIdNum = (CFNumberRef)IORegistryEntrySearchCFProperty(device, kIOServicePlane, CFSTR(kUSBVendorID), kCFAllocatorDefault, kIORegistryIterateRecursively);
        CFNumberRef productIdNum = (CFNumberRef)IORegistryEntrySearchCFProperty(device, kIOServicePlane, CFSTR(kUSBProductID), kCFAllocatorDefault, kIORegistryIterateRecursively);

        if (vendorIdNum && productIdNum) {
            SInt32 vendorId, productId;
            CFNumberGetValue(vendorIdNum, kCFNumberSInt32Type, &vendorId);
            CFNumberGetValue(productIdNum, kCFNumberSInt32Type, &productId);

            std::string device_name = "";
            if (vendorId == 0x1A86 && productId == 0x7523) device_name = "CH340";
            else if (vendorId == 0x1A86 && productId == 0x5523) device_name = "CH341";
            else if (vendorId == 0x10C4 && productId == 0xEA60) device_name = "CP2102";
            else if (vendorId == 0x0403 && productId == 0x6001) device_name = "FT232";
            else if (vendorId == 0x2341 && productId == 0x0043) device_name = "Arduino Uno";
            else if (vendorId == 0x2341 && productId == 0x0042) device_name = "Arduino Mega";

            if (!device_name.empty()) {
                result = "\xe8\xaf\x8a\xe6\x96\xad\xe5\x87\xba\xe7\x89\xa9\xe7\x90\x86\xe7\xa1\xac\xe4\xbb\xb6\xe5\xb7\xb2\xe8\xbf\x9e\xe6\x8e\xa5 (" + device_name + ")\xef\xbc\x8c\xe4\xbd\x86 macOS \xe6\x9c\xaa\xe8\x83\xbd\xe7\x94\x9f\xe6\x88\x90\xe4\xb8\xb2\xe5\x8f\xa3\xe3\x80\x82\xe8\xbf\x99\xe9\x80\x9a\xe5\xb8\xb8\xe6\x98\xaf\xe5\x9b\xa0\xe4\xb8\xba macOS \xe7\x89\x88\xe6\x9c\xac\xe8\xbf\x87\xe6\x97\xa7\xe7\xbc\xba\xe5\xa4\xb1\xe9\xa9\xb1\xe5\x8a\xa8\xef\xbc\x8c\xe6\x88\x96\xe8\x80\x85\xe7\xac\xac\xe4\xb8\x89\xe6\x96\xb9\xe6\x97\xa7\xe7\x89\x88\xe9\xa9\xb1\xe5\x8a\xa8\xe5\x86\xb2\xe7\xaa\x81\xe5\xaf\xbc\xe8\x87\xb4\xe3\x80\x82";
                
                CFRelease(vendorIdNum);
                CFRelease(productIdNum);
                IOObjectRelease(device);
                break;
            }
            CFRelease(vendorIdNum);
            CFRelease(productIdNum);
        }
        IOObjectRelease(device);
    }
    IOObjectRelease(iter);
    return result;
}
#else
std::string CncController::CheckForMissingDriverDevices() {
    return "";
}
#endif
