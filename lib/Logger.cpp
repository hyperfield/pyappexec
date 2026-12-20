#include "Logger.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <unordered_map>
#include <spdlog/sinks/dist_sink.h>
#include <spdlog/sinks/null_sink.h>
// cppcheck-suppress missingIncludeSystem
#include <spdlog/sinks/rotating_file_sink.h>
// cppcheck-suppress missingIncludeSystem
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

namespace Logger {

void initialize()
{
    if (!spdlog::default_logger()) {
        configure(true, spdlog::level::info, std::string{});
    }
}

void configure(bool enableConsole, spdlog::level::level_enum level,
               const std::string& filePath, bool forceConsole)
{
    auto distSink = std::make_shared<spdlog::sinks::dist_sink_mt>();

    const auto consoleLevel = forceConsole ? std::min(level, spdlog::level::info) : level;
    if (enableConsole || forceConsole) {
        auto sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
        // For GUI/console output we don’t need the log level prefix.
        sink->set_pattern("[%H:%M:%S] %v");
        sink->set_level(consoleLevel);
        distSink->add_sink(sink);
    }

    if (!filePath.empty()) {
        try {
            std::filesystem::path dir = std::filesystem::path(filePath).parent_path();
            if (!dir.empty()) {
                std::filesystem::create_directories(dir);
            }
            auto fileSink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                filePath, 5 * 1024 * 1024, 3);
            fileSink->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
            fileSink->set_level(level);
            distSink->add_sink(fileSink);
        } catch (const std::exception& error) {
            std::cerr << "Unable to open PyAppExec log file: " << error.what() << '\n';
        }
    }

    if (distSink->sinks().empty()) {
        distSink->add_sink(std::make_shared<spdlog::sinks::null_sink_mt>());
    }

    auto logger = std::make_shared<spdlog::logger>("pyappexec", distSink);
    spdlog::set_default_logger(logger);
    spdlog::set_level(std::min(level, consoleLevel));
    spdlog::flush_on(std::min(level, consoleLevel));
}

spdlog::level::level_enum levelFromString(const std::string& value)
{
    static const std::unordered_map<std::string, spdlog::level::level_enum> kLevelMap = {
        {"trace", spdlog::level::trace},
        {"debug", spdlog::level::debug},
        {"info", spdlog::level::info},
        {"warn", spdlog::level::warn},
        {"warning", spdlog::level::warn},
        {"error", spdlog::level::err},
        {"critical", spdlog::level::critical},
        {"fatal", spdlog::level::critical},
        {"off", spdlog::level::off},
        {"none", spdlog::level::off}
    };

    std::string lowered = value;
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    auto it = kLevelMap.find(lowered);
    return it != kLevelMap.end() ? it->second : spdlog::level::info;
}

} // namespace Logger
