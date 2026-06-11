#pragma once
// Ghost Browser - headless Tor process manager
namespace ghost { namespace networking {
class TorController {
public:
    TorController();
    ~TorController();
    bool Initialize();
    void Shutdown();
};
}}