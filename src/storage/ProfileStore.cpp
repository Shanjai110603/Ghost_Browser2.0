#include "ProfileStore.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace storage {
ProfileStore::ProfileStore() = default;
ProfileStore::~ProfileStore() = default;
bool ProfileStore::Initialize(const std::string& profile_path) {
    spdlog::info("ProfileStore initialized at {}", profile_path);
    return true;
}
void ProfileStore::Shutdown() { spdlog::info("ProfileStore shut down"); }
}}