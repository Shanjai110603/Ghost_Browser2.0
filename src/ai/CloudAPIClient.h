#pragma once
#include <string>
namespace ghost { namespace ai {
class CloudAPIClient {
public:
    CloudAPIClient();
    ~CloudAPIClient();
    bool Initialize();
    void Shutdown();
};
}}