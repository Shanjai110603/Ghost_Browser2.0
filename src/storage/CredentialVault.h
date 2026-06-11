#pragma once
#include <string>
namespace ghost { namespace storage {
class CredentialVault {
public:
    CredentialVault();
    ~CredentialVault();
    bool Initialize(const std::string& profile_path);
    void Shutdown();
};
}}