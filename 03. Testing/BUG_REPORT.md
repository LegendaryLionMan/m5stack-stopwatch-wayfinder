# Bug report

Use this file to resume a debug session, track defects, and keep the evidence behind a fix. Record release and acceptance checks in [Testing](TESTING.md) and link them from the finding when relevant.

## During a debug session

1. Read the active findings before testing. Update the matching case when a defect is already recorded. Assign the next unused `BUG-###` ID to a new finding and keep the ID if it is closed or reopened. Reread the index before saving if other sessions may be writing to it.
2. Record what you tested, what you saw, and how to repeat it. Distinguish source inspection, reported behavior, simulator or host tests, and physical device tests. Record the exact revision or working changes, build profile, and relevant setup with each result.
3. Update the case and active index together. Add a short session entry with the affected IDs, what changed, and the next useful check. A session can close with an open finding or an inconclusive result.
4. Close a defect as fixed after the relevant retest passes. Record the fix revision and the test outcome. If you cannot perform the retest, use **Fixed, retest pending**. If a defect is duplicated or ruled out, close it with the supporting evidence or link. Reopen the same ID if it returns.

**Status.** Open, Fixed, retest pending, Deferred, or Closed. Keep deferred cases in the active index with the condition that would bring them back.

**Severity.** Critical for severe data loss or an unusable device with no practical recovery. High for a blocked core workflow or major failure. Medium for an important problem with a workaround. Low for minor or cosmetic behavior. Choose the severity based on impact and record any uncertainty in the case.

Keep credentials and raw device dumps out of Git. Link to a redacted excerpt or give the location of an ignored local artifact when it helps someone repeat the check.

Keep project findings and sessions below the entry templates. New projects inherit these instructions and start with an empty log.

<details>
<summary>Copyable entries</summary>

**Active index row**

```markdown
| [BUG-001](#bug-001) | Short title | Severity | Status | Next action |
```

Replace the example with the case ID and use its lowercase form in the link.

**Finding**

```markdown
### BUG-###

**Title.** Short description of the symptom.
**Current state.** Severity, status, and latest verification date and revision.
**Impact.** Who or what is affected. Link a requirement if applicable.
**Setup.** Revision or working changes, profile, host or board, power and transport if relevant.
**Reproduction.** Steps or command, expected behavior, observed result, and frequency if known.
**Evidence.** Date, evidence type, and result. Link a file and line, test, or sanitized log.
**Diagnosis.** Suspected cause and what would confirm it. Record a confirmed cause when supported.
**Next action.** One concrete check or fix.
**Fix and retest.** Fix revision, retest setup and result, or what is still pending.
```

**Debug session**

```markdown
### YYYY-MM-DD · Short goal

- **Scope.** Profile, revision, and board or host tested.
- **Result.** Checks that ran, outcomes, and affected BUG IDs.
- **Handoff.** Next action or missing evidence.
```

</details>

<!-- project-bug-log -->

## Active findings

| ID | Title | Severity | Status | Next action |
| --- | --- | --- | --- | --- |
| [WAY-BUG-001](#way-bug-001) | Confirm the real Android GATT session and cleanup | High | Open | Run the paired hardware session and compare with host BLE evidence. |
| [WAY-BUG-002](#way-bug-002) | The watch reboots on a Bluetooth-task stack canary during a session | High | Fixed | None; the retest passed on the flashed watch. |

## Finding details

### WAY-BUG-001

The prior C152 run used a host BLE tool. The real Android central, its background service, and live hazard clearing still need a paired exercise. Follow [the hardware handoff](../NEXT-CHAT.md) and record phone model, Android version, both build revisions, route/transfer state, disconnect, and teardown.

### WAY-BUG-002

**Title.** The watch reboots on a Bluetooth-task stack canary during a navigation session.
**Current state.** High, Fixed. Verified 2026-12-04 on `hazard/speed-cameras`, flashed C152.
**Impact.** A session dies mid-transfer: the watch reboots and the phone loses the link, so route, basemap and hazard delivery all fail. Blocks hardware acceptance for WAY-001 and WAY-004.
**Setup.** C152 watch on COM3, integrated image from `hazard/speed-cameras` (camera glyph `55be33f` plus this session's hazard log line), host BLE tool `tools/ble_smoke_test.py` over a MediaTek Bluetooth adapter, serial captured with `tools/serial_log.py --port COM3`.
**Reproduction.** `python tools/ble_smoke_test.py --duration 30 --hazard` with the serial log running. Expected HELLO_ACK, ROUTE_READY, BASEMAP_READY and 1 Hz fixes. Observed in one run out of the first three: the host received nothing and reported `the session failed: disconnected`; the watch printed `[ble] central connected, ATT MTU 517`, then about 2.5 s later `Guru Meditation Error: Core 0 panic'ed (Unhandled debug exception)` with `Debug exception reason: Stack canary watchpoint triggered (BTC_TASK)`, then rebooted and advertised again.
**Evidence.** 2026-12-04, physical device. Failing run: serial capture with `coredump=task=BTC_TASK pc=0x40379fd2` and the host verdict `FAIL the watch never answered the HELLO`. Instrumented build: `uxTaskGetStackHighWaterMark(nullptr)` sampled in `NavApp::on_ble_frame` and printed from `on_tick` reported `[nav] ble task min free stack 72 units` for the whole session, hazard frames included. The base firmware's own `hwm=` values are in bytes, so that is 72 bytes of headroom.
**Diagnosis.** Confirmed: the Bluedroid task that runs the GATT callbacks ran out of stack. `NavApp::on_ble_frame` did frame parsing, model updates, `Serial.printf` and GATT notifications on that task, leaving 72 bytes; whether a session survived depended on which path a frame took.
**Next action.** None.
**Fix and retest.** `NavApp::on_ble_frame` now only copies the frame into a queue and `on_ble_event` only records the event; `NavApp::drain_pending()` processes both in `on_tick()` on the main task. The same measurement after the fix reported 768 units of headroom. Retest on the flashed final image: three consecutive sessions, each with a full alert, distance updates and clear, all passed with no panic.

## Debug sessions

### 2026-12-04 · Lifecycle migration

Imported the active paired-phone acceptance from the handoff. Existing binary TPATH commands and the optional local Casio portal are different protocols. Verify the Casio deployment separately before proposing a parser backport.

### 2026-12-04 · Hazard on the real watch, and the Bluetooth-task stack panic

- **Scope.** `hazard/speed-cameras` (camera glyph `55be33f` plus this session's changes), flashed C152 on COM3, host BLE tool, Windows host with a MediaTek Bluetooth adapter.
- **Result.** Flashed the integrated image and drove full sessions: HELLO_ACK att_mtu=517, route 115 points, basemap 64,709 bytes in 130 chunks, NAVIGATING. The watch logged the whole hazard lifecycle (`kind=1` at 120, 84, 48 and 12 m, then `kind=0`) and the geometry of the pill it laid out. One of the first three runs died on WAY-BUG-002; the fix raised the measured BLE-task headroom from 72 to 768 bytes and three consecutive sessions on the final image passed. Host suite: 12 passed, 0 failed, 1 skipped.
- **Handoff.** Android pairing and live hazard clearing from the phone still need a paired phone (WAY-BUG-001). The panel has no host-side capture, so the pill's appearance is still only checked in the simulator; the watch logs the geometry instead. The watch does not reset its cumulative ACK window when a central reconnects, so a new session starts against a stale `ack_seq`; the host tool tolerates it, but it is worth a look before the phone app depends on ACK timing.
