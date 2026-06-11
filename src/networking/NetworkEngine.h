#pragma once
// Ghost Browser - per-tab network controller
namespace ghost { namespace networking {
class NetworkEngine {
public:
    NetworkEngine();
    ~NetworkEngine();
    bool Initialize();
    void Shutdown();
};
}}