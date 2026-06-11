#pragma once
#include <string>
namespace ghost { namespace ai {
class LlamaRunner {
public:
    LlamaRunner();
    ~LlamaRunner();
    bool Initialize();
    void Shutdown();
};
}}