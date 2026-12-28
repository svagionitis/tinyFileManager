/// @file OsSecretStore.h
/// @brief Platform factory creating an OS keychain ISecretStore (or NullSecretStore fallback).
#pragma once

#include <memory>

#include "ISecretStore.h"

namespace tfm::scraper {

/// @brief Create the host platform OS credential store (Win32 CredMan on Windows,
///        NullSecretStore on platforms without an enabled keychain backend).
[[nodiscard]] std::unique_ptr<ISecretStore> createOsSecretStore();

} // namespace tfm::scraper
