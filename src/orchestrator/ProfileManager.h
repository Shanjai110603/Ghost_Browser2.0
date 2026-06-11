#pragma once
#include <string>
#include <vector>
#include "src/ipc/MessageTypes.h"
namespace ghost { namespace orchestrator {
struct ProfileInfo {
    std::string profile_id;
    std::string name;
    std::string icon;
    ipc::SecurityMode default_mode = ipc::SecurityMode::NORMAL;
    std::string directory_path;
};
class ProfileManager {
public:
    static bool Initialize();
    static std::string CreateProfile(const std::string& name, ipc::SecurityMode default_mode);
    static bool DeleteProfile(const std::string& profile_id);
    static std::vector<ProfileInfo> ListProfiles();
    static ProfileInfo GetActiveProfile();
    static bool SwitchProfile(const std::string& profile_id);
};
}}