#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

class SpecConfig;

struct PythonProject {
    std::string name;
    std::string requiresPython;
    std::map<std::string, std::string> scripts;
    std::vector<std::string> dependencies;
    bool installPackage{false};
    bool hasMetadata{false};

    static PythonProject load(const std::filesystem::path& manifest);
    std::string preferredScript() const;
};

// The installer uses one text field for paths, "-m package" and entry points.
struct PythonEntry {
    std::string path;
    std::string module;
    std::string entryPoint;

    static PythonEntry read(const SpecConfig& config, const std::string& section);
    static PythonEntry fromField(const std::string& text);
    std::string field() const;
    bool valid() const;
};
