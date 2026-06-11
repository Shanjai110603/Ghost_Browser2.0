#pragma once
#include <string>
namespace ghost { namespace storage {
class HistoryManager {
public:
    HistoryManager();
    ~HistoryManager();
    bool Initialize(const std::string& profile_path);
    void Shutdown();
};
}}