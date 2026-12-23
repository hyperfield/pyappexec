#include "installer/RuntimeDependencies.hpp"
#include "installer/SettingsModel.hpp"
#include "AppPaths.hpp"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

namespace installer {
namespace {
namespace fs = std::filesystem;

// Read the import tables as data so packaging never loads or executes a DLL.
class PortableExecutable {
public:
    explicit PortableExecutable(const fs::path& path) : path_(path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            invalid();
        }
        bytes_.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        if (file.bad()) {
            invalid();
        }

        const auto dos = read<IMAGE_DOS_HEADER>(0);
        if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0) {
            invalid();
        }
        const auto nt = static_cast<std::size_t>(dos.e_lfanew);
        if (read<DWORD>(nt) != IMAGE_NT_SIGNATURE) {
            invalid();
        }
        const auto header = read<IMAGE_FILE_HEADER>(nt + sizeof(DWORD));
        const auto optional = nt + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER);
        checkRange(optional, header.SizeOfOptionalHeader);
        const auto magic = read<WORD>(optional);
        if (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
            readOptional<IMAGE_OPTIONAL_HEADER64>(optional, header.SizeOfOptionalHeader);
        } else if (magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
            readOptional<IMAGE_OPTIONAL_HEADER32>(optional, header.SizeOfOptionalHeader);
        } else {
            invalid();
        }
        const auto firstSection = optional + header.SizeOfOptionalHeader;
        for (WORD i = 0; i < header.NumberOfSections; ++i) {
            sections_.push_back(read<IMAGE_SECTION_HEADER>(firstSection + i * sizeof(IMAGE_SECTION_HEADER)));
        }
    }

    std::vector<std::string> importedLibraries() const
    {
        std::vector<std::string> libraries;
        if (imports_.VirtualAddress != 0) {
            const auto limit = imports_.Size / sizeof(IMAGE_IMPORT_DESCRIPTOR);
            bool terminated = false;
            for (DWORD i = 0; i < limit; ++i) {
                const auto descriptor = read<IMAGE_IMPORT_DESCRIPTOR>(
                    offset(imports_.VirtualAddress, i * sizeof(IMAGE_IMPORT_DESCRIPTOR), sizeof(IMAGE_IMPORT_DESCRIPTOR)));
                if (descriptor.Name == 0) {
                    terminated = true;
                    break;
                }
                libraries.push_back(libraryName(descriptor.Name));
            }
            if (!terminated) {
                invalid();
            }
        }

        if (delayImports_.VirtualAddress != 0) {
            // PE delay-load descriptors contain eight 32-bit fields.
            struct DelayImport {
                DWORD attributes;
                DWORD name;
                DWORD module;
                DWORD addressTable;
                DWORD nameTable;
                DWORD boundTable;
                DWORD unloadTable;
                DWORD timestamp;
            };
            const auto limit = delayImports_.Size / sizeof(DelayImport);
            bool terminated = false;
            for (DWORD i = 0; i < limit; ++i) {
                const auto descriptor = read<DelayImport>(
                    offset(delayImports_.VirtualAddress, i * sizeof(DelayImport), sizeof(DelayImport)));
                if (descriptor.name == 0) {
                    terminated = true;
                    break;
                }
                std::uint64_t name = descriptor.name;
                if (!(descriptor.attributes & 1)) {
                    if (name < imageBase_) {
                        invalid();
                    }
                    name -= imageBase_;
                }
                if (name > std::numeric_limits<DWORD>::max()) {
                    invalid();
                }
                libraries.push_back(libraryName(static_cast<DWORD>(name)));
            }
            if (!terminated) {
                invalid();
            }
        }
        return libraries;
    }

private:
    [[noreturn]] void invalid() const
    {
        throw std::runtime_error("Unable to inspect Windows dependencies of " + AppPaths::toUtf8(path_));
    }

    void checkRange(std::size_t offset, std::size_t size) const
    {
        if (offset > bytes_.size() || size > bytes_.size() - offset) {
            invalid();
        }
    }

    template<typename Header>
    Header read(std::size_t position) const
    {
        checkRange(position, sizeof(Header));
        Header result{};
        std::memcpy(&result, bytes_.data() + position, sizeof(Header));
        return result;
    }

    template<typename Header>
    void readOptional(std::size_t position, std::size_t size)
    {
        if (size < offsetof(Header, DataDirectory)) {
            invalid();
        }
        Header header{};
        std::memcpy(&header, bytes_.data() + position, std::min(size, sizeof(Header)));
        imageBase_ = header.ImageBase;
        headerSize_ = header.SizeOfHeaders;
        const auto directories = std::min<std::size_t>(
            header.NumberOfRvaAndSizes, (size - offsetof(Header, DataDirectory)) / sizeof(IMAGE_DATA_DIRECTORY));
        if (directories > IMAGE_DIRECTORY_ENTRY_IMPORT) {
            imports_ = header.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        }
        if (directories > IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT) {
            delayImports_ = header.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
        }
    }

    std::size_t offset(DWORD base, std::size_t displacement, std::size_t size) const
    {
        const std::uint64_t rva = static_cast<std::uint64_t>(base) + displacement;
        if (rva > std::numeric_limits<DWORD>::max()) {
            invalid();
        }
        if (rva < headerSize_ && size <= headerSize_ - rva) {
            const auto position = static_cast<std::size_t>(rva);
            checkRange(position, size);
            return position;
        }
        for (const auto& section : sections_) {
            if (rva >= section.VirtualAddress) {
                const auto delta = rva - section.VirtualAddress;
                if (delta < section.SizeOfRawData && size <= section.SizeOfRawData - delta) {
                    const auto position = static_cast<std::size_t>(section.PointerToRawData + delta);
                    checkRange(position, size);
                    return position;
                }
            }
        }
        invalid();
    }

    std::string libraryName(DWORD rva) const
    {
        const auto start = offset(rva, 0, 1);
        const auto remaining = bytes_.size() - start;
        const auto limit = std::min<std::size_t>(remaining, 256);
        const auto* first = bytes_.data() + start;
        const auto* last = std::find(first, first + limit, '\0');
        if (last == first + limit) {
            invalid();
        }
        std::string name = lowerAscii(std::string(first, last));
        if (!AppPaths::safeFilename(name)) {
            invalid();
        }
        return name;
    }

    fs::path path_;
    std::vector<char> bytes_;
    std::vector<IMAGE_SECTION_HEADER> sections_;
    std::uint64_t imageBase_{0};
    DWORD headerSize_{0};
    IMAGE_DATA_DIRECTORY imports_{};
    IMAGE_DATA_DIRECTORY delayImports_{};
};

} // namespace

std::vector<std::filesystem::path> windowsRuntimeDependencies(const std::filesystem::path& launcher)
{
    std::map<std::string, fs::path> localLibraries;
    for (const auto& entry : fs::directory_iterator(launcher.parent_path())) {
        const auto name = lowerAscii(AppPaths::toUtf8(entry.path().filename()));
        if (name.ends_with(".dll") && entry.is_regular_file() && !AppPaths::isLink(entry.path())) {
            localLibraries.emplace(name, entry.path());
        }
    }

    std::vector<fs::path> pending{launcher};
    std::set<std::string> visited;
    for (std::size_t i = 0; i < pending.size(); ++i) {
        for (const auto& name : PortableExecutable(pending[i]).importedLibraries()) {
            if (name.starts_with("qt6") || name.starts_with("qt5")) {
                throw std::runtime_error("The launcher depends on Qt. Build the native Windows launcher before installing.");
            }
            if (const auto found = localLibraries.find(name);
                found != localLibraries.end() && visited.insert(name).second) {
                pending.push_back(found->second);
            }
        }
    }
    return {std::next(pending.begin()), pending.end()};
}

} // namespace installer
