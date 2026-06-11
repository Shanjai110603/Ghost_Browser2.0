#pragma once
#include <cstdint>
#include <string>
namespace ghost { namespace memory {
class ClipboardVault {
public:
    ClipboardVault();
    ~ClipboardVault();
    bool Initialize();
    void Shutdown();
};
}}