#include "PIIScrubber.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace ai {
PIIScrubber::PIIScrubber() = default;
PIIScrubber::~PIIScrubber() = default;
bool PIIScrubber::Initialize() { spdlog::info("PIIScrubber initialized"); return true; }
void PIIScrubber::Shutdown() { spdlog::info("PIIScrubber shut down"); }
}}