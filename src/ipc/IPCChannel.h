#pragma once

#include "MessageTypes.h"
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <atomic>

namespace ghost {

using SessionToken = std::array<uint8_t, 32>;
using MessageCallback = std::function<void(ipc::IPCMessage)>;
using DisconnectCallback = std::function<void()>;

class IPCChannel {
public:
    // Server: create and begin listening on a named pipe.
    // on_message fires on the receive thread — implementations must be thread-safe.
    // on_disconnect fires when the client disconnects cleanly or crashes.
    static std::unique_ptr<IPCChannel> Listen(
        const std::string& channel_name,
        const SessionToken& expected_token,
        MessageCallback on_message,
        DisconnectCallback on_disconnect
    );

    // Client: connect to an existing server pipe.
    static std::unique_ptr<IPCChannel> Connect(
        const std::string& channel_name,
        const SessionToken& session_token
    );

    // Set callbacks dynamically after connection/creation
    void SetMessageCallback(MessageCallback callback);
    void SetDisconnectCallback(DisconnectCallback callback);

    // Non-blocking send. Returns false if channel is disconnected or send queue full.
    bool Send(ipc::IPCMessage msg);

    // Blocking send + wait for a response matching the same sequence_id.
    // Returns nullopt on timeout or disconnect.
    std::optional<ipc::IPCMessage> SendAndWait(ipc::IPCMessage request, uint32_t timeout_ms = 5000);

    void Disconnect();
    bool IsConnected() const;

    // Diagnostics
    uint64_t MessagesSent() const;
    uint64_t MessagesReceived() const;
    uint64_t MessagesRejected() const;
    uint64_t ConsecutiveRejections() const;

    ~IPCChannel();

    // Non-copyable, non-movable (owns OS handles)
    IPCChannel(const IPCChannel&) = delete;
    IPCChannel& operator=(const IPCChannel&) = delete;

private:
    IPCChannel();  // Only created via static factory methods

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ghost
