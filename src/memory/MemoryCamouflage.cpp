#include "MemoryCamouflage.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace memory {
MemoryCamouflage::MemoryCamouflage() = default;
MemoryCamouflage::~MemoryCamouflage() = default;
bool MemoryCamouflage::Initialize() { spdlog::info("MemoryCamouflage initialized"); return true; }
void MemoryCamouflage::Shutdown() { spdlog::info("MemoryCamouflage shut down"); }
}}