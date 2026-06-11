#pragma once
#include <cstdint>
#include <string>
#include "src/ipc/MessageTypes.h"
namespace ghost { namespace renderer {
class RendererProcess {
public:
    bool Initialize(uint32_t tab_id, ipc::SecurityMode mode, const std::string& ipc_channel);
    void Run();
    void Shutdown();
private:
    uint32_t tab_id_ = 0;
    ipc::SecurityMode mode_ = ipc::SecurityMode::NORMAL;
};
}}