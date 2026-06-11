#include "LlamaRunner.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace ai {
LlamaRunner::LlamaRunner() = default;
LlamaRunner::~LlamaRunner() = default;
bool LlamaRunner::Initialize() { spdlog::info("LlamaRunner initialized"); return true; }
void LlamaRunner::Shutdown() { spdlog::info("LlamaRunner shut down"); }
}}