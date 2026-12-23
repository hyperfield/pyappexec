#include "Utils.hpp"
#include "AppPaths.hpp"
#include "Sha256.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <glib.h>
#endif

namespace fs = std::filesystem;

#ifdef _WIN32
namespace {
void checkCrypto(NTSTATUS status, const char* operation)
{
    if (status < 0) {
        throw std::runtime_error(std::string(operation) + " failed (status " + std::to_string(status) + ")");
    }
}

std::string hexBytes(const unsigned char* bytes, std::size_t size)
{
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        result += digits[bytes[i] >> 4];
        result += digits[bytes[i] & 15];
    }
    return result;
}
} // namespace

struct Sha256::State {
    BCRYPT_ALG_HANDLE algorithm{nullptr};
    BCRYPT_HASH_HANDLE hash{nullptr};

    ~State()
    {
        if (hash) {
            BCryptDestroyHash(hash);
        }
        if (algorithm) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
        }
    }
};
#else
struct Sha256::State {
    std::unique_ptr<GChecksum, decltype(&g_checksum_free)> hash{
        g_checksum_new(G_CHECKSUM_SHA256), g_checksum_free};
};
#endif

Sha256::Sha256() : state_(std::make_unique<State>())
{
#ifdef _WIN32
    checkCrypto(BCryptOpenAlgorithmProvider(&state_->algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0),
                "Opening the SHA-256 provider");
    checkCrypto(BCryptCreateHash(state_->algorithm, &state_->hash, nullptr, 0, nullptr, 0, 0),
                "Creating a SHA-256 hash");
#endif
}

Sha256::~Sha256() = default;

void Sha256::append(std::string_view data)
{
    if (data.empty()) {
        return;
    }
#ifdef _WIN32
    while (!data.empty()) {
        const auto size = static_cast<ULONG>(std::min<std::size_t>(data.size(), std::numeric_limits<ULONG>::max()));
        auto* bytes = reinterpret_cast<unsigned char*>(const_cast<char*>(data.data()));
        checkCrypto(BCryptHashData(state_->hash, bytes, size, 0), "Updating a SHA-256 hash");
        data.remove_prefix(size);
    }
#else
    g_checksum_update(state_->hash.get(), reinterpret_cast<const guchar*>(data.data()),
                      static_cast<gssize>(data.size()));
#endif
}

std::string Sha256::hexDigest()
{
#ifdef _WIN32
    std::array<unsigned char, 32> bytes{};
    checkCrypto(BCryptFinishHash(state_->hash, bytes.data(), static_cast<ULONG>(bytes.size()), 0),
                "Finalizing a SHA-256 hash");
    return hexBytes(bytes.data(), bytes.size());
#else
    return g_checksum_get_string(state_->hash.get());
#endif
}

fs::path Utils::uniqueSibling(const fs::path& path)
{
    fs::path candidate;
    do {
        candidate = path;
#ifdef _WIN32
        std::array<unsigned char, 16> random{};
        checkCrypto(BCryptGenRandom(nullptr, random.data(), static_cast<ULONG>(random.size()),
                                   BCRYPT_USE_SYSTEM_PREFERRED_RNG), "Generating a temporary filename");
        candidate += ".pyappexec-" + hexBytes(random.data(), random.size());
#else
        gchar* uuid = g_uuid_string_random();
        candidate += std::string(".pyappexec-") + uuid;
        g_free(uuid);
#endif
    } while (fs::exists(candidate) || AppPaths::isLink(candidate));
    return candidate;
}

void Utils::replaceFile(const fs::path& source, const fs::path& destination)
{
#ifdef _WIN32
    if (!MoveFileExW(source.c_str(), destination.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        throw std::system_error(GetLastError(), std::system_category(), "Replacing file");
    }
#else
    fs::rename(source, destination);
#endif
}

void Utils::atomicWrite(const fs::path& path, const std::string& data)
{
    fs::create_directories(path.parent_path());
    const fs::path temporary = uniqueSibling(path);
    try {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close();
        if (!out) {
            throw std::runtime_error("Unable to write " + AppPaths::toUtf8(temporary));
        }
        replaceFile(temporary, path);
    } catch (...) {
        std::error_code ec;
        fs::remove(temporary, ec);
        throw;
    }
}

std::string Utils::sha256(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Unable to read " + AppPaths::toUtf8(path));
    }
    Sha256 checksum;
    std::array<char, 65536> buffer{};
    while (input) {
        input.read(buffer.data(), buffer.size());
        checksum.append(std::string_view(buffer.data(), static_cast<std::size_t>(input.gcount())));
    }
    if (input.bad()) {
        throw std::runtime_error("Unable to read " + AppPaths::toUtf8(path));
    }
    return checksum.hexDigest();
}

std::string Utils::sha256Text(const std::string& data)
{
    Sha256 checksum;
    checksum.append(data);
    return checksum.hexDigest();
}
