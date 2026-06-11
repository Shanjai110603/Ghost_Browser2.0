#pragma once
#include <cstdint>
#include <string>
namespace ghost { namespace memory {
class RAMDiskManager {
public:
    RAMDiskManager();
    ~RAMDiskManager();
    bool Initialize();
    void Shutdown();
};
}}