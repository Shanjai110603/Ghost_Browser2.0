#pragma once
// Ghost Browser - uBlock-compatible rule engine
namespace ghost { namespace networking {
class BlocklistEngine {
public:
    BlocklistEngine();
    ~BlocklistEngine();
    bool Initialize();
    void Shutdown();
};
}}