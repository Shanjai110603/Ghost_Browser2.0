#include "PromptSanitizer.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace ai {
PromptSanitizer::PromptSanitizer() = default;
PromptSanitizer::~PromptSanitizer() = default;
bool PromptSanitizer::Initialize() { spdlog::info("PromptSanitizer initialized"); return true; }
void PromptSanitizer::Shutdown() { spdlog::info("PromptSanitizer shut down"); }
}}