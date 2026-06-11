#pragma once
// Ghost Browser - DNS-over-HTTPS / DNS-over-TLS client
namespace ghost { namespace networking {
class DoHClient {
public:
    DoHClient();
    ~DoHClient();
    bool Initialize();
    void Shutdown();
};
}}