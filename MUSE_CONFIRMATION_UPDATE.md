# MUSE — Manual image approval update

This merged update uses the supplied **MUSE-develop** archive (commit `cf31f223bf5eec4f911473c986db0acef560017e`) as its base and ports the manual approval feature from the previous confirmation ZIP. It preserves HELLO/READY, ACCEPTED, UPLOAD_ACK, MELODY_ACK, token matching, retry, duplicate suppression and UART RX recovery. STM32 `muse_link.c`, `stm32f4xx_hal_msp.c` and both wire headers are byte-for-byte unchanged from MUSE-develop. ESP32 `camera_upload.c` retains the new reliability code; only ID-matched cancellation and the post-upload wait are added. The old ESP32 implementation is not restored. Music prompt, full visual redesign, IR countdown and FPGA are unchanged.

## Installation (Windows)

1. Stop old `muse_auto.py`, `mqtt_image_receiver.py`, and standalone `uvicorn` processes. Back up the local repository and its configuration. Extract this ZIP **into the existing MUSE project root**; it contains root-level project files (not an extra MUSE directory). Overwrite matching files. Keep your `.git`, local credentials, `sdkconfig`, generated gallery and existing untracked files. Do not delete your existing project first.
2. Rebuild and flash both STM32 and ESP32-S3 using your existing hardware configuration. STM32's generation timeout is now 185 seconds; ESP32's post-upload wait is 180 seconds. ESP32 recognizes an ID-matched cancel packet and sends the existing UART ERROR status; STM32 then recovers to idle after its existing 2-second error recovery. FPGA is unchanged. Without new firmware, physical playback may time out after the original 55 seconds and discard will not immediately release the device.
3. Open PowerShell at the existing `MUSE/backend` directory. If dependencies are missing:

   ```powershell
   python -m pip install fastapi uvicorn pillow "paho-mqtt>=2" google-genai
   ```

4. Start the combined MQTT worker + local web server (one terminal, no separate uvicorn):

   ```powershell
   python muse_auto.py --max-images 3 --publish-melody
   ```

   Enter your existing NETPIE Backend Client ID, token, and Gemini key (or set `GEMINI_API_KEY`). Open http://127.0.0.1:8000/ in your browser. The optional `--port 8001` changes the local port. The server is deliberately loopback-only and uses one process. `uvicorn server:app` on its own is a read-only studio for old compositions and does not support confirmation. Do not run the original image receiver or manual Gemini generator in parallel with interactive mode.

## Behavior

- IR capture and MQTT transfer are unchanged. When all JPEG chunks validate, the backend sends the existing image ACK and exposes the exact immutable JPEG bytes through `/api/captures/{review_id}/image`.
- Review the picture and press **Generate music** within 60 seconds. That is the only path from interactive receipt to an AI job. A pending image does not count toward the API attempt budget. The button is disabled until the actual preview has loaded.
- Confirmation uses the unique per-review ID and SHA-256. A newer capture invalidates an older pending review, even if images have identical pixels. Concurrent duplicate confirmations are rejected. The worker consumes the same byte snapshot that the browser preview served.
- **Discard** or expiry does not call Gemini. Backend publishes an ID-matched cancellation packet on the existing melody topic to release hardware. Discard is not secure deletion: the existing `backend/latest.jpg` is retained locally until overwritten; completed compositions remain in their existing gallery. Capture again after hardware recovers. Cancellation uses the existing token-matched UART ERROR frame, which is not itself ACKed/retried; if MQTT cancellation or the ERROR frame is lost, the hardware falls back to its bounded timeout.
- Successful generation saves the existing WAV/JSON/source-image artifacts and optionally publishes the existing melody packet to hardware. A broker ACK is not proof of physical playback. If MQTT delivery fails, the browser composition remains available. Generation errors are shown without an application-level retry; a confirmed failed attempt still counts. Restart to reset the attempt budget and pending review; previous saved compositions persist. An in-flight generation may complete while shutting down.
- A maximum of one AI job is active. A pending newer capture may be previewed while an earlier approved job runs but cannot be confirmed until that job completes. Expired reviews are never submitted.
- Network remains the existing unencrypted MQTT port 1883 test configuration. Use non-personal objects only; no cloud web hosting or authentication is added. The web server is local to your PC. Images already travel through NETPIE before web approval; approval controls **Gemini** submission only.

## Offline verification

From `backend`:

```powershell
python -m pip install httpx
python -m unittest -v test_confirmation.py
```

All six tests passed in the preparation environment: partial transfer, no AI before confirmation, exact approved JPEG bytes and composition output, superseded capture/discard, expiry/budget, concurrent confirmation, and invalid hash/cross-origin/read-only rejection. Python compile checks and `node --check web/app.js` passed. Tests use a fake generator and feed actual MQTT-format JPEG chunks into the receiver; no live NETPIE, paid Gemini request, physical STM32/ESP32 or firmware build was performed. The original STM32 host UART regression also passes, extended with a 65-second review/generation delay (beyond the old timeout), stale ERROR rejection, matching ERROR recovery, and generation timeout. Both wire headers match. The firmware changes must be compiled/flashed and the full device flow tested locally. The first transaction after boot is not independently verified on real hardware by these tests.

Suggested manual verification: capture -> preview -> check terminal has no `AI_START` -> discard -> capture again -> confirm -> check `AI_START` once and playback -> test expiry. The 60-second review window is distinct from the future 3-2-1 pre-capture countdown, which is not implemented here.

For cold-boot acceptance, see also `UART_RELIABILITY.md`. On the first confirmed capture expect `UART_READY`, `ACCEPTED`, `UPLOAD_ACK`, then after confirmation `MELODY_ACK` and `TRANSACTION_OK`. For discard expect `REVIEW_CANCELLED` and recovery to IDLE; repeat capture after recovery. Test both boards cold boot and each board reset independently while idle.
