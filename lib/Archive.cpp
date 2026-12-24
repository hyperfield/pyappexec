#include "Archive.hpp"
#include "AppPaths.hpp"

#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace Archive {
namespace fs = std::filesystem;

namespace {

fs::path relativePath(std::string name)
{
    std::replace(name.begin(), name.end(), '\\', '/');
    fs::path path = AppPaths::fromUtf8(name);
    if (path.is_absolute() || path.has_root_name() || name.find(':') != std::string::npos) {
        throw std::runtime_error("Archive contains an absolute or invalid path: " + name);
    }
    for (const auto& component : path) {
        if (component == "..") {
            throw std::runtime_error("Archive contains a parent-directory path: " + name);
        }
        if (component != "." && !component.empty() && !AppPaths::safeFilename(AppPaths::toUtf8(component))) {
            throw std::runtime_error("Invalid archive filename: " + name);
        }
    }
    return path.lexically_normal();
}

void check(int result, archive* reader)
{
    if (result < ARCHIVE_OK) {
        const char* message = archive_error_string(reader);
        throw std::runtime_error(message ? message : "Unable to read archive.");
    }
}

std::string entryName(archive_entry* entry)
{
    const char* name = archive_entry_pathname_utf8(entry);
    if (!name) {
        name = archive_entry_pathname(entry);
    }
    if (!name || !*name) {
        throw std::runtime_error("Archive entry has no filename.");
    }
    return name;
}

struct Link {
    fs::path path;
    fs::path target;
    bool symbolic;
};

} // namespace

bool supported(const fs::path& file)
{
    auto name = AppPaths::toUtf8(file.filename());
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    for (const char* suffix : {".zip", ".tar", ".tar.gz", ".tgz", ".tar.bz2", ".tbz2",
                                ".tar.xz", ".txz", ".7z", ".rar", ".tar.zst"}) {
        if (name.ends_with(suffix)) {
            return true;
        }
    }
    return false;
}

void extract(const fs::path& file, const fs::path& destinationPath)
{
    const auto destination = AppPaths::filesystemPath(destinationPath);
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(), archive_read_free);
    if (!reader) {
        throw std::runtime_error("Unable to initialize archive reader.");
    }
    archive_read_support_filter_all(reader.get());
    archive_read_support_format_all(reader.get());
#ifdef _WIN32
    const auto archivePath = AppPaths::filesystemPath(file);
    check(archive_read_open_filename_w(reader.get(), archivePath.c_str(), 65536), reader.get());
#else
    check(archive_read_open_filename(reader.get(), file.c_str(), 65536), reader.get());
#endif
    std::vector<Link> links;
    archive_entry* entry = nullptr;
    for (;;) {
        const int next = archive_read_next_header(reader.get(), &entry);
        if (next == ARCHIVE_EOF) {
            break;
        }
        check(next, reader.get());
        const fs::path relative = relativePath(entryName(entry));
        const fs::path path = destination / relative;
        const auto type = archive_entry_filetype(entry);
        if (relative.empty() || relative == ".") {
            if (type != AE_IFDIR) {
                throw std::runtime_error("Invalid archive root entry.");
            }
            continue;
        }
        if (type == AE_IFDIR) {
            fs::create_directories(path);
            continue;
        }
        fs::create_directories(path.parent_path());
        if (fs::exists(path) || AppPaths::isLink(path)) {
            throw std::runtime_error("Duplicate archive file: " + AppPaths::toUtf8(relative));
        }
        if (const char* hardlink = archive_entry_hardlink_utf8(entry)) {
            links.push_back({path, destination / relativePath(hardlink), false});
            continue;
        }
        if (type == AE_IFLNK) {
            const char* target = archive_entry_symlink_utf8(entry);
            if (!target) {
                throw std::runtime_error("Invalid archive symbolic link.");
            }
            fs::path linkTarget = AppPaths::fromUtf8(target);
            if (linkTarget.is_absolute() || linkTarget.has_root_name() ||
                !AppPaths::contains(destination, path.parent_path() / linkTarget)) {
                throw std::runtime_error("Archive symbolic link escapes its destination.");
            }
            links.push_back({path, linkTarget, true});
            continue;
        }
        if (type != AE_IFREG) {
            throw std::runtime_error("Unsupported archive entry: " + AppPaths::toUtf8(relative));
        }
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        if (!output) {
            throw std::runtime_error("Unable to extract " + AppPaths::toUtf8(path));
        }
        std::array<char, 65536> buffer{};
        for (;;) {
            const la_ssize_t size = archive_read_data(reader.get(), buffer.data(), buffer.size());
            if (size == 0) {
                break;
            }
            if (size < 0) {
                check(static_cast<int>(size), reader.get());
            }
            output.write(buffer.data(), static_cast<std::streamsize>(size));
            if (!output) {
                throw std::runtime_error("Unable to write extracted file.");
            }
        }
        output.close();
        if (!output) {
            throw std::runtime_error("Unable to finish extracted file.");
        }
#ifndef _WIN32
        const auto permissions = static_cast<fs::perms>(archive_entry_perm(entry) & 0777);
        fs::permissions(path, permissions);
#endif
    }

    // Defer links until all regular files have been written. No archive file
    // can be written through a symbolic link created by another entry.
    for (const auto& link : links) {
        if (!link.symbolic) {
            if (!fs::is_regular_file(link.target) || AppPaths::isLink(link.target) ||
                fs::exists(link.path) || AppPaths::isLink(link.path)) {
                throw std::runtime_error("Invalid archive hard link.");
            }
            fs::create_hard_link(link.target, link.path);
        }
    }
    for (const auto& link : links) {
        if (link.symbolic) {
            if (fs::exists(link.path) || AppPaths::isLink(link.path) ||
                !AppPaths::contains(destination, link.path.parent_path() / link.target)) {
                throw std::runtime_error("Invalid archive symbolic link.");
            }
            fs::create_symlink(link.target, link.path);
        }
    }
    check(archive_read_close(reader.get()), reader.get());
}

} // namespace Archive
