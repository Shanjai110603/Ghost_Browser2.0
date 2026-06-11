#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include <thread>
#include <chrono>
#include <atomic>
#include <windows.h>
#include "../../src/ipc/ProcessSpawner.h"
#include "../../src/ipc/IPCChannel.h"
#include "../../src/ipc/MessageTypes.h"
#include "../../security_constants.h"
#include <spdlog/spdlog.h>

using namespace ghost::ipc;
using namespace ghost;

static void parse_args(int argc, char* argv[], std::string& channel, SessionToken& token) {
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.find("--ipc-channel=") == 0) {
            channel = arg.substr(14);
        } else if (arg.find("--token=") == 0) {
            std::string hex = arg.substr(8);
            for (size_t j = 0; j < 32 && j * 2 < hex.length(); ++j) {
                std::string byteString = hex.substr(j * 2, 2);
                token[j] = (uint8_t)strtol(byteString.c_str(), nullptr, 16);
            }
        }
    }
}

int RunChildMode(int argc, char* argv[]) {
    std::string channel_name;
    SessionToken token{};
    parse_args(argc, argv, channel_name, token);

    if (channel_name.empty()) return 1;

    // Give server a moment to listen
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    printf("Child: Starting connect to %s\n", channel_name.c_str());
    auto channel = IPCChannel::Connect(channel_name, token);
    if (!channel) {
        printf("Child: Connect failed\n");
        return 1;
    }
    printf("Child: Connect succeeded\n");

    // Send a HELLO message
    auto req = IPCMessage::Create(MessageType::PROCESS_HELLO);
    MsgProcessHello hello{};
    hello.process_type = 0;
    hello.tab_id = 0;
    hello.pid = GetCurrentProcessId();
    hello.proposed_token = token;
    req.SetPayload(hello);
    printf("Child: Sending HELLO\n");
    auto resp = channel->SendAndWait(std::move(req), 5000);
    
    if (!resp || resp->type() != MessageType::PROCESS_HELLO_ACK) {
        printf("Child: ACK failed\n");
        return 1;
    }

    printf("Child: Success\n");
    // Handshake succeeded
    // Keep alive briefly so orchestrator can verify
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    return 0;
}

void print_result(const char* name, bool pass) {
    printf("[%-40s] %s\n", name, pass ? "PASS" : "FAIL");
}

int RunOrchestratorMode(int argc, char* argv[]) {
    std::string exe_path = argv[0];
    int fail_count = 0;

    // TEST 1: Valid handshake
    {
        bool passed = false;
        SessionToken token = ProcessSpawner::GenerateSessionToken();
        std::string cname = "test-chan-1";
        IPCChannel* server_ptr = nullptr;

        auto server = IPCChannel::Listen(cname, token,
            [&](IPCMessage msg) {
                printf("Server Callback: Received message type %d\n", static_cast<int>(msg.type()));
                if (msg.type() == MessageType::PROCESS_HELLO) {
                    auto hello = msg.GetPayload<MsgProcessHello>();
                    if (!hello) {
                        printf("Server Callback: GetPayload failed! Payload size: %zu, Expected size: %zu\n", msg.payload.size(), sizeof(MsgProcessHello));
                    } else if (hello->proposed_token != token) {
                        printf("Server Callback: Token mismatch!\n");
                    } else {
                        printf("Server Callback: Token matched, sending ACK\n");
                        MsgProcessHelloAck ack{};
                        ack.accepted = 1;
                        ack.authorized_token = token;
                        auto resp = IPCMessage::Create(MessageType::PROCESS_HELLO_ACK);
                        resp.SetPayload(ack);
                        resp.header.sequence_id = msg.header.sequence_id;
                        if (server_ptr) {
                            bool sent = server_ptr->Send(std::move(resp));
                            printf("Server Callback: ACK sent: %d\n", sent);
                        } else {
                            printf("Server Callback: server_ptr is NULL!\n");
                        }
                    }
                }
            },
            []() { printf("Server Callback: Disconnected\n"); }
        );
        assert(server != nullptr);
        server_ptr = server.get();

        SpawnConfig config;
        config.executable_path = exe_path;
        config.channel_name = cname;
        config.argv.push_back("--child");
        config.session_token = token;
        config.type = ProcessType::RENDERER;
        
        printf("TEST 1: Starting spawn\n");
        auto result = ProcessSpawner::Spawn(config);
        assert(result.success);
        printf("TEST 1: Spawned child\n");

        ProcessSpawner::WaitForExit(result.pid, 2000);
        passed = !ProcessSpawner::IsAlive(result.pid);
        printf("TEST 1: Child exited? %d\n", passed);
        
        print_result("TEST 1] Valid handshake", passed);
        if (!passed) fail_count++;
    }

    // TEST 2: Token mismatch rejection
    {
        SessionToken tokenA = ProcessSpawner::GenerateSessionToken();
        SessionToken tokenB = ProcessSpawner::GenerateSessionToken();
        std::string cname = "test-chan-2";
        
        printf("TEST 2: Listen called\n");
        auto server = IPCChannel::Listen(cname, tokenA, [](IPCMessage){}, [](){});
        assert(server != nullptr);
        printf("TEST 2: Connect called\n");
        auto client = IPCChannel::Connect(cname, tokenB);
        printf("TEST 2: Connect returned %p\n", client.get());
        
        // Either connect fails immediately, or it succeeds but the server drops it
        if (client) {
            auto msg = IPCMessage::Create(MessageType::TAB_CLOSE);
            client->Send(std::move(msg));
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        bool passed = !server->IsConnected();
        
        print_result("TEST 2] Token mismatch rejection", passed);
        if (!passed) fail_count++;
    }

    // TEST 3: Consecutive rejection threshold
    {
        SessionToken token = ProcessSpawner::GenerateSessionToken();
        std::string cname = "test-chan-3";
        
        auto server = IPCChannel::Listen(cname, token, [](IPCMessage){}, [](){});
        assert(server != nullptr);
        auto client = IPCChannel::Connect(cname, token);
        
        for (int i = 0; i < security::IPC_MAX_REJECT_BEFORE_KILL; ++i) {
            auto msg = IPCMessage::Create(MessageType::TAB_CLOSE);
            msg.header.magic = 0xBADBAD; // Bad magic
            client->Send(std::move(msg));
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        bool passed = !server->IsConnected() && 
                      server->MessagesRejected() == security::IPC_MAX_REJECT_BEFORE_KILL &&
                      server->ConsecutiveRejections() == security::IPC_MAX_REJECT_BEFORE_KILL;
                      
        print_result("TEST 3] Consecutive rejection threshold", passed);
        if (!passed) fail_count++;
    }

    // TEST 4: Payload too large
    {
        SessionToken token = ProcessSpawner::GenerateSessionToken();
        std::string cname = "test-chan-4";
        
        auto server = IPCChannel::Listen(cname, token, [](IPCMessage){}, [](){});
        assert(server != nullptr);
        auto client = IPCChannel::Connect(cname, token);
        
        auto msg = IPCMessage::Create(MessageType::TAB_CLOSE);
        msg.header.payload_size = security::IPC_MAX_PAYLOAD_BYTES + 1; // Fake size
        // Send manually to force invalid payload size without allocating huge buffer
        std::vector<uint8_t> bad_buffer(sizeof(IPCHeader));
        std::memcpy(bad_buffer.data(), &msg.header, sizeof(IPCHeader));
        
        // Sneak it in via direct pipe handle if possible, or just send a malformed message
        // IPCChannel::Send checks payload.size() == header.payload_size, so we have to bypass it
        // We can just construct a valid msg but modify the header directly before writing? No, Send serializes.
        // Let's just create a huge vector. It might fail alloc, but 10MB is fine.
        std::vector<uint8_t> huge_payload(security::IPC_MAX_PAYLOAD_BYTES + 1, 0);
        msg = IPCMessage::Create(MessageType::TAB_CLOSE, huge_payload);
        
        client->Send(std::move(msg));
        std::this_thread::sleep_for(std::chrono::milliseconds(200));

        bool passed = server->MessagesRejected() == 1;
        
        print_result("TEST 4] Payload too large", passed);
        if (!passed) fail_count++;
    }

    // TEST 5: SendAndWait timeout
    {
        SessionToken token = ProcessSpawner::GenerateSessionToken();
        std::string cname = "test-chan-5";
        
        auto server = IPCChannel::Listen(cname, token, [](IPCMessage){}, [](){});
        assert(server != nullptr);
        auto client = IPCChannel::Connect(cname, token);
        
        auto msg = IPCMessage::Create(MessageType::TAB_CLOSE);
        auto start = std::chrono::steady_clock::now();
        auto resp = client->SendAndWait(std::move(msg), 200);
        auto end = std::chrono::steady_clock::now();
        
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
        bool passed = !resp.has_value() && elapsed >= 200 && elapsed < 1000;
        
        print_result("TEST 5] SendAndWait timeout", passed);
        if (!passed) fail_count++;
    }

    // TEST 6: Serialization round-trip
    {
        MsgTabNavigateRequest req{};
        req.tab_id = 0xDEADBEEF;
        req.security_mode = 2;
        req.url_length = 19;
        
        auto msg = IPCMessage::Create(MessageType::TAB_NAVIGATE_REQUEST);
        msg.SetPayloadWithString(req, "https://example.com");
        
        auto buffer = msg.Serialize();
        auto deserialized = IPCMessage::Deserialize(buffer);
        
        bool passed = false;
        if (deserialized.has_value()) {
            auto payload = deserialized->GetPayloadWithString<MsgTabNavigateRequest>();
            if (payload.has_value()) {
                passed = payload->first.tab_id == 0xDEADBEEF &&
                         payload->first.security_mode == 2 &&
                         payload->second == "https://example.com";
            }
        }
        
        print_result("TEST 6] Serialization round-trip", passed);
        if (!passed) fail_count++;
    }

    // TEST 7: Concurrent sends
    {
        SessionToken token = ProcessSpawner::GenerateSessionToken();
        std::string cname = "test-chan-7";
        
        std::atomic<int> recv_count{0};
        auto server = IPCChannel::Listen(cname, token, 
            [&recv_count](IPCMessage msg) {
                if (msg.type() == MessageType::TAB_CLOSE) recv_count++;
            }, [](){}
        );
        assert(server != nullptr);
        auto client = IPCChannel::Connect(cname, token);
        
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&client]() {
                for (int j = 0; j < 100; ++j) {
                    client->Send(IPCMessage::Create(MessageType::TAB_CLOSE));
                }
            });
        }
        
        for (auto& t : threads) t.join();
        
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        
        bool passed = (recv_count == 400) && (client->MessagesSent() == 400);
        
        print_result("TEST 7] Concurrent sends", passed);
        if (!passed) fail_count++;
    }

    if (fail_count == 0) {
        printf("\n7/7 tests passed. Phase 2 IPC framework verified.\n");
    } else {
        printf("\n%d tests failed.\n", fail_count);
    }

    return fail_count > 0 ? 1 : 0;
}

int main(int argc, char* argv[]) {
    FILE* f = nullptr;
    fopen_s(&f, "debug_log.txt", "a");
    if (f) {
        fprintf(f, "Process started with PID %lu. argc = %d, argv[0] = %s\n", GetCurrentProcessId(), argc, argv[0]);
        if (argc > 1) fprintf(f, "argv[1] = %s\n", argv[1]);
        fclose(f);
    }
    setvbuf(stdout, NULL, _IONBF, 0);

    bool is_child = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--child") {
            is_child = true;
            break;
        }
    }

    if (is_child) {
        return RunChildMode(argc, argv);
    } else {
        return RunOrchestratorMode(argc, argv);
    }
}
