#include "RendererProcess.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace renderer {
bool RendererProcess::Initialize(uint32_t tab_id, ipc::SecurityMode mode, const std::string& ipc_channel) {
    tab_id_ = tab_id; mode_ = mode;
    spdlog::info("Renderer init: tab={:#x} mode={} channel={}", tab_id, (int)mode, ipc_channel);
    return true;
}
void RendererProcess::Run() { /* TODO: message loop */ }
void RendererProcess::Shutdown() { spdlog::info("Renderer shutting down"); }
}}