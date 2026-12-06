# MUSE UART reliability patch

Based on uploaded `MUSE-main(1).zip`, archive commit 174f75441417e02ed8a9b94933c7051e5ae6fc9d. Observed: first request after reset sometimes capture timeout, sometimes uploaded image but no melody; next request works. Previous STM32 UART RX error counter reached 626. The exact physical root cause is not established.

## Changes

- `esp32/main/camera_upload.c`: UART RX pull-up, leading LF for resynchronization, checksum/rejected frame logs, HELLO/READY handshake with ESP-generated capture token, ACCEPTED and same-token duplicate suppression, UPLOAD_ACK and MELODY_ACK with up to four transmissions of the same frame. No repeated JPEG/MQTT upload for a duplicate CAPTURE under the active grant. No new AI requests caused by UART ACK retries. A lost ACK no longer implies a successful UART delivery in logs.
- `stm32/MUSE_Controller/Core/Src/muse_link.c`: per-trigger HELLO/READY, retry HELLO every 500 ms and CAPTURE every 1 s until accepted; retain existing FSM timeouts; ACK only accepted upload/melody, duplicate ACK without replay; leading LF, reset parser after RX loss; latch HAL error type and discard flagged bytes.
- `stm32/MUSE_Controller/Core/Src/stm32f4xx_hal_msp.c`: enable pull-up on PA10 RX in CubeMX USER CODE region. Existing TX/RX pins and 115200 8N1 retained.
- Backend, web, FPGA, camera acquisition, Gemini prompt, note format, IR trigger and ToF behavior are unchanged.

## Install (both boards required)

1. Stop backend and both debug/monitor sessions. Back up your local project. Extract the **overlay ZIP** at the project root (the directory containing `backend`, `esp32`, `stm32`, `fpga`), replace the three modified source files. Keep local `sdkconfig`, `netpie_credentials.h`, API credentials and existing build configuration. Full ZIP is a copy of the supplied source snapshot, not a copy of any later local changes.
2. In ESP-IDF terminal: `cd D:\Embedded\Robot\MUSE\esp32`; `idf.py -p COM8 build flash monitor` (substitute actual port). Wait for `MQTT image transport ready`. If needed stop monitor before reflashing.
3. In STM32CubeIDE, open existing MUSE_Controller project, Project > Clean, build Debug, flash or start Debug and press F8. Both firmware changes are mandatory; mixed protocol versions cannot communicate. No FPGA flash necessary.
4. Run the existing backend with your normal arguments. For the uploaded auto-mode version: `cd D:\Embedded\Robot\MUSE\backend`; `python muse_auto.py --max-images 3 --publish-melody`. Increase budget only if desired and restart backend after budget exhausted. If your actual local web workflow differs, keep it as-is.
5. Test after both boards idle and connected. Release IR before each trigger. Wait until STM32 `MUSE_IDLE` before next trigger.

## Expected ESP32 log sequence

`UART_READY` -> `UART_TX ACCEPTED` -> `CAPTURE token=...` -> `UPLOAD_OK` -> `UART_ACK UPLOAD_ACK` -> `MELODY_UART` -> `UART_ACK MELODY_ACK` -> `TRANSACTION_OK`.
`UART_RETRY` indicates a recovered or attempted recovery; `UART_ACK_TIMEOUT` identifies the missing confirmation. The old `MELODY_UART` log alone is not proof of receipt.

## STM32 Live Expressions

- `muse_state`, `muse_last_error`, `capture_count`, `muse_link_token`, `muse_link_frames`, `muse_link_rx_errors`, `muse_link_bad_frames`, `rx_drops` (existing)
- `muse_link_phase` (0 idle, 1 HELLO awaiting READY, 2 CAPTURE awaiting ACCEPTED, 3 accepted; phase 3 is retained after successful playback to ACK duplicates)
- `muse_link_retries`, `muse_link_ignored_frames`, `muse_link_tx_errors`, `muse_link_last_uart_error`, `muse_link_uart_error_mask` (new, cumulative from reset). UART error bits: 1 PE, 2 NE, 4 FE, 8 ORE; combinations possible. Counters are diagnostic events, not exact byte-loss counts.
- Avoid continuously reading USART SR/DR in debugger: peripheral register reads may affect flags.
- Normal successful transaction increases `muse_link_frames` by 2, not counting handshake/ACK duplicates. `muse_link_token` starts at 0 until READY provides the grant.

## Acceptance on real hardware (not yet executed)

- Cold start, then first and second trigger: image + sound, TRANSACTION_OK.
- Reset STM32 only when idle: first and second trigger both succeed.
- Reset ESP32 only when idle, wait for MQTT ready: first and second trigger both succeed.
- 10 consecutive rounds, no increase in RX errors, no duplicated image or melody playback due to retry. Use appropriate backend budget or test payload.
- If reset occurs *mid-transaction* after ACCEPTED, old work is not replayed automatically (prevents duplicate capture/AI). Existing bounded timeout recovers STM32 to IDLE, then a fresh IR trigger is required. ESP32 may finish/timeout old work before responding to the new handshake.
- If errors persist, check common ground, TX/RX continuity and signal quality. Pull-ups/retry improve resilience but do not fix a damaged connection. The root cause remains unverified.

## Host tests

`sh tests/uart_reliability/run.sh` (GCC-compatible C compiler). Runs actual STM32 link and FSM code against mocked UART/HAL/music, exercises handshake retry, partial-frame resync, capture retry, wrong token, duplicate upload, RX error recovery, duplicate melody without replay, next transaction, and timeout. Also checks original wire headers match. Not an embedded toolchain build or hardware test.

## Manual confirmation merge

For the merged confirmation workflow, follow `MUSE_CONFIRMATION_UPDATE.md` for installation and operation. The original patch description above is retained for history. Generation timeout is now 185 seconds (STM32) / 180 seconds (ESP32 post-upload wait); the original handshake, retry, ACK and transaction token implementation remains in use. Gemini is called only on web approval. Host regression now also checks the extended wait and token-matched cancellation via the existing ERROR path.
