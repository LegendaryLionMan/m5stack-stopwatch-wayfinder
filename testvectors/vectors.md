| Message | Dir | Char | Type | Payload | Frame |
|---|---|---|---|---|---|
| `HELLO` | phone->watch | CTRL | `0x01` | 21 B | 29 B |
| `SET_VIEW` | phone->watch | CTRL | `0x02` | 4 B | 12 B |
| `SET_OPTIONS` | phone->watch | CTRL | `0x05` | 8 B | 16 B |
| `PING` | phone->watch | CTRL | `0x04` | 4 B | 12 B |
| `ROUTE_CLEAR` | phone->watch | CTRL | `0x03` | 0 B | 8 B |
| `ROUTE_META` | phone->watch | DATA | `0x10` | 36 B | 44 B |
| `POLYLINE_CHUNK` | phone->watch | DATA | `0x11` | 29 B | 37 B |
| `STEP` | phone->watch | DATA | `0x12` | 22 B | 30 B |
| `HAZARD` | phone->watch | DATA | `0x17` | 12 B | 20 B |
| `FIX` | phone->watch | DATA | `0x13` | 20 B | 28 B |
| `BASEMAP_BEGIN` | phone->watch | DATA | `0x14` | 32 B | 40 B |
| `BASEMAP_CHUNK` | phone->watch | DATA | `0x15` | 42 B | 50 B |
| `BASEMAP_END` | phone->watch | DATA | `0x16` | 6 B | 14 B |
| `ACK` | watch->phone | EVENT | `0x83` | 7 B | 15 B |
| `CREDIT` | watch->phone | EVENT | `0x84` | 2 B | 10 B |
| `HELLO_ACK` | watch->phone | EVENT | `0x80` | 15 B | 23 B |
| `ROUTE_READY` | watch->phone | EVENT | `0x81` | 8 B | 16 B |
| `BASEMAP_READY` | watch->phone | EVENT | `0x82` | 8 B | 16 B |
| `REQUEST` | watch->phone | EVENT | `0x85` | 3 B | 11 B |
| `UI_EVENT` | watch->phone | EVENT | `0x86` | 5 B | 13 B |
| `STATE` | watch->phone | EVENT | `0x87` | 12 B | 20 B |
| `ERROR` | watch->phone | EVENT | `0x88` | 4 B | 12 B |
| `PONG` | watch->phone | EVENT | `0x89` | 4 B | 12 B |
| `STATUS (read)` | watch->phone | STATUS | — | 16 B | 16 B |