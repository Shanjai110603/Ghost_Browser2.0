#include "CredentialVault.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace storage {
CredentialVault::CredentialVault() = default;
CredentialVault::~CredentialVault() = default;
bool CredentialVault::Initialize(const std::string& profile_path) {
    spdlog::info("CredentialVault initialized at {}", profile_path);
    return true;
}
void CredentialVault::Shutdown() { spdlog::info("CredentialVault shut down"); }
}}