// tpath_transport.cpp — TCP transport for the desktop simulator.
// SPDX-License-Identifier: MIT
#include "tpath_transport.h"

#include "tpath_socket_compat.h"

#include <cerrno>
#include <cstring>

namespace tpath {

TcpClient::~TcpClient()
{
    close();
}

void TcpClient::close()
{
    if (fd_ >= 0) {
        tpath_socket_close(fd_);
        fd_ = -1;
    }
}

bool TcpClient::connect_to(const char * host, uint16_t port, int timeout_ms)
{
    close();
    if (!tpath_socket_init()) {
        return false;
    }
    fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd_ < 0) {
        return false;
    }

    tpath_socket_set_timeouts(fd_, timeout_ms);

    struct sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        close();
        return false;
    }
    if (::connect(fd_, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        close();
        return false;
    }
    int one = 1;
    ::setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY,
                 reinterpret_cast<const char *>(&one), sizeof(one));
    return true;
}

int TcpClient::send(const uint8_t * data, size_t len)
{
    if (fd_ < 0) {
        return -1;
    }
    size_t sent = 0;
    while (sent < len) {
        const int n = ::send(fd_, reinterpret_cast<const char *>(data + sent), static_cast<int>(len - sent), 0);
        if (n <= 0) {
            return -1;
        }
        sent += static_cast<size_t>(n);
    }
    return static_cast<int>(sent);
}

int TcpClient::recv(uint8_t * buf, size_t cap, int timeout_ms)
{
    if (fd_ < 0) {
        return -1;
    }
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd_, &set);
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    const int ready = ::select(fd_ + 1, &set, nullptr, nullptr, &tv);
    if (ready == 0) {
        return 0;  // timeout
    }
    if (ready < 0) {
        return -1;
    }
    const int n = tpath_socket_read(fd_, buf, cap);
    if (n == 0) {
        return -1;  // peer closed
    }
    if (n < 0) {
        return -1;
    }
    return static_cast<int>(n);
}

}  // namespace tpath
