#include "Letterboxer.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace fingerprint {
Letterboxer::Letterboxer() = default;
Letterboxer::~Letterboxer() = default;
void Letterboxer::Apply() { spdlog::info("Letterboxer applied"); }
}}