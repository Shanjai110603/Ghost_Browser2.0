#pragma once
// Ghost Browser - Encrypted Client Hello enforcement
namespace ghost { namespace networking {
class ECHForcer {
public:
    ECHForcer();
    ~ECHForcer();
    bool Initialize();
    void Shutdown();
};
}}