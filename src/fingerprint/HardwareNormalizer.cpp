#include "HardwareNormalizer.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace fingerprint {
HardwareNormalizer::HardwareNormalizer() = default;
HardwareNormalizer::~HardwareNormalizer() = default;
void HardwareNormalizer::Apply() { spdlog::info("HardwareNormalizer applied"); }
}}