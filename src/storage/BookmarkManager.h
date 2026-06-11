#pragma once
#include <string>
namespace ghost { namespace storage {
class BookmarkManager {
public:
    BookmarkManager();
    ~BookmarkManager();
    bool Initialize(const std::string& profile_path);
    void Shutdown();
};
}}