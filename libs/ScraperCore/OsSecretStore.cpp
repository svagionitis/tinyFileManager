/// @file OsSecretStore.cpp
/// @brief Platform ISecretStore implementations (Win32 CredMan and NullSecretStore fallback).
#include "OsSecretStore.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <string>
#include <string_view>

#include "ISecretStore.h"
#include "ScraperConfigSchema.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincred.h>
#endif

namespace tfm::scraper {

namespace {

#if defined(_WIN32)

[[nodiscard]] std::wstring makeCredTarget(std::string_view key) {
    std::wstring target{L"tinyFileManager/"};
    target.reserve(target.size() + key.size());
    for (const char ch : key) {
        target.push_back(static_cast<wchar_t>(static_cast<unsigned char>(ch)));
    }
    return target;
}

class WinSecretStore final : public ISecretStore {
public:
    [[nodiscard]] bool isAvailable() const noexcept override { return true; }

    [[nodiscard]] SecretError get(std::string_view key, std::string& outValue) const override {
        outValue.clear();
        if (!isValidSecretKey(key)) {
            return SecretError::InvalidKey;
        }
        const std::wstring target{makeCredTarget(key)};
        PCREDENTIALW cred{nullptr};
        if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0U, &cred)) {
            const DWORD err{GetLastError()};
            return (err == ERROR_NOT_FOUND) ? SecretError::NotFound : SecretError::IoError;
        }
        if ((cred->CredentialBlob != nullptr) && (cred->CredentialBlobSize > 0U)) {
            const std::size_t bytes{static_cast<std::size_t>(cred->CredentialBlobSize)};
            if (bytes > ScraperOptionDef::kMaxTextBytes) {
                CredFree(cred);
                return SecretError::IoError;
            }
            outValue.assign(reinterpret_cast<const char*>(cred->CredentialBlob), bytes);
        }
        CredFree(cred);
        return SecretError::Ok;
    }

    [[nodiscard]] SecretError set(std::string_view key, std::string_view value) override {
        if (!isValidSecretKey(key)) {
            return SecretError::InvalidKey;
        }
        if (value.size() > ScraperOptionDef::kMaxTextBytes) {
            return SecretError::IoError;
        }
        std::wstring target{makeCredTarget(key)};
        CREDENTIALW cred{};
        cred.Type = CRED_TYPE_GENERIC;
        cred.TargetName = target.data();
        cred.CredentialBlobSize = static_cast<DWORD>(value.size());
        cred.CredentialBlob =
            reinterpret_cast<LPBYTE>(const_cast<char*>(value.data()));
        cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
        return CredWriteW(&cred, 0U) ? SecretError::Ok : SecretError::IoError;
    }

    [[nodiscard]] SecretError erase(std::string_view key) override {
        if (!isValidSecretKey(key)) {
            return SecretError::InvalidKey;
        }
        const std::wstring target{makeCredTarget(key)};
        if (!CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0U)) {
            const DWORD err{GetLastError()};
            return (err == ERROR_NOT_FOUND) ? SecretError::NotFound : SecretError::IoError;
        }
        return SecretError::Ok;
    }
};

#endif

} // namespace

std::unique_ptr<ISecretStore> createOsSecretStore() {
#if defined(_WIN32)
    return std::make_unique<WinSecretStore>();
#else
    return std::make_unique<NullSecretStore>();
#endif
}

} // namespace tfm::scraper
