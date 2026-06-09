#pragma once

#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

namespace edge {

class Logger {
public:
    static Logger& Instance();

    void Initialize(const std::filesystem::path& path, bool consoleEnabled);
    void SetDiagnostic(bool enabled);
    void Info(const std::string& message);
    void Error(const std::string& message);
    void Diagnostic(const std::string& message);

private:
    void Write(const char* level, const std::string& message);

    std::mutex mutex_;
    std::ofstream output_;
    bool consoleEnabled_ = false;
    bool diagnosticEnabled_ = false;
};

}  // namespace edge
