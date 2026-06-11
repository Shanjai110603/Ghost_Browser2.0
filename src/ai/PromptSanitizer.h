#pragma once
#include <string>
namespace ghost { namespace ai {
class PromptSanitizer {
public:
    PromptSanitizer();
    ~PromptSanitizer();
    bool Initialize();
    void Shutdown();
};
}}