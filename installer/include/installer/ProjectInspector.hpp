#ifndef INSTALLER_PROJECTINSPECTOR_HPP
#define INSTALLER_PROJECTINSPECTOR_HPP

#include <string>
#include <vector>

namespace installer {

struct InspectionResult
{
    bool success{false};
    std::string suggestedAppName;
    std::string suggestedExecPath;
    std::string suggestedRequirementsPath;
    std::vector<std::string> notes;
};

class ProjectInspector
{
public:
    InspectionResult inspect(const std::string& projectRoot) const;
};

} // namespace installer

#endif
