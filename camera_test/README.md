# MUSE camera test (ESP-IDF 5.5.6)

Standalone DVP capture diagnostic. Does not use Wi-Fi, MQTT, FPGA UART, or STM32.
Uses camera.c/h from supplied project (2).zip, removing the 6.1-only output_data_color_type field and invalidating a ready buffer before DMA reuse.
Assumes the reference board N16R8 (16 MB flash, octal PSRAM) and FPGA already programmed and powered. Check module marking if PSRAM initialization fails.

```powershell
$env:IDF_TARGET = "esp32s3"
idf.py --version
idf.py build
idf.py -p COM8 flash monitor
```

Look for FRAME logs, increasing sequence/frame count, and changing hashes when moving an object. A full byte count alone does not prove a valid image: IDF 5.5.6 reports the configured size for non-JPEG input. No-frame reports include sampled bus pin activity (not an oscilloscope measurement).

Source reviewed against IDF 5.5.6 headers, not compiled or tested on real hardware in this environment. No credentials included. Do not rewire with power on.
