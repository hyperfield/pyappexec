#include "PythonProject.hpp"
#include "AppPaths.hpp"
#include "SpecConfig.hpp"

#include <toml++/toml.hpp>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>

namespace {

bool dottedName(const std::string& value)
{
    if (value.empty() || value.front() == '.' || value.back() == '.' || value.find("..") != value.npos) {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '.' || c >= 128;
    });
}

bool scriptName(const std::string& value)
{
    return !value.empty() && std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '-' || c == '.' || c >= 128;
    });
}

bool callable(const std::string& value)
{
    const auto colon = value.find(':');
    return colon != value.npos && dottedName(value.substr(0, colon)) && dottedName(value.substr(colon + 1));
}

} // namespace

PythonProject PythonProject::load(const std::filesystem::path& manifest)
{
    std::ifstream input(manifest, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Cannot read " + AppPaths::toUtf8(manifest));
    }
    toml::table data;
    try {
        data = toml::parse(input, AppPaths::toUtf8(manifest));
    } catch (const toml::parse_error& error) {
        throw std::runtime_error("Invalid pyproject.toml: " + std::string(error.what()));
    }
    PythonProject result;
    const auto project = data["project"];
    const auto poetry = data["tool"]["poetry"];
    result.hasMetadata = project.is_table() || data.contains("build-system") || poetry.is_table();
    result.name = project["name"].value_or(poetry["name"].value_or(std::string{}));
    if (const auto constraint = project["requires-python"]; constraint) {
        result.requiresPython = constraint.value_or(std::string{});
        if (result.requiresPython.empty()) {
            throw std::runtime_error("pyproject.toml: project.requires-python needs a version constraint.");
        }
    }
    result.installPackage = data.contains("build-system") || poetry.is_table();
    if (const auto dynamic = project["dynamic"].as_array()) {
        for (const auto& field : *dynamic) {
            if (field.value_or("") == "dependencies") {
                result.installPackage = true;
            }
        }
    }
    if (const auto dependencies = project["dependencies"]; dependencies) {
        if (!dependencies.is_array()) {
            throw std::runtime_error("pyproject.toml: project.dependencies must be an array of strings.");
        }
        for (const auto& item : *dependencies.as_array()) {
            const auto value = item.value<std::string>();
            if (!value || value->empty() || value->starts_with('-')) {
                throw std::runtime_error("Invalid project.dependencies item in pyproject.toml.");
            }
            result.dependencies.push_back(*value);
        }
    }
    const auto addScripts = [&](auto scripts) {
        if (!scripts) {
            return;
        }
        if (!scripts.is_table()) {
            throw std::runtime_error("pyproject.toml: expected a table of script names and callables.");
        }
        for (const auto& [key, value] : *scripts.as_table()) {
            const std::string name(key.str());
            const auto target = value.is_table()
                ? (*value.as_table())["reference"].value_or(std::string{})
                : value.value_or(std::string{});
            if (!scriptName(name) || !callable(target)) {
                throw std::runtime_error("Invalid pyproject.toml script '" + name + "'. Expected package.module:function.");
            }
            result.scripts.try_emplace(name, target);
        }
    };
    addScripts(project["scripts"]);
    addScripts(project["gui-scripts"]);
    if (result.scripts.empty()) {
        addScripts(poetry["scripts"]);
    }
    return result;
}

std::string PythonProject::preferredScript() const
{
    if (scripts.contains(name)) {
        return name;
    }
    return scripts.size() == 1 ? scripts.begin()->first : std::string{};
}

PythonEntry PythonEntry::read(const SpecConfig& config, const std::string& section)
{
    PythonEntry entry{config.get_value(section, "exec_app_path"), config.get_value(section, "exec_module"),
                      config.get_value(section, "exec_entry_point")};
    if (!entry.valid()) {
        throw std::runtime_error("Set exactly one entry point: exec_app_path, exec_module or exec_entry_point "
                                 "(script name or package.module:function).");
    }
    return entry;
}

PythonEntry PythonEntry::fromField(const std::string& text)
{
    if (text.starts_with("-m ")) {
        return {{}, text.substr(3), {}};
    }
    if (text.starts_with("script:")) {
        return {{}, {}, text.substr(7)};
    }
    if (text.find(':') != text.npos && text.find_first_of("/\\") == text.npos) {
        return {{}, {}, text};
    }
    return {text, {}, {}};
}

std::string PythonEntry::field() const
{
    if (!module.empty()) {
        return "-m " + module;
    }
    if (!entryPoint.empty()) {
        return entryPoint.find(':') == entryPoint.npos ? "script:" + entryPoint : entryPoint;
    }
    return path;
}

bool PythonEntry::valid() const
{
    if (!path.empty()) {
        return module.empty() && entryPoint.empty();
    }
    if (!module.empty()) {
        return entryPoint.empty() && dottedName(module);
    }
    return scriptName(entryPoint) || callable(entryPoint);
}
