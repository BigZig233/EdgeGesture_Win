#include "Logger.h"

#include <Windows.h>

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace edge {

Logger& Logger::Instance() {
    static Logger logger;
    return logger;
}

void Logger::Initialize(const std::filesystem::path& path, bool consoleEnabled) {
    std::lock_guard lock(mutex_);
    consoleEnabled_ = consoleEnabled;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    output_.open(path, std::ios::app);
}

void Logger::SetDiagnostic(bool enabled) {
    std::lock_guard lock(mutex_);
    diagnosticEnabled_ = enabled;
}

void Logger::Info(const std::string& message) {
    Write("INFO", message);
}

void Logger::Error(const std::string& message) {
    Write("ERROR", message);
}

void Logger::Diagnostic(const std::string& message) {
    std::lock_guard lock(mutex_);
    if (!diagnosticEnabled_) return;

    const auto now = std::chrono::system_clock::now();
    const std::time_t nowTime = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    localtime_s(&local, &nowTime);
    std::ostringstream line;
    line << std::put_time(&local, "%Y-%m-%d %H:%M:%S")
         << " [DEBUG] " << message << '\n';
    if (output_) {
        output_ << line.str();
        output_.flush();
    }
    if (consoleEnabled_) std::cout << line.str();
    OutputDebugStringA(line.str().c_str());
}

void Logger::Write(const char* level, const std::string& message) {
    std::lock_guard lock(mutex_);
    const auto now = std::chrono::system_clock::now();
    const std::time_t nowTime = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    localtime_s(&local, &nowTime);
    std::ostringstream line;
    line << std::put_time(&local, "%Y-%m-%d %H:%M:%S")
         << " [" << level << "] " << message << '\n';
    if (output_) {
        output_ << line.str();
        output_.flush();
    }
    if (consoleEnabled_) std::cout << line.str();
    OutputDebugStringA(line.str().c_str());
}

}  // namespace edge
