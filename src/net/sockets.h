#pragma once
// The few differences between Windows and POSIX sockets.
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
namespace ghost::net {
using Socket = SOCKET;
using PollEntry = WSAPOLLFD;
inline constexpr Socket kNoSocket = INVALID_SOCKET;
inline int Poll(PollEntry* entries, size_t count, int ms) { return WSAPoll(entries, static_cast<ULONG>(count), ms); }
inline void CloseSocket(Socket s) { closesocket(s); }
inline bool WouldBlock() { const int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
inline bool SetNonBlocking(Socket s) { u_long on = 1; return ioctlsocket(s, FIONBIO, &on) == 0; }
inline bool StartSockets() { WSADATA data; static const bool ok = WSAStartup(MAKEWORD(2, 2), &data) == 0; return ok; }
inline constexpr int kSendFlags = 0;
inline constexpr int kShutdownSend = SD_SEND;
using IoSize = int;
}  // namespace ghost::net
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
namespace ghost::net {
using Socket = int;
using PollEntry = pollfd;
inline constexpr Socket kNoSocket = -1;
inline int Poll(PollEntry* entries, size_t count, int ms) { return poll(entries, count, ms); }
inline void CloseSocket(Socket s) { close(s); }
inline bool WouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR; }
inline bool SetNonBlocking(Socket s) { return fcntl(s, F_SETFL, O_NONBLOCK) == 0; }
inline bool StartSockets() { return true; }
inline constexpr int kSendFlags = MSG_NOSIGNAL;
inline constexpr int kShutdownSend = SHUT_WR;
using IoSize = size_t;
}  // namespace ghost::net
#endif
