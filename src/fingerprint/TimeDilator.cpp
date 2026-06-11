#include "TimeDilator.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace fingerprint {
TimeDilator::TimeDilator() = default;
TimeDilator::~TimeDilator() = default;
void TimeDilator::Apply() { spdlog::info("TimeDilator applied"); }
}}