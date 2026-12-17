# Design: event-driven client detection

Status: design only, nothing implemented (15/12/2026). Source of the backlog item "Next, early" in `NOTE.md`.
Sources checked on the patched tree (`src/`, patches 0001-0041); line numbers can move.

## 1. Goal and non-goals

**Goal.** A device that joins or leaves a Wi-Fi network of the repeater is reported within about 1 s, instead of
up to 30 s later (the `health_tick()` round).

**Non-goals.**
- No change to the 30 s supervision round: LEDs, history, group announcements, uplink watchdog, resource checks stay on `health_tick()`.
- No change to the web API (`wifi_ui_get_clients`, `CGI_wifi_clients`) and no new configuration key (no `cfg_id.h` index used).
- No change to the Wi-Fi behaviour: the hook only observes.

## 2. Current behaviour (what is changed)

- `init/health.c`, `health_tick()`, called every 30 s by the sched thread (`init/sched.c`, `cyg_thread_delay(3000)`, then `health_tick()`).
- Client list read from the driver only there: `health_clients()` (`init/health.c` ~272) calls `wifi_ui_get_clients()`
  (`drivers/Jedi_7628/embedded/os/ecos/ap_ioctl.c` ~309). That function takes `pAd->MacTabLock`.
- Join/leave is decided by comparing two snapshots (`prev`, `prev_new`, `nprev`); a client that joins and leaves inside one round is
  invisible, which is why `health_client_rejoined()` (3 s margin) and the "seen briefly" line exist.

## 3. Driver hook: what already exists

The driver already names the events; they are compiled out in our build.

- `drivers/Jedi_7628/embedded/include/rtmp_def.h` ~2199: `RTMPSendWirelessEvent(...)` is a real call only under `#ifdef SYSTEM_LOG_SUPPORT`;
  otherwise it is an **empty macro** (~2207). `SYSTEM_LOG_SUPPORT` is not defined in our build.
- `drivers/Jedi_7628/embedded/ap/ap.h` ~252: `ApLogEvent` is an empty macro too.
- Do **not** define `SYSTEM_LOG_SUPPORT` for this work: `ApLogEvent` (`ap/ap.c` ~1725) would then print every event with
  `DBGPRINT_RAW` (serial and telnet) and fill a fixed table (`MAX_NUM_OF_EVENT`) that is never drained.

Event flags and call sites relevant to clients (`RTMPSendWirelessEvent(pAd, flag, addr, wdev_idx, rssi)`):

| Meaning | Flag (rtmp_def.h) | Call site |
|---|---|---|
| joined (association accepted) | `IW_ASSOC_EVENT_FLAG` 0x0200 | `ap/ap_assoc.c` ~1579, in `ap_cmm_peer_assoc_req_action()` |
| left, peer request | `IW_DISASSOC_EVENT_FLAG` 0x0201 | `ap/ap_assoc.c` ~1893, `APPeerDisassocReqAction()` |
| left, kicked by the AP | `IW_DISASSOC_EVENT_FLAG` | `ap/ap_assoc.c` ~1983, `APMlmeKickOutSta()` |
| left, deauthentication | `IW_DEAUTH_EVENT_FLAG` | `ap/ap_auth.c` ~86 and ~161; `common/cmm_wpa.c` ~2219 |
| left, aged out (inactive) | `IW_AGEOUT_EVENT_FLAG` | `ap/ap.c` ~1331; `ap/ap_qload.c` ~153 |
| refused: auth challenge | `IW_AUTH_REJECT_CHALLENGE_FAILURE` | `ap/ap_auth.c` ~595 (not a join; ignore for now) |

**The aging path (`ap.c` ~1331) is mandatory**: a client that walks away is removed by aging, not by a deauth frame.
Without it, "left" would still be late.

**Refusals are also events.** `IW_MAC_FILTER_LIST_EVENT_FLAG` is sent when the device access list refuses a client:
`ap/ap_auth.c` ~414 (auth, then `APPeerAuthSimpleRspGenAndSend` with `MLME_UNSPECIFY_FAIL`) and `ap/ap_assoc.c` ~1200 (assoc).
It is not a join or a leave, but the hook should pass it to the watch thread as a third kind ("refused", with the MAC), so that a
blocked device appears in the log. Today, in our build, a refusal is silent (empty macro). Lists and the decision are in section 9.

Not used: `IW_STA_MODE_EVENT_FLAG`, WPS, key and Michael MIC events (they are not joins or leaves). The MIC failure of message 2 of the 4-way handshake (the source of "Wrong Wi-Fi password" in `cmm_wpa.c`) is also dropped by the macro; it is a candidate for the listener as an authentication event (open question 7).

## 9. Access lists (context for "refused")

- The device list is in `init/wifi_acl.c` (page: Network > Devices): one entry per MAC, `X` = default / `A` allowed / `B` blocked,
  optional networks (`nets`), stored in `SYS_DEV1..8`. `SYS_WIFI_ALLOWNET` makes some networks open only to allowed devices.
- It is applied to the driver by `wlan_apply_runtime` (`init/lan_start.c`) without a restart. The driver checks it in
  `ApCheckAccessControlList()` during authentication (`ap/ap_auth.c` ~405). Blocked clients already connected are rechecked when
  the list changes (`CLAUDE.md`: the access lists recheck connected clients on each change).
- Limits: it is a Wi-Fi-level check on the MAC address, so it does not cover the Ethernet port and it is not security (a MAC can be
  changed by the client). It blocks joining, not traffic of a device that is already on another network.

## 4. Proposed hook (patch 0042, driver side)

### 4.1 Build switch
- A new switch, named `WIFI_UI_CLIENT_EVENTS` (default 1 for the ra305x build), passed with `-D` from `ra305x_ap_adv/ra305x_router/Makefile`
  (CFLAGS, next to `-DCONFIG_AP_SUPPORT`) or set in the driver header. Off means the exact current behaviour.
- In `rtmp_def.h`, a new branch before the empty `#else`:
  ```c
  #if defined(WIFI_UI_CLIENT_EVENTS)
  #define RTMPSendWirelessEvent(__pAd, __Event_flag, __pAddr, __BssIdx, __Rssi) \
      lvwr_client_event((__Event_flag), (__pAddr))
  #elif ...existing...
  ```
  `lvwr_client_event` filters on the flag, so the other ~60 call sites cost one comparison each. Wsc and MIC events are dropped there.

### 4.2 Hook contract (the critical part)
The hook runs inside the driver's own paths (MLME task, auth/assoc handling, aging). Therefore it must:
- **not take any lock**: `MacTabLock` is taken by `wifi_ui_get_clients()`, and the caller may already hold it; taking it here can deadlock;
- **not call** `wifi_ui_get_clients`, `diag_printf`, `malloc`, or anything that sleeps;
- **copy and signal only**: `struct lvwr_client_evt { unsigned char mac[6]; unsigned char kind; unsigned int when; }`,
  a ring of 16 entries (`LVWR_CLIENT_EVT_RING`), a `head` index and a `dropped` counter; then `cyg_semaphore_post()`.
- `when` = `uptime_s()`-equivalent tick, not wall-clock.

Open check before coding: `cyg_semaphore_post()` from a DSR is allowed by eCos. `mcu/andes_core.c` ~669 warns about
`cyg_semaphore_wait()` in a DSR, not about `post`. Confirm in the eCos kernel docs for our version and whether the
disassociation paths run in DSR context.

### 4.3 Placement
- `drivers/Jedi_7628/embedded/os/ecos/` (the driver's eCos glue, next to `ap_ioctl.c`): the ring, the semaphore, `lvwr_client_event()`.
- The header for the watch thread: `include/client_events.h` in our tree (shared by the driver glue and `init/`), with the struct
  and the accessor `lvwr_client_evt_pop()`. Keep the driver's include path simple: the driver already includes `rt_config.h` and `wifi_clients.h`-style shared headers.

## 5. Watch thread (patch 0043, router side)

### 5.1 Where and how
- New file `init/client_watch.c`, started from the same place as the other threads (`init/main.c` or `init/sched.c`; follow the existing pattern).
- Stack: 8 KB, like `sched`/`syslog` (see the thread-stack note in `README.md`: the 3 KB `sched` stack overflowed). Measure with the existing
  stack-measure in `health_resources()`.
- Priority: below the network threads and above the idle thread; pick it next to `httpd` and document it in `NOTE.md`.

### 5.2 Loop
1. `cyg_semaphore_timed_wait()` with a 30 s timeout (safety: a missed post still gets a refresh; the 30 s round remains the
   fallback).
2. Drain the ring under `interrupts off` (or with a tiny spinlock-free copy protocol: the producer only advances `head`).
3. **Debounce**: after the first event, wait 500 ms and drain again, so a burst (for example reassociation storms) is one refresh.
4. Call `wifi_ui_get_clients(ra0...)` for each Wi-Fi network (same device list as `health_clients()`).
5. Compare with the thread's own cache of the last list (MAC, `connected` seconds). Emit events:
   - **joined**: MAC in the new list, not in the cache → `health_event("Client joined: ...")` (same text format as `health_client_event()`, so the existing `logNoise` filters and the page keep working).
   - **left**: MAC in the cache, not in the new list → `Client left: ...`.
   - **rejoined** (within one interval): MAC present in both, but `connected` is smaller than the time since the last refresh → `Client joined` + `Client left`, or the existing "seen briefly" line.
6. **Removal race**: a disassoc event can arrive before the driver removes the entry. If an event's MAC is still in the list after the debounce,
   schedule one more refresh 1 s later. Give up after two tries; the 30 s fallback catches the rest.

### 5.3 Ownership and avoiding duplicates
- After this change, `health_clients()` must **not** emit join/leave lines when the watch thread is active; otherwise every event is logged twice.
  Decision: the watch thread owns join/leave text and the "seen briefly" line; `health_clients()` keeps `led_clients`, the history samples and the
  group announcement snapshot.
- Single writer rule: `led_clients` is written only by `health_clients()`. The watch thread keeps its own counter for its own text.
- The `prev*` arrays in `health_clients()` remain for the LED and group logic; they are no longer the source of events.

### 5.4 Counters and visibility
- Ring overflow: `dropped` is incremented by the producer; the watch thread emits `"client events dropped: N"` once per occurrence batch (rate-limited like the other health events).
- The page is unchanged: it still reads `wifi_ui_get_clients` directly.

## 6. Test plan

### 6.1 Host tests (no device)
- New `tools/client_watch_test.c`, built by `tools/test_wifi_ui.py` with `-DCLIENT_WATCH_HOST_TEST`, using a fake driver list and a fake ring:
  - burst coalescing (N events inside 500 ms → one refresh);
  - join, leave, rejoin within one interval (the `connected` counter reset);
  - ring overflow increments `dropped` and never blocks the producer;
  - a leave event whose MAC is still listed gets exactly one retry at +1 s, then stops;
  - no duplicate text when `health_clients()` and the watch thread run on the same snapshot.
- `health_flow_test.c` and `health_brief_test.c`: update the expectations for the new ownership (the test must state which thread emits join/leave).
- Driver-side glue: a host test for the ring (`lvwr_client_event` filter, wrap-around, `dropped`).
- Both boards: run the suite with `BOARD_LV_WR01M` 1 and 0 (as in patch 0039). Both must pass 91+ PASS.
- `tools/js_scope_check.js` and `logNoise` in `index.js`: check the new strings against the page filters (CLAUDE.md rule).

### 6.2 Device tests (test unit `.251` only, RAM first)
- Test in RAM (`CLAUDE.md`, "Test in RAM"): save settings first (a save restarts into the flash image).
- Join latency: connect a phone to ra0 and to ra1; the "Client joined" line must appear within about 2 s of association (serial log timestamp).
- Leave latency: switch Wi-Fi off on the phone (deauth) and walk out of range (aging). Both must produce "Client left" within about 5 s
  (aging has its own timeout, so the real bound is the driver's, not ours).
- 50 join/leave cycles in a loop: no lost events beyond `dropped`, no stall, no `Except` on the serial console.
- `os` > `cpuload` and `mbuf` ("Failed to get") before and after: no regression.
- Thread stack: `health_resources()` reports the new thread's peak; it must stay below its limit with margin.
- Reconnection storm (drop the uplink for a minute): the watch thread must not flood the log (rate limit) and the uplink watchdog must be unaffected.
- Stop criteria: any exception, any missing event in 50 cycles, or `mbuf` failures appearing.

## 7. Patch layout and documentation

- `0042-client-events-driver.patch`: `rtmp_def.h`, `os/ecos/` glue, `include/client_events.h`, Makefile flag, host test of the ring.
- `0043-client-events-watch.patch`: `init/client_watch.c`, `init/health.c` (ownership change), thread start, `tools/client_watch_test.c`, test expectations.
- Each patch: a row in `patches/README.md`. Version bump in `version.h` only when released (not per patch).
- Update `NOTE.md`: remove the backlog item when released; note the measured join/leave latency in `notes/<version>.md`.

## 8. Open questions (to settle before coding)

1. `cyg_semaphore_post()` from the driver's DSR and tasks: allowed in our eCos version? (check the kernel docs in `packages/kernel`).
2. Is `APMlmeKickOutSta()` ever called with `MacTabLock` held? (read the callers; if yes, the hook is still safe because it takes no lock).
3. Which thread runs the MLME and aging code (`ap/ap.c` aging timer): a cyg thread or a DSR? This sets the hook's constraints.
4. Watch-thread priority and stack: decide with the existing threads' priorities.
5. Keep the "seen briefly" line in the watch thread, or drop it now that events are real-time? (Recommended: keep, rate-limited.)
6. Build naming: `WIFI_UI_CLIENT_EVENTS`, in the same family as `WIFI_UI_*` in `wifi_clients.h` (decided in this draft; confirm).
7. Authentication events: should the listener also carry the failed handshakes (MIC failure of message 2, today shown as "Wrong Wi-Fi password") and their result, in addition to joins, leaves and refusals? If yes, the payload needs the message number and the outcome, and the "Wrong Wi-Fi password" wording and its limiter (`init/wpa_fail.c`) move into the same path. Not decided; the events list would show the failures next to the joins.
