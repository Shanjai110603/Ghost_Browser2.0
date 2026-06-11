#pragma once
// Ghost Browser - libssh2 SOCKS5 dynamic forward
namespace ghost { namespace networking {
class SSHSocksProxy {
public:
    SSHSocksProxy();
    ~SSHSocksProxy();
    bool Initialize();
    void Shutdown();
};
}}