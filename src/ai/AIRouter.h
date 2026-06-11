#pragma once
#include <string>
namespace ghost { namespace ai {
class AIRouter {
public:
    AIRouter();
    ~AIRouter();
    bool Initialize();
    void Shutdown();
};
}}