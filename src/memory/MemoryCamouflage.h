#pragma once
#include <cstdint>
#include <string>
namespace ghost { namespace memory {
class MemoryCamouflage {
public:
    MemoryCamouflage();
    ~MemoryCamouflage();
    bool Initialize();
    void Shutdown();
};
}}