#pragma once
#include <string>
namespace ghost { namespace storage {
class ProfileStore {
public:
    ProfileStore();
    ~ProfileStore();
    bool Initialize(const std::string& profile_path);
    void Shutdown();
};
}}