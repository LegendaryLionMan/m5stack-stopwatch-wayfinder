// tpath_transport.h — TCP transport for the desktop simulator.
//
// The firmware uses BLE; the desktop simulator uses a TCP socket. Both carry
// exactly the same TPATH frames, so the codec and the navigation model are
// identical in both.
//
// SPDX-License-Identifier: MIT
#ifndef TRIP_PATH_TPATH_TRANSPORT_H_
#define TRIP_PATH_TPATH_TRANSPORT_H_

#include <cstddef>
#include <cstdint>

namespace tpath {

class TcpClient {
public:
    TcpClient() = default;
    ~TcpClient();

    bool connect_to(const char * host, uint16_t port, int timeout_ms = 5000);
    void close();
    bool connected() const { return fd_ >= 0; }

    /// Send raw bytes. Returns the number sent, or -1 on error.
    int send(const uint8_t * data, size_t len);

    /// Receive up to `cap` bytes. Returns the byte count, 0 on timeout,
    /// or -1 when the peer closed or an error occurred.
    int recv(uint8_t * buf, size_t cap, int timeout_ms);

private:
    int fd_ = -1;
};

}  // namespace tpath

#endif  // TRIP_PATH_TPATH_TRANSPORT_H_
