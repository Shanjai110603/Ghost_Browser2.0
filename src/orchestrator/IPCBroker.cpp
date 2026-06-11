#include "IPCBroker.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace orchestrator {
struct IPCBroker::Impl {};
IPCBroker::IPCBroker() : impl_(std::make_unique<Impl>()) {}
IPCBroker::~IPCBroker() = default;
void IPCBroker::Start() { spdlog::info("IPCBroker started"); }
void IPCBroker::Stop() { spdlog::info("IPCBroker stopped"); }
void IPCBroker::RouteMessage(const ipc::IPCMessage& msg) { (void)msg; /* TODO */ }
void IPCBroker::RegisterHandler(ipc::MessageType type, std::function<void(const ipc::IPCMessage&)> handler) { (void)type; (void)handler; /* TODO */ }
}}