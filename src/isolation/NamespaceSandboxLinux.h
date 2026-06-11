#pragma once
#include <cstdint>
#include "src/ipc/MessageTypes.h"
namespace ghost { namespace isolation {
class NamespaceSandboxLinux {
public:
    static uint32_t SpawnIsolatedRenderer(uint32_t tab_id, const ipc::SessionToken& token);
    static void Cleanup(uint32_t tab_id);
};
}}