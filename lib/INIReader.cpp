#include "INIReader.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace {

std::string trim(const std::string& input)
{
    auto begin = std::find_if_not(input.begin(), input.end(), [](unsigned char ch) {
        return std::isspace(ch);
    });
    auto end = std::find_if_not(input.rbegin(), input.rend(), [](unsigned char ch) {
        return std::isspace(ch);
    }).base();

    return begin >= end ? std::string{} : std::string(begin, end);
}

// Full-line comments are handled separately. Preserve punctuation in values,
// including quoted arguments, URL fragments and the exec_env separator.
std::string stripInlineComment(const std::string& value, bool environmentValue)
{
    char quote = '\0';
    bool escaped = false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const char ch = value[i];
        if (escaped) {
            escaped = false;
            continue;
        }
        if (ch == '\\' && quote != '\'') {
            escaped = true;
            continue;
        }
        if (quote) {
            if (ch == quote) {
                quote = '\0';
            }
            continue;
        }
        if (ch == '"' || ch == '\'') {
            quote = ch;
            continue;
        }
        if ((ch == '#' || (ch == ';' && !environmentValue)) &&
            i > 0 && std::isspace(static_cast<unsigned char>(value[i - 1]))) {
            return value.substr(0, i);
        }
    }
    return value;
}

} // namespace

INIReader::INIReader(const std::filesystem::path& filename)
{
    std::ifstream file(filename, std::ios::binary);
    if (!file) {
        error_ = -1;
        return;
    }

    std::string currentSection;
    std::string line;
    int lineNumber = 0;
    while (std::getline(file, line)) {
        ++lineNumber;
        if (lineNumber == 1 && line.starts_with("\xef\xbb\xbf")) {
            line.erase(0, 3);
        }
        line = trim(line);
        if (line.empty() || line.front() == ';' || line.front() == '#') {
            continue;
        }

        if (line.front() == '[') {
            line = trim(stripInlineComment(line, false));
            if (line.size() < 3 || line.back() != ']') {
                error_ = lineNumber;
                return;
            }
            currentSection = trim(line.substr(1, line.size() - 2));
            continue;
        }

        auto equalsPos = line.find('=');
        if (equalsPos == std::string::npos || line.find('\0') != std::string::npos) {
            error_ = lineNumber;
            return;
        }

        std::string key = trim(line.substr(0, equalsPos));
        if (key.empty()) {
            error_ = lineNumber;
            return;
        }
        std::string value = trim(stripInlineComment(line.substr(equalsPos + 1), key == "exec_env"));
        values_[currentSection][key] = value;
    }
    if (file.bad()) {
        error_ = -1;
    }
}

int INIReader::ParseError() const
{
    return error_;
}

std::string INIReader::Get(const std::string& section, const std::string& name,
                          const std::string& default_value) const
{
    auto sectionIt = values_.find(section);
    if (sectionIt == values_.end()) {
        return default_value;
    }
    auto valueIt = sectionIt->second.find(name);
    return valueIt == sectionIt->second.end() ? default_value : valueIt->second;
}

std::vector<std::string> INIReader::Keys(const std::string& section) const
{
    std::vector<std::string> keys;
    auto sectionIt = values_.find(section);
    if (sectionIt != values_.end()) {
        for (const auto& [key, value] : sectionIt->second) {
            keys.push_back(key);
        }
    }
    return keys;
}
