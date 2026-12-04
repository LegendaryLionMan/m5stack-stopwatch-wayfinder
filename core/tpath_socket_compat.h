// tpath_socket_compat.h — the POSIX socket calls, on Windows too.
//
// The desktop simulator talks to the fake phone over plain TCP. Windows has
// Winsock, which is close enough that a handful of shims are enough to keep
// the transport itself free of platform #ifdefs.
//
// The differences that matter:
//   * Winsock must be started once (WSAStartup) before any socket call.
//   * The receive and send timeouts are milliseconds (DWORD), not timeval.
//   * A socket is closed with closesocket(), not close().
//   * Reading a socket is recv(), not read().
//
// SPDX-License-Identifier: MIT
#ifndef TRIP_PATH_TPATH_SOCKET_COMPAT_H_
#define TRIP_PATH_TPATH_SOCKET_COMPAT_H_

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

/// Start Winsock. Returns false when the stack is unavailable.
inline bool tpath_socket_init()
{
    static const bool started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return started;
}

/// Apply the receive and send timeouts, in milliseconds.
inline void tpath_socket_set_timeouts(int fd, int timeout_ms)
{
    const DWORD tv = static_cast<DWORD>(timeout_ms);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO,
                 reinterpret_cast<const char *>(&tv), sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO,
                 reinterpret_cast<const char *>(&tv), sizeof(tv));
}

inline int tpath_socket_close(int fd) { return ::closesocket(static_cast<SOCKET>(fd)); }

inline int tpath_socket_read(int fd, uint8_t * buf, size_t cap)
{
    return ::recv(fd, reinterpret_cast<char *>(buf), static_cast<int>(cap), 0);
}

#else  // POSIX

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

inline bool tpath_socket_init() { return true; }

/// Apply the receive and send timeouts.
inline void tpath_socket_set_timeouts(int fd, int timeout_ms)
{
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

inline int tpath_socket_close(int fd) { return ::close(fd); }

inline int tpath_socket_read(int fd, uint8_t * buf, size_t cap)
{
    return static_cast<int>(::read(fd, buf, cap));
}

#endif

#endif  // TRIP_PATH_TPATH_SOCKET_COMPAT_H_
