#include "WebRTCKiller.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace fingerprint {
WebRTCKiller::WebRTCKiller() = default;
WebRTCKiller::~WebRTCKiller() = default;
void WebRTCKiller::Apply() { spdlog::info("WebRTCKiller applied"); }
}}