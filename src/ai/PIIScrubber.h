#pragma once
#include <string>
namespace ghost { namespace ai {
class PIIScrubber {
public:
    PIIScrubber();
    ~PIIScrubber();
    bool Initialize();
    void Shutdown();
};
}}