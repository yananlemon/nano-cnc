#pragma once
#include <string>
#include <vector>
#include <mutex>
#include <thread>
#include <atomic>
#include <queue>
#include <functional>
#include "serial/serial.h"

// One-click diagnosis step result
struct DiagStep {
    enum Status { Pending, Running, OK, Fail };
    Status status = Pending;
    std::string label;     // e.g. "扫描串口设备"
    std::string detail;    // e.g. "发现 1 个设备"
    std::string sub_info;  // e.g. "COM5 - USB-SERIAL CH340"
};

struct DiagResult {
    bool running = false;
    bool finished = false;
    bool success = false;
    std::string summary;         // Final conclusion
    std::string found_port;      // Port that worked
    int found_baud = 0;          // Baud that worked
    std::vector<DiagStep> steps; // 4 steps
};

struct GrblState {
    std::string status = "Disconnected";
    float mpos[3] = {0, 0, 0};
    float wpos[3] = {0, 0, 0};
    float wco[3] = {0, 0, 0};
    int feed_rate = 0;
    int spindle_speed = 0;
};

struct GCodeCommand {
    int id;
    std::string text;
    std::string state; // "Pending", "Sent", "Processed"
    std::string response;
};

struct SentCommand {
    int length;
    bool is_job_command;
    bool is_blocking_command;
    int job_line_index;
};

class CncController {
public:
    CncController();
    ~CncController();

    bool Connect(const std::string& port, int baudrate);
    void Disconnect();
    bool IsConnected() const;

    std::vector<std::string> GetAvailablePorts();
    std::vector<serial::PortInfo> GetAvailablePortsDetailed();

    // One-click diagnosis
    void StartDiagnosis();
    DiagResult GetDiagResult();
    static std::string CheckForMissingDriverDevices();

    // Machine Control
    void SendRealtimeCmd(uint8_t cmd); // ~, !, ?, \x18 (Soft Reset)
    void Jog(float dx, float dy, float dz, int feedrate);
    void Home();
    void Unlock();
    void SoftReset();
    void JogCancel();
    void SetZero(const std::string& axis);

    // G-code stream
    void LoadGCode(const std::string& filepath, bool ignore_empty, bool ignore_comment);
    void StartJob();
    void PauseJob();
    void ResumeJob();
    void StopJob();
    
    // Frame (Bounding box)
    void Frame();
    bool GetBoundingBox(float& min_x, float& max_x, float& min_y, float& max_y) const;

    // State getters for GUI
    GrblState GetState();
    std::vector<GCodeCommand> GetQueue();
    std::vector<std::string> GetLogs();
    void ClearLogs();
    
    int GetRxBufferFill() const;
    int GetSentLines() const;
    
    double GetElapsedSeconds() const;
    double GetEstimatedRemainingSeconds() const;

private:
    void ParseStatusReport(const std::string& line);
    void IoThread();
    void AddLog(const std::string& msg, bool is_tx);
    void QueueBlockingCommand(const std::string& cmd);
    
    // Bounding Box
    bool m_has_bbox = false;
    float m_min_x = 0;
    float m_max_x = 0;
    float m_min_y = 0;
    float m_max_y = 0;

    serial::Serial m_serial;
    std::atomic<bool> m_connected{false};
    std::atomic<bool> m_run_io_thread{true};
    std::thread m_io_thread;

    std::mutex m_mutex;
    GrblState m_state;
    std::vector<std::string> m_logs;
    
    // 128-byte character-counting streaming
    std::vector<GCodeCommand> m_queue;    
    std::queue<std::string> m_priority_queue;
    std::queue<std::string> m_blocking_queue;
    std::vector<SentCommand> m_sent_commands;
    int m_current_line = 0;
    int m_buffer_fill = 0;
    
    int m_sent_lines_count = 0;
    std::chrono::steady_clock::time_point m_job_start_time;
    double m_elapsed_seconds = 0;
    
    bool m_job_running = false;
    bool m_job_paused = false;
    bool m_stream_error = false;

    // Diagnosis
    void DiagThread();
    std::thread m_diag_thread;
    std::mutex m_diag_mutex;
    DiagResult m_diag_result;
};
