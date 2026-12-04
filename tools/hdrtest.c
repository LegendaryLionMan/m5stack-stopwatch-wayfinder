/* hdrtest.c — compile-time check of include/trip_path_protocol.h
 *
 * Building this file is the verification step: the header carries 21
 * TPATH_STATIC_ASSERT checks on its struct layouts, so a padding or
 * field-order mistake fails the build instead of corrupting the wire
 * format. Run it as C11 and as C++17 (the header is used from both).
 *
 *   gcc -std=c11   -Wall -Wextra -Iinclude tools/hdrtest.c -o /tmp/hdrtest
 *   g++ -std=c++17 -Wall -Wextra -Iinclude -x c++ tools/hdrtest.c -o /tmp/hdrtestpp
 */

#include "trip_path_protocol.h"

#include <stdio.h>

int main(void)
{
    tpath_header_t header = { TPATH_MAGIC, TPATH_PROTO_VERSION,
                              TPATH_MSG_FIX, TPATH_FLAG_ACK_REQUIRED,
                              0x1234u, 20u };

    printf("TPATH/1 wire format check\n");
    printf("  header        %2zu bytes\n", sizeof(tpath_header_t));
    printf("  hello         %2zu bytes\n", sizeof(tpath_hello_t));
    printf("  hello_ack     %2zu bytes\n", sizeof(tpath_hello_ack_t));
    printf("  route_meta    %2zu bytes\n", sizeof(tpath_route_meta_t));
    printf("  step          %2zu bytes\n", sizeof(tpath_step_t));
    printf("  fix           %2zu bytes\n", sizeof(tpath_fix_t));
    printf("  basemap_begin %2zu bytes\n", sizeof(tpath_basemap_begin_t));
    printf("  ack           %2zu bytes\n", sizeof(tpath_ack_t));
    printf("  state         %2zu bytes\n", sizeof(tpath_state_payload_t));
    printf("  status        %2zu bytes\n", sizeof(tpath_status_t));
    printf("  max frame     %2u bytes\n", (unsigned)TPATH_MAX_FRAME);
    printf("  crc16 check   0x%04X (expected 0x29B1)\n",
           tpath_crc16((const uint8_t *)"123456789", 9));

    if (tpath_crc16((const uint8_t *)"123456789", 9) != 0x29B1u) {
        printf("FAIL: CRC-16/CCITT-FALSE check value mismatch\n");
        return 1;
    }
    if (sizeof(header) != TPATH_HEADER_WIRE_SIZE) {
        printf("FAIL: header size mismatch\n");
        return 1;
    }
    printf("OK\n");
    return 0;
}
