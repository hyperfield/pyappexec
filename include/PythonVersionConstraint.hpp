#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

class PythonVersionConstraint {
public:
    // An empty constraint is used only for discovery without provisioning.
    PythonVersionConstraint() = default;
    static PythonVersionConstraint parse(const std::string& expression);
    static PythonVersionConstraint minimum(const std::string& version);

    void intersect(const PythonVersionConstraint& other);
    bool matches(std::string_view version) const;
    const std::string& description() const { return description_; }

private:
    using Version = std::array<std::uint64_t, 3>;
    Version lower_{};
    std::optional<Version> upper_; // exclusive
    std::string description_;
};
