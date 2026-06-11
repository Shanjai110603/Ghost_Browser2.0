#include "ECHForcer.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace networking {
ECHForcer::ECHForcer() = default;
ECHForcer::~ECHForcer() = default;
bool ECHForcer::Initialize() { spdlog::info("ECHForcer initialized"); return true; }
void ECHForcer::Shutdown() { spdlog::info("ECHForcer shut down"); }
}}