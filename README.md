<div align="center">

# muse.

### AI-Powered Interactive Music Box

**See the world. Hear it differently.**

An embedded IoT instrument that turns camera images into original, playable melodies — with touchless capture, AI composition, and gesture-controlled tempo.

![STM32](https://img.shields.io/badge/STM32-F411RE-305443?style=flat-square) ![ESP32-S3](https://img.shields.io/badge/ESP32--S3-ESP--IDF-305443?style=flat-square) ![FPGA](https://img.shields.io/badge/FPGA-Tang%20Nano%204K-305443?style=flat-square) ![MQTT](https://img.shields.io/badge/IoT-NETPIE%20%2F%20MQTT-305443?style=flat-square) ![Python](https://img.shields.io/badge/Backend-Python%20%2F%20FastAPI-305443?style=flat-square) ![Gemini](https://img.shields.io/badge/AI-Gemini-305443?style=flat-square)

<img src="images/studio/pink-petal-pop.jpg" alt="MUSE Studio displaying the Pink Petal Pop composition, camera image and piano roll" width="850">

<sub>Actual MUSE Studio interface — a flower image transformed into a monophonic composition.</sub>

[Overview](#overview) · [Architecture](#system-architecture) · [Hardware](#hardware) · [Getting started](#getting-started) · [Results](#experimental-results)

</div>

---

## Overview

MUSE explores the relationship between vision and music. Instead of playing pre-recorded songs, it captures an image, asks a multimodal generative model to interpret its main subject, and transforms the model's structured musical output into sound on a physical instrument.

The system combines three programmable boards, a camera, proximity and distance sensors, an IoT message broker, and a local web studio. The STM32 handles physical interaction and timing, the ESP32-S3 handles image acquisition and networking, and the FPGA configures the camera and provides a live HDMI video pipeline. A Python backend connects the device to Gemini and translates musical decisions into hardware-compatible notes.

Developed as a final project for **Embedded System Laboratory, Department of Computer Engineering, Chulalongkorn University (Fall 2026)**.

### Features

- **Touchless capture:** trigger image acquisition using an infrared proximity sensor.
- **Camera pipeline:** acquire QVGA RGB565 frames and compress them into JPEG on the ESP32-S3; FPGA implements live HDMI preview.
- **Cloud communication:** transmit JPEG chunks and receive melody messages through NETPIE MQTT.
- **Human-in-the-loop:** review each captured image before sending it to Gemini; discard or let it expire without making an AI request.
- **AI composition:** generate original monophonic themes with title, mood, key, tempo and note events.
- **Physical playback:** convert notes into PWM frequencies and durations for a passive piezo buzzer.
- **Interactive tempo:** control playback speed by moving a hand in front of a Time-of-Flight sensor.
- **MUSE Studio:** inspect the captured image, musical explanation, piano roll, WAV preview and saved collection.
- **Reliable communication:** transaction tokens, checksums, acknowledgements, retries and duplicate suppression on the UART link.

## How it works

1. Bring a hand near the IR sensor while the system is idle.
2. STM32 initiates a token-matched capture transaction over UART.
3. ESP32-S3 obtains a complete camera frame, encodes JPEG and uploads chunks over MQTT.
4. The backend reassembles and validates the image, acknowledges receipt, and exposes it to MUSE Studio.
5. Review the image and choose **Generate music** within 60 seconds, or choose **Discard**.
6. Gemini returns a structured melody. The backend validates it, renders a WAV preview, and publishes compact playback data through NETPIE.
7. ESP32-S3 forwards the melody to STM32, which plays it through PWM. Moving a hand near the ToF sensor adjusts the physical playback tempo.
8. The composition remains available in the local collection after playback.

<p align="center">
  <img src="images/hardware/ir-interaction.jpg" width="35%" alt="Touchless capture interaction on the physical prototype">
  <img src="images/studio/image-confirmation.jpg" width="51%" alt="Image confirmation interface with Generate music and Discard controls">
</p>
<p align="center"><sub>Physical interaction and actual confirmation UI (camera preview redacted for public documentation).</sub></p>

## System architecture

<p align="center">
  <img src="images/diagrams/system-architecture.png" width="900" alt="System architecture showing STM32, ESP32-S3, FPGA, OV3660, NETPIE, backend, web studio and Gemini">
</p>

| Subsystem | Responsibilities |
| --- | --- |
| STM32F411RE | System state machine, IR input, ToF sensing, PWM music playback, status LED |
| ESP32-S3 | DVP camera acquisition, PSRAM/DMA buffers, JPEG encoding, Wi-Fi, MQTT, UART bridge |
| Tang Nano 4K | OV3660 initialization, camera clock, frame-buffer processing, HDMI/DVI video output |
| NETPIE | MQTT broker connecting ESP32-S3 with the Python backend |
| Python backend | Image reassembly, approval workflow, Gemini requests, output validation, WAV generation and persistence |
| MUSE Studio | Local browser interface, capture approval, composition visualization and collection |
| Gemini | Multimodal image interpretation and structured melody composition |

The camera's DVP bus is shared with the FPGA and tapped by the ESP32-S3 as inputs. ESP32-S3 does not retrieve the downsampled HDMI framebuffer. The architecture separates real-time physical control from networking and probabilistic AI generation.

## Hardware

<p align="center"><img src="images/hardware/muse-prototype.jpg" width="440" alt="Actual assembled MUSE breadboard prototype"></p>
<p align="center"><sub>Integrated prototype with STM32, ESP32-S3, Tang Nano 4K, camera, IR sensor, ToF sensor and buzzer.</sub></p>

| Component | Purpose |
| --- | --- |
| STM32 NUCLEO-F411RE | Main control and physical music engine |
| ESP32-S3 development board | Camera capture and network bridge; tested with 16 MB flash and 8 MB PSRAM |
| Sipeed Tang Nano 4K | FPGA camera initialization and display pipeline |
| OV3660 camera | 320 × 240 RGB565 image input |
| KY-032 IR sensor | Touchless capture trigger |
| VL53L1X ToF sensor | Hand-distance measurement for tempo control |
| KY-006 passive buzzer | Monophonic sound output via PWM |
| Status LED | Visual state indication |
| Breadboard, jumper wires, USB cables | Prototyping, power and programming |
| HDMI monitor (for video preview) | FPGA video output |

<table>
<tr><td align="center"><img src="images/hardware/stm32.jpg" width="260" alt="STM32 NUCLEO-F411RE"><br><b>STM32</b></td><td align="center"><img src="images/hardware/esp32-ir.jpg" width="260" alt="ESP32-S3 and IR sensor"><br><b>ESP32-S3 + IR</b></td></tr>
<tr><td align="center"><img src="images/hardware/fpga-camera.jpg" width="260" alt="Tang Nano 4K with OV3660 camera"><br><b>FPGA + Camera</b></td><td align="center"><img src="images/hardware/tof-buzzer.jpg" width="260" alt="VL53L1X and passive buzzer"><br><b>ToF + Buzzer</b></td></tr>
</table>

### Wiring reference

The following mapping is taken from the final firmware, not the earlier camera experiments. Connect grounds between boards; verify voltage compatibility and the actual board labels before powering the circuit. Power down before changing wiring.

| STM32 pin | Connected function |
| --- | --- |
| PB5 | IR sensor digital input (pull-up) |
| PB8 / PB9 | I2C1 SCL / SDA — VL53L1X |
| PA6 | TIM3_CH1 PWM — passive buzzer |
| PA5 | Status LED |
| PA9 (TX) | ESP32-S3 GPIO18 (RX) |
| PA10 (RX) | ESP32-S3 GPIO17 (TX) |
| GND | Common ground |

<img src="images/diagnostics/stm32-pinout.jpg" width="850" alt="Actual STM32CubeMX pin configuration">

**Camera DVP connections** (`esp32/main/camera.h`):

| Camera signal | Tang Nano header | ESP32-S3 GPIO |
| --- | --- | --- |
| D2 | 1-17 | 4 |
| D3 | 1-19 | 5 |
| D4 | 1-20 | 6 |
| D5 | 1-18 | 7 |
| D6 | 1-16 | 8 |
| D7 | 1-23 | 9 |
| D8 | 3-39 | 10 |
| D9 | 3-40 | 11 |
| PCLK | 3-41 | 12 |
| VSYNC | 3-43 | 13 |
| HREF | 3-42 | 14 |

FPGA drives the camera clock and configuration bus. Do not drive these DVP signals from ESP32-S3. For FPGA pin assignments refer to `fpga/cam_hdmi/pins.cst`.

## Technical implementation

### 1. STM32 — real-time control

The main controller implements a finite state machine and a non-blocking music engine. It reads sensors, processes UART data, updates the LED, and advances playback without blocking the main loop for the full duration of a note.

<p align="center"><img src="images/diagrams/state-machine.png" width="850" alt="IDLE CAPTURING GENERATING PLAYING ERROR state machine"></p>

| State | Function |
| --- | --- |
| `IDLE` | Await a debounced IR trigger |
| `CAPTURING` | Await successful image upload (60 s timeout) |
| `GENERATING` | Await user confirmation, AI generation and melody delivery (185 s timeout) |
| `PLAYING` | Play notes and apply tempo adjustment |
| `ERROR` | Recover to idle after 2 s |

The passive buzzer receives a PWM waveform from TIM3_CH1. The configured timer tick is 1 MHz; changing the auto-reload register changes the note frequency, while a roughly 50% duty cycle generates a square-wave tone.

The VL53L1X distance measurement is smoothed using an exponential moving average (alpha = 0.2). The physical playback speed varies from 2.0× at 50 mm to 1.0× at 250 mm and 0.5× at 450 mm. After 250 ms without valid in-zone distance, playback returns to its normal speed. The tempo changes note duration, not pitch.

### 2. FPGA — camera and video pipeline

<p align="center"><img src="images/diagrams/fpga-pipeline.png" width="530" alt="Camera frame downsampling, RGB332 frame buffer, scaling and HDMI output"></p>

The Verilog pipeline configures the OV3660 over SCCB, provides its clock, downsamples 320 × 240 RGB565 frames to 160 × 120 RGB332 and stores them in block RAM. This reduces the frame-buffer footprint from 153,600 to 19,200 bytes (87.5%). The framebuffer is then scaled to a 640 × 480 picture centered in a 720 × 480 at 60 Hz video output, with TMDS encoding. The final documentation shows the FPGA and camera hardware; no separate photograph of HDMI output is included.

### 3. ESP32-S3 — acquisition and transport

The camera driver uses three PSRAM-backed frame buffers and DMA, separating the frame being filled, the latest complete frame and the frame being read. JPEG encoding uses quality 80 and 4:2:0 subsampling. This greatly reduces the image payload relative to raw RGB565.

Each JPEG is split into 1,024-byte chunks, encoded with Base64, and packaged as JSON with the image ID, index, total chunk count, total byte size and FNV-1a checksum. The backend handles duplicate chunks, reconstructs the original byte stream, verifies integrity and decodes the JPEG before issuing an image acknowledgement.

| MQTT topic | Direction | Payload |
| --- | --- | --- |
| `@msg/muse/image/chunk` | ESP32 → Backend | Image chunks |
| `@msg/muse/image/ack` | Backend → ESP32 | Verified image acknowledgement |
| `@msg/muse/melody` | Backend → ESP32 | Playback data or cancellation |

MQTT uses QoS 1 for the transfer path. Broker acknowledgements and application-level image acknowledgements have different meanings. A broker ACK does not establish that the physical instrument has played the melody.

<p align="center"><img src="images/diagnostics/netpie-online.jpg" width="850" alt="NETPIE console with ESP32 and backend devices both online; identifiers removed"></p>

### 4. Reliable UART protocol

STM32 and ESP32-S3 communicate over UART at **115200 baud, 8N1**. A lightweight application protocol coordinates capture, upload and melody delivery using checksummed frames, transaction tokens, acknowledgement and retry logic.

```mermaid
sequenceDiagram
    participant S as STM32
    participant E as ESP32-S3
    participant B as Backend via NETPIE
    S->>E: HELLO
    E-->>S: READY + token
    S->>E: CAPTURE + token
    E-->>S: ACCEPTED
    E->>B: JPEG chunks
    B-->>E: IMAGE_ACK
    E-->>S: UPLOADED
    S->>E: UPLOAD_ACK
    Note over B: User approval + AI generation
    B-->>E: Melody
    E-->>S: MELODY
    S->>E: MELODY_ACK
    Note over S: Play melody via PWM
```

Token matching rejects stale transactions. Duplicate upload/melody notifications can be acknowledged without replaying the operation. Bounded timeouts and parser recovery protect against lost or malformed frames. For reset scenarios and acceptance tests, see `UART_RELIABILITY.md`.

### 5. Backend — approval and AI composition

<p align="center"><img src="images/diagrams/image-review-flow.png" width="600" alt="Image approval, AI generation, validation and cancellation flow"></p>

The FastAPI service and MQTT worker run in one process. Image receipt creates a pending review with a unique review ID, SHA-256 hash and immutable byte snapshot. Approval is required before an AI job can start. The server rejects duplicate or stale confirmations, limits active AI jobs to one, and uses a configurable per-process Gemini attempt budget.

The Gemini model configured in the final source snapshot is `gemini-3.8-flash`. Rather than generating raw audio, it produces structured musical events and metadata. The prompt emphasizes recognizable motifs, rhythmic variety, hooks and contrasting phrases suitable for a monophonic buzzer.

| Musical parameter | Design constraint |
| --- | --- |
| BPM | 70–140 |
| MIDI pitch | 60–84; 0 represents a rest |
| Tick values | 1, 2, 3, 4, 6, 8; 4 ticks = one quarter note |
| Prompt target | 28–32 events, 80–96 ticks, at least 20 pitched notes |
| Hardware bound | At most 32 events and 96 total ticks |

The backend validates the structured result and may trim an overlong melody to a playable prefix. It calculates `frequency_hz = round(440 × 2^((midi−69)/12))` for pitched notes; rests use 0 Hz. Note duration is derived from cumulative tick boundaries at `15000 / BPM` milliseconds per tick to avoid accumulated rounding error. The final payload contains frequency-duration pairs for STM32. WAV rendering uses the same musical events for browser playback; the browser WAV is not modified by the physical ToF tempo control.

## MUSE Studio

The local web application provides a camera review panel, composition details, piano-roll visualization, audio player and collection. It is built with HTML, CSS and JavaScript, served by the FastAPI backend.

### Generated compositions

<table>
<tr><td align="center"><img src="images/studio/sneaky-black-cat.jpg" width="440" alt="Sneaky Black Cat composition"><br><b>Sneaky Black Cat</b><br><sub>A minor · 124 BPM</sub></td><td align="center"><img src="images/studio/shoguns-midnight-snack.jpg" width="440" alt="Shogun's Midnight Snack composition"><br><b>Shogun's Midnight Snack</b><br><sub>D minor · 125 BPM</sub></td></tr>
</table>

### Music collection

<img src="images/studio/collection.jpg" width="900" alt="Actual MUSE Collection containing four saved compositions">

Each successful composition is stored locally under `backend/compositions/<image_id>/` with its source image, melody JSON, playback JSON and WAV preview. The collection can be browsed after restarting the backend.

## Repository structure

```text
MUSE/
├── stm32/MUSE_Controller/     # STM32CubeIDE project
│   └── Core/Src/             # main.c, muse_fsm.c, muse_link.c, music.c
├── esp32/                    # ESP-IDF firmware
│   └── main/                # camera, JPEG upload, UART, Wi-Fi, NETPIE
├── fpga/                     # Verilog designs, constraints, build flow
│   ├── cam_hdmi/             # Camera + HDMI design
│   └── rtl/                  # Shared modules
├── backend/                  # Python receiver, Gemini, FastAPI and tests
│   ├── muse_auto.py          # Interactive MQTT + web server
│   ├── gemini_music.py       # AI composition and audio rendering
│   ├── mqtt_image_receiver.py
│   ├── server.py
│   └── test_confirmation.py
├── web/                      # Studio and collection UI
├── camera_test/              # Camera diagnostics and experiments
├── tests/uart_reliability/   # Host-side UART regression
├── MUSE_CONFIRMATION_UPDATE.md
├── UART_RELIABILITY.md
├── images/                   # README images and diagrams
└── README.md
```

The tree shows the principal components, not every file or development backup.

## Getting started

The following instructions assume an existing compatible hardware setup. They are based on the final source snapshot and its setup notes; a fresh hardware build has not been performed as part of this README package.

### Prerequisites

- STM32CubeIDE / STM32CubeMX
- ESP-IDF v5.5.6 and its configured toolchain
- Tang Nano 4K FPGA toolchain (OSS CAD Suite, `make`, `openFPGALoader`)
- Python 3 and an Internet connection
- NETPIE project with separate ESP32 and backend devices that can exchange the required topics
- Gemini API key and access to a compatible multimodal model

### 1. Clone the repository

```bash
git clone https://github.com/Dollar-P/MUSE.git
cd MUSE
```

### 2. Prepare FPGA

From a shell with the FPGA toolchain installed, set `OSS` if the OSS CAD Suite binaries are not in the Makefile's default location. Build and program the camera/HDMI design:

```bash
cd fpga
make PROJ=cam_hdmi
make PROJ=cam_hdmi flash
cd ..
```

`load` programs volatile FPGA RAM, whereas `flash` persists the design across power cycles. The FPGA must initialize the camera for ESP32-S3 to capture frames.

### 3. Configure ESP32-S3

Open an ESP-IDF terminal, enter `esp32/`, and select the ESP32-S3 target. Create a local credential header from the example:

```powershell
cd esp32
idf.py set-target esp32s3
Copy-Item main/netpie_credentials.example.h main/netpie_credentials.h
idf.py menuconfig
```

- Set `NETPIE_CLIENT_ID`, `NETPIE_TOKEN` and broker URI in the local credential header.
- Configure the board's flash and octal PSRAM to match the actual hardware (the documented test board has 16 MB flash and 8 MB PSRAM).
- In `main/wifi_enterprise_main.c`, select personal Wi-Fi or enterprise Wi-Fi using `USE_PERSONAL_WIFI`. Replace any existing personal Wi-Fi credentials with local settings; preferably move credentials into an ignored local header or local configuration before committing changes.
- For enterprise Wi-Fi, set `USE_PERSONAL_WIFI` to 0, configure the correct EAP method and validate the server certificate. The original enterprise setup is documented in `esp32/README.md`; its earlier network proof-of-concept context is historical. Select PEAP for the previously tested ChulaWiFi setup. The default TLS selection may require local client certificate/key files; choose the appropriate method before building, even when using personal Wi-Fi.

Build and flash (change COM8 to your actual serial port):

```powershell
idf.py -p COM8 build flash monitor
```

Expected ready messages include `camera=OK; waiting for CAPTURE` and `MQTT image transport ready`. If capture times out, check FPGA initialization, DVP wiring and PSRAM configuration.

### 4. Flash STM32

Open `stm32/MUSE_Controller/` in STM32CubeIDE. Build and flash the project, then resume execution if using the debugger. STM32 and ESP32 firmware must use matching UART protocol versions. Verify the connection and common ground before operating the prototype.

### 5. Start MUSE Studio and the backend

Open a separate terminal in the `backend/` directory:

```powershell
python -m pip install fastapi uvicorn pillow "paho-mqtt>=2" google-genai
python muse_auto.py --max-images 3 --publish-melody
```

Enter the **backend's** NETPIE client ID, token and Gemini API key when prompted (or provide `GEMINI_API_KEY` through the environment). Do not commit them. Open **http://127.0.0.1:8000/** in a browser.

| Option | Meaning |
| --- | --- |
| `--max-images 3` | Allow three confirmed Gemini attempts in the current process (valid range 1–10) |
| `--publish-melody` | Enable playback delivery to physical hardware |
| `--model MODEL_ID` | Override the model configured in the source |
| `--port 8001` | Use an alternative local web port |

Restarting the backend resets the attempt budget, not the saved collection. Do not run a second image receiver or standalone web server alongside the integrated worker. The standalone `server:app` does not provide the interactive approval workflow.

### 6. Try a complete transaction

Wait until MQTT and the camera are ready. Release the IR sensor between triggers, capture an object, review it in the browser, and press **Generate music**. Listen to the buzzer and move a hand in front of the ToF sensor. Wait until STM32 returns to idle before triggering again. Test **Discard** separately and confirm that no AI job starts for the discarded image.

## Experimental results

The following results come from a recorded integration session on 6 December 2026 and the corresponding MUSE Studio screenshots. The session used a personal WPA2 Wi-Fi network.

| Composition | Input subject | Key | BPM | Events | Duration | AI latency | JPEG bytes | Chunks |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Pink Petal Pop | Pink flower on a phone screen | C major | 124 | 32 | 10.403 s | 25.676 s | 9,670 | 10 |
| Sneaky Black Cat | Black cat plush toy | A minor | 124 | 32 | 9.919 s | 22.373 s | 9,241 | 10 |
| Shogun's Midnight Snack | Japanese samurai illustration | D minor | 125 | 30 | 9.600 s | 12.542 s | 7,932 | 8 |

| Observed metric | Result |
| --- | ---: |
| Verified image receipts in recorded session | 5 |
| Cancelled captures | 2 |
| Successful confirmed AI generations | 3 / 3 |
| Successful broker acknowledgements for generated melodies | 3 / 3 |
| Mean AI latency (three compositions) | 20.20 s |
| Mean JPEG size (five received images) | 8,709.4 bytes |
| Reduction from 153,600-byte raw RGB565 frame | 94.33% |

These are descriptive results from a small integration session, not a statistical benchmark. AI latency excludes camera capture, upload, user review and physical playback. JPEG reduction compares raw frame bytes to JPEG bytes before Base64/JSON overhead. The provided backend logs establish receipt, generation and broker acknowledgement; they do not independently establish UART delivery or actual buzzer playback for every captured image.

## Testing

The repository includes offline tests for image confirmation and UART reliability.

```powershell
# From backend/
python -m pip install httpx
python -m unittest -v test_confirmation.py
```

```bash
# From repository root, in a GCC-compatible shell
sh tests/uart_reliability/run.sh
```

These exercise mocked AI/HAL paths, partial chunk receipt, stale reviews, cancellation, expiry, duplicate confirmation, handshake retries, invalid tokens, UART receive recovery and timeout handling. They are not a substitute for flashing the actual hardware and verifying repeated cold boots and physical playback. See the detailed engineering notes for the test scope.

## Limitations and security

- The prototype currently uses **unencrypted MQTT on TCP port 1883**. Use only non-sensitive test objects. Image approval prevents submission to Gemini before confirmation, but the image has already passed through NETPIE.
- Discard is not secure deletion: the latest JPEG may remain on local storage until overwritten.
- MUSE Studio is intentionally local to the host (`127.0.0.1`); it is not an authenticated, publicly hosted service.
- Gemini requests depend on Internet availability, model access and API quota/billing. The model identifier is recorded from the source and logs, not a guarantee of current API availability.
- Monophonic buzzer playback cannot reproduce chords or the timbre of a full musical instrument. Musical quality is subjective and not established by the three measured examples.
- UART recovery improves resilience but does not guarantee delivery under all electrical faults. Broker ACK is not proof of physical playback.
- Never commit `sdkconfig`, local credential headers, Wi-Fi passwords, API keys, private certificates or generated captures that contain personal information. If a secret has entered Git history, rotate it and remove it from the repository history as appropriate.

## References and engineering notes

- [MUSE source repository](https://github.com/Dollar-P/MUSE)
- [Manual image approval update](MUSE_CONFIRMATION_UPDATE.md)
- [UART reliability and acceptance tests](UART_RELIABILITY.md)
- [ESP32 Wi-Fi and NETPIE setup notes](esp32/README.md)
- [ESP-IDF documentation](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/)
- [NETPIE](https://netpie.io/)
- [Gemini API documentation](https://ai.google.dev/gemini-api/docs)

---

<div align="center">

**muse.** · Embedded Systems × Computer Networks × Generative AI

*From physical input to creative output.*

</div>
