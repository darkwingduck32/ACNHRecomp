#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include "snapshot.h"

#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace native_scene {
namespace catalog_digest {

using Digest = std::array<UCHAR, 32>;

class Sha256 {
public:
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&state_.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
            BCryptCreateHash(state_.algorithm, &state_.hash, nullptr, 0, nullptr, 0, 0) < 0)
            throw std::runtime_error("cannot initialize asset SHA256");
    }
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;

    void update(std::span<UCHAR> bytes) {
        if (BCryptHashData(state_.hash, bytes.data(), static_cast<ULONG>(bytes.size()), 0) < 0)
            throw std::runtime_error("cannot hash asset bytes");
    }

    Digest finish() {
        Digest bytes;
        if (BCryptFinishHash(state_.hash, bytes.data(), static_cast<ULONG>(bytes.size()), 0) < 0)
            throw std::runtime_error("cannot finalize asset SHA256");
        return bytes;
    }

private:
    struct State {
        BCRYPT_ALG_HANDLE algorithm{};
        BCRYPT_HASH_HANDLE hash{};
        ~State() {
            if (hash) BCryptDestroyHash(hash);
            if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
        }
    } state_;
};

inline std::string digest_hex(const Digest& bytes) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2);
    for (const auto byte : bytes) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

class LockedFile {
public:
    explicit LockedFile(const std::filesystem::path& path)
        : file_(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_FLAG_SEQUENTIAL_SCAN, nullptr)) {
        if (file_ == INVALID_HANDLE_VALUE)
            throw std::system_error(GetLastError(), std::system_category(), "open asset catalog");
    }
    ~LockedFile() { CloseHandle(file_); }
    LockedFile(const LockedFile&) = delete;
    LockedFile& operator=(const LockedFile&) = delete;

    Digest sha256() {
        Sha256 digest;
        std::array<UCHAR, 65536> buffer;
        for (;;) {
            DWORD received{};
            if (!ReadFile(file_, buffer.data(), static_cast<DWORD>(buffer.size()), &received, nullptr))
                throw std::system_error(GetLastError(), std::system_category(), "read asset catalog");
            if (!received) break;
            digest.update(std::span{buffer}.first(received));
        }
        return digest.finish();
    }

private:
    HANDLE file_;
};

}  // namespace catalog_digest

// Avoid writers replacing or modifying the catalog while the parser and digest read it.
inline std::pair<Scene, std::string> load_hashed_catalog(const std::filesystem::path& path) {
    catalog_digest::LockedFile file(path);
    return {load_snapshot(path), catalog_digest::digest_hex(file.sha256())};
}

}  // namespace native_scene
