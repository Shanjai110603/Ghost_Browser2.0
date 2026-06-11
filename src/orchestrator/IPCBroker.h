#pragma once
#include <memory>
#include <functional>
#include "src/ipc/MessageTypes.h"
namespace ghost { namespace orchestrator {
class IPCBroker {
public:
    IPCBroker();
    ~IPCBroker();
    void Start();
    void Stop();
    void RouteMessage(const ipc::IPCMessage& msg);
    void RegisterHandler(ipc::MessageType type, std::function<void(const ipc::IPCMessage&)> handler);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}}