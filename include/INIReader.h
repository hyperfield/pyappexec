#ifndef INIREADER_H
#define INIREADER_H

#include <filesystem>
#include <map>
#include <string>
#include <vector>


class INIReader
{
public:
    explicit INIReader(const std::filesystem::path& filename);

    int ParseError() const;
    std::string Get(const std::string& section, const std::string& name, const std::string& default_value) const;
    std::vector<std::string> Keys(const std::string& section) const;

private:
    int error_{0};
    std::map<std::string, std::map<std::string, std::string>> values_;
};

#endif
