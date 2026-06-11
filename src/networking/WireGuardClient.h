#pragma once
// Ghost Browser - userspace WireGuard via wireguard-go
namespace ghost { namespace networking {
class WireGuardClient {
public:
    WireGuardClient();
    ~WireGuardClient();
    bool Initialize();
    void Shutdown();
};
}}