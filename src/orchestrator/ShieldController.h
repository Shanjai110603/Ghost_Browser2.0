#pragma once
#include <cstdint>
#include "src/ipc/MessageTypes.h"
namespace ghost { namespace orchestrator {
class ShieldController {
public:
    ShieldController();
    ~ShieldController();
    bool ChangeMode(uint32_t tab_id, ipc::SecurityMode new_mode);
    ipc::SecurityMode GetMode(uint32_t tab_id) const;
};
}}