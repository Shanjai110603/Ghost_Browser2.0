#pragma once
#include <string>
namespace ghost { namespace storage {
class DownloadManager {
public:
    DownloadManager();
    ~DownloadManager();
    bool Initialize(const std::string& profile_path);
    void Shutdown();
};
}}