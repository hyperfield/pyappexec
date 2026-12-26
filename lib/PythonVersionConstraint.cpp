#include "PythonVersionConstraint.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>

namespace {

std::string_view trim(std::string_view text)
{
    constexpr auto whitespace = " \t\r\n";
    const auto first = text.find_first_not_of(whitespace);
    return first == text.npos ? std::string_view{} : text.substr(first, text.find_last_not_of(whitespace) - first + 1);
}

struct Release {
    std::array<std::uint64_t, 3> parts{};
    unsigned count = 0;

    // The end of 3.12 is 3.13.0, while the end of 3.12.4 is 3.12.5.
    auto pastEnd() const
    {
        auto end = parts;
        ++end[count - 1];
        return end;
    }
};

std::optional<Release> readRelease(std::string_view text)
{
    Release release;
    while (!text.empty() && release.count < release.parts.size()) {
        unsigned value = 0;
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, value);
        if (result.ec != std::errc{}) {
            return std::nullopt;
        }
        release.parts[release.count++] = value;
        if (result.ptr == end) {
            return release;
        }
        if (*result.ptr != '.') {
            return std::nullopt;
        }
        text.remove_prefix(result.ptr - text.data() + 1);
    }
    return std::nullopt;
}

} // namespace

PythonVersionConstraint PythonVersionConstraint::minimum(const std::string& version)
{
    const auto release = readRelease(trim(version));
    if (!release) {
        throw std::runtime_error("Invalid python_min_ver: " + version);
    }
    PythonVersionConstraint constraint;
    constraint.description_ = ">=" + version;
    constraint.lower_ = release->parts;
    return constraint;
}

PythonVersionConstraint PythonVersionConstraint::parse(const std::string& expression)
{
    PythonVersionConstraint constraint;
    constraint.description_ = expression;
    auto release = [&](std::string_view text) {
        const auto parsed = readRelease(trim(text));
        if (!parsed || parsed->count < 2) {
            throw std::runtime_error("Invalid python_version: " + expression +
                                     ". Use 3.11.9, 3.10-3.12 or >=3.10,<3.13.");
        }
        return *parsed;
    };

    auto remaining = trim(expression);
    const auto dash = remaining.find('-');
    if (dash != remaining.npos) {
        constraint.lower_ = release(remaining.substr(0, dash)).parts;
        constraint.upper_ = release(remaining.substr(dash + 1)).pastEnd();
    } else if (!remaining.starts_with('>') && !remaining.starts_with('<')) {
        if (remaining.starts_with("==")) {
            remaining.remove_prefix(2);
        }
        const auto exact = release(remaining);
        constraint.lower_ = exact.parts;
        constraint.upper_ = exact.pastEnd();
    } else {
        // Intersect each comparison using a half-open interval.
        for (;;) {
            const auto comma = remaining.find(',');
            const auto clause = trim(remaining.substr(0, comma));
            const auto op = clause.substr(0, clause.find_first_not_of("<>="));
            const auto bound = release(clause.substr(op.size()));
            if (op == ">=" || op == ">") {
                constraint.lower_ = std::max(constraint.lower_, op == ">" ? bound.pastEnd() : bound.parts);
            } else if (op == "<=" || op == "<") {
                const auto end = op == "<" ? bound.parts : bound.pastEnd();
                if (!constraint.upper_ || end < *constraint.upper_) {
                    constraint.upper_ = end;
                }
            } else {
                throw std::runtime_error("Invalid python_version comparison: " + expression);
            }
            if (comma == remaining.npos) {
                break;
            }
            remaining.remove_prefix(comma + 1);
        }
    }
    if (constraint.upper_ && constraint.lower_ >= *constraint.upper_) {
        throw std::runtime_error("Empty python_version range: " + expression);
    }
    return constraint;
}

void PythonVersionConstraint::intersect(const PythonVersionConstraint& other)
{
    lower_ = std::max(lower_, other.lower_);
    if (other.upper_ && (!upper_ || *other.upper_ < *upper_)) {
        upper_ = other.upper_;
    }
    if (upper_ && lower_ >= *upper_) {
        throw std::runtime_error("Python constraint " + description_ +
                                 " conflicts with pyproject.toml requires-python " + other.description_ + ".");
    }
    description_ += " and " + other.description_;
}

bool PythonVersionConstraint::matches(std::string_view version) const
{
    const auto release = readRelease(version);
    return release && release->parts >= lower_ && (!upper_ || release->parts < *upper_);
}
