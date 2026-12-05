# ESP32-S3 Network — ChulaWiFi & NETPIE

Network Proof of Concept สำหรับโปรเจกต์ Human-Following Robot โดยใช้ ESP32-S3 และ ESP-IDF v5.5.6 เชื่อมต่อ ChulaWiFi (WPA2-Enterprise) และ NETPIE ผ่าน MQTT

คู่มือนี้สำหรับสมาชิกทีมที่ต้องการ Clone โปรเจกต์ไปตั้งค่าและทดสอบบนบอร์ดของตนเองบน Windows + VS Code โดยไม่ต้องใช้บัญชี CUNET ของผู้พัฒนาเดิม

> **ขอบเขต:** ทดสอบการเชื่อมต่อ Wi-Fi, DHCP และ MQTT Authentication สำเร็จแล้ว ยังไม่ได้ออกแบบ Communication Protocol, Topic, Payload หรือระบบควบคุมหุ่นยนต์ ไม่ต้องติดตั้ง MQTTX, Arduino IDE หรือสร้าง Dashboard เพื่อทำตามคู่มือนี้

## สารบัญ

- [1. Architecture](#1-architecture)
- [2. เตรียมอุปกรณ์และโปรแกรม](#2-เตรียมอุปกรณ์และโปรแกรม)
- [3. Clone และเปิดโปรเจกต์](#3-clone-และเปิดโปรเจกต์)
- [4. เตรียม CA Certificate](#4-เตรียม-ca-certificate)
- [5. ตั้งค่า ChulaWiFi](#5-ตั้งค่า-chulawifi)
- [6. ตั้งค่า NETPIE](#6-ตั้งค่า-netpie)
- [7. ตรวจสอบไฟล์และ Build](#7-ตรวจสอบไฟล์และ-build)
- [8. Flash และ Monitor](#8-flash-และ-monitor)
- [9. ตรวจสอบผลการเชื่อมต่อ](#9-ตรวจสอบผลการเชื่อมต่อ)
- [10. Troubleshooting](#10-troubleshooting)
- [11. การทำงานของ Source Code](#11-การทำงานของ-source-code)
- [12. Security และ Git](#12-security-และ-git)
- [13. สถานะและข้อจำกัด](#13-สถานะและข้อจำกัด)

## 1. Architecture

```mermaid
flowchart TD
    A[ESP32-S3 Boot] --> B[ChulaWiFi: WPA2-Enterprise / PEAP]
    B --> C[DHCP: Obtain IP Address]
    C --> D[IP_EVENT_STA_GOT_IP]
    D --> E[netpie_start]
    E --> F[ESP-MQTT Client: TCP 1883]
    F --> G[NETPIE MQTT Broker]
    G --> H[MQTT_EVENT_CONNECTED]
```

ChulaWiFi เป็นเครือข่ายที่ทำให้บอร์ดเข้าถึง Internet ส่วน MQTT เป็นโปรโตคอลสำหรับเชื่อมต่อกับ NETPIE ซึ่งเป็น IoT Platform บอร์ดจะเริ่ม MQTT หลังจากได้รับ IP Address เท่านั้น

## 2. เตรียมอุปกรณ์และโปรแกรม

### Hardware

- ESP32-S3 Development Board
- สาย USB ที่ส่งข้อมูลได้ (ไม่ใช่สายชาร์จอย่างเดียว)
- คอมพิวเตอร์ Windows
- อยู่ในพื้นที่ที่รับสัญญาณ ChulaWiFi ย่าน 2.4 GHz ได้

ไม่ต้องต่อ Sensor, Motor หรือ Breadboard เพื่อทดสอบ Network Baseline

### Software

1. ติดตั้ง [Git for Windows](https://git-scm.com/download/win)
2. ติดตั้ง [Visual Studio Code](https://code.visualstudio.com/)
3. เปิด VS Code → Extensions (`Ctrl+Shift+X`) → ค้นหา `ESP-IDF` จาก Espressif Systems → Install
4. เปิด Command Palette (`Ctrl+Shift+P`) แล้วเลือก `ESP-IDF: Open ESP-IDF Installation Manager` หากใช้ Extension รุ่นเก่าที่ไม่มีคำสั่งนี้ ให้ใช้เมนู Setup/Configure ESP-IDF Extension ของรุ่นนั้น หรือทำตาม [คู่มือการติดตั้งทางการ](https://docs.espressif.com/projects/vscode-esp-idf-extension/en/latest/installation.html)
5. เลือกติดตั้ง ESP-IDF **v5.5.6** พร้อม toolchain และ Python environment ตาม installer
6. เลือก ESP-IDF installation ดังกล่าวสำหรับ workspace (หากมีหลายเวอร์ชัน) แล้วเปิด `ESP-IDF: Open ESP-IDF Terminal` หรือ ESP-IDF PowerShell ที่ installer จัดให้
7. ตรวจสอบเวอร์ชัน:

```powershell
idf.py --version
git --version
```

ควรเห็น `ESP-IDF v5.5.6` หากไม่พบ `idf.py` ให้เปิด Terminal ของ ESP-IDF แทน PowerShell ปกติ

### Accounts

- บัญชี CUNET ของตนเองที่สามารถเข้า ChulaWiFi ได้
- บัญชี NETPIE ที่สามารถสร้างหรือเข้าถึง Device ของทีมได้

## 3. Clone และเปิดโปรเจกต์

เปิด ESP-IDF Terminal ในตำแหน่งที่ต้องการเก็บโปรเจกต์ แล้วรัน:

```powershell
git clone https://github.com/Dollar-P/esp32s3-network.git
cd esp32s3-network
code .
```

หาก `code .` ใช้ไม่ได้ ให้เปิดโฟลเดอร์ด้วย File → Open Folder ใน VS Code แทน

เปิด ESP-IDF Terminal ภายในโฟลเดอร์โปรเจกต์ ตรวจสอบว่ามี `CMakeLists.txt` ที่ root แล้วกำหนด target:

```powershell
idf.py set-target esp32s3
```

ทำขั้นตอนนี้ก่อนกรอก Credentials เพราะ `set-target` อาจสร้าง `sdkconfig` ใหม่

### Project Structure

```text
esp32s3-network/
├── main/
│   ├── wifi_enterprise_main.c
│   ├── netpie.c
│   ├── netpie.h
│   ├── netpie_credentials.example.h
│   ├── netpie_credentials.h          # สร้างเอง, local only
│   ├── CMakeLists.txt
│   ├── Kconfig.projbuild
│   └── ca.pem                        # CA Certificate ของ ChulaWiFi
├── CMakeLists.txt
├── sdkconfig                         # สร้างจาก menuconfig, local only
├── sdkconfig.defaults                 # ถ้ามี ต้องไม่มี Credentials
├── build/                            # สร้างจาก build, local only
├── .gitignore
└── README.md
```

Source Code ดัดแปลงจาก ESP-IDF example `examples/wifi/wifi_enterprise` โดยเพิ่ม NETPIE module เข้าไป โครงสร้างข้างต้นแสดงเฉพาะไฟล์หลัก ไม่ใช่รายการไฟล์ทั้งหมดของ repository

## 4. เตรียม CA Certificate

ChulaWiFi ใช้ Enterprise Authentication ซึ่งมีการตรวจสอบ Certificate ของ Authentication Server แตกต่างจาก Wi-Fi บ้านที่ใช้รหัสผ่านร่วมกัน

Baseline ที่ทดสอบสำเร็จใช้ CA ของจุฬาฯ โดยฝังไว้ใน `main/ca.pem` และเปิด Server Certificate Validation

### กรณีมี `main/ca.pem` อยู่แล้ว

ตรวจสอบว่าเป็น CA ที่ได้รับจากจุฬาฯ ไม่ใช่ CA ตัวอย่างของ Espressif หากถูกต้องแล้ว ไม่ต้องสร้างใหม่

### กรณีไม่มี CA หรือยังเป็นไฟล์ตัวอย่าง

1. ดาวน์โหลด CA Certificate จากแหล่งทางการของจุฬาฯ: [wifiitchulaacth.cer](https://downloads.it.chula.ac.th/downloads/wifiitchulaacth.cer)
2. วางไฟล์ `wifiitchulaacth.cer` ใน `main/` ชั่วคราว
3. เปิด ESP-IDF Terminal จาก root ของโปรเจกต์ แล้วตรวจสอบว่ามี OpenSSL:

```powershell
openssl version
```

หากไม่พบคำสั่ง ให้ใช้ OpenSSL ที่มีใน Git Bash (ถ้ามี) หรือติดตั้ง OpenSSL จากแหล่งที่เชื่อถือได้ก่อน

4. แปลง DER เป็น PEM:

```powershell
openssl x509 -inform DER -in main/wifiitchulaacth.cer -out main/ca.pem
```

หากไฟล์ `.cer` เป็น PEM อยู่แล้ว ให้ใช้คำสั่งนี้แทน:

```powershell
openssl x509 -inform PEM -in main/wifiitchulaacth.cer -out main/ca.pem
```

5. ตรวจสอบ certificate:

```powershell
openssl x509 -in main/ca.pem -noout -subject -issuer -dates -fingerprint -sha256
```

Certificate ที่ใช้ใน baseline เดิมมี CN เป็น `wifi.it.chula.ac.th` และเป็น self-signed certificate โดยข้อมูลจากการทดสอบเดิมระบุวันหมดอายุ 18 มกราคม 2030 หากจุฬาฯ ออก Certificate ใหม่ ให้ยึดใบรับรองล่าสุดที่ตรวจสอบกับแหล่งทางการได้ ไม่ควรอาศัย CN หรือวันหมดอายุอย่างเดียวในการยืนยันความน่าเชื่อถือ

ไฟล์ PEM ควรมีรูปแบบ:

```text
-----BEGIN CERTIFICATE-----
... certificate content ...
-----END CERTIFICATE-----
```

`ca.pem` เป็น public certificate ไม่ใช่ Private Key ส่วน `client.crt` และ `client.key` สำหรับ EAP-TLS ไม่จำเป็นสำหรับ PEAP ที่ใช้ในโปรเจกต์นี้

## 5. ตั้งค่า ChulaWiFi

นี่คือค่าที่ใช้กับ baseline ที่เชื่อมต่อสำเร็จบน ESP-IDF v5.5.6 ไม่ใช่ค่า default ของ ESP-IDF example

### 5.1 เปิด Menuconfig

```powershell
idf.py menuconfig
```

ใช้ปุ่มลูกศรเพื่อเลื่อน, Enter เพื่อเข้าเมนู, Space เพื่อเปิด/ปิดตัวเลือก และ `S` เพื่อ Save (หรือใช้ปุ่มที่แสดงบนหน้าจอ) กด `Esc` เพื่อย้อนกลับ หากหา option ไม่พบให้ใช้ `/` ค้นหาชื่อ Kconfig symbol

### 5.2 Example Configuration

เข้าเมนู `Example Configuration` แล้วตั้งค่าตามนี้:

| Menuconfig option | ค่า |
| --- | --- |
| WiFi SSID | `ChulaWiFi` |
| Enterprise configuration to be used | `WPA2_ENT` |
| Validate server | เปิด `[ * ]` |
| EAP method for the example to use | `PEAP` |
| EAP ID | CUNET username ของตนเอง |
| EAP USERNAME | CUNET username ของตนเอง (ค่าเดียวกับ EAP ID ใน baseline) |
| EAP PASSWORD | รหัสผ่าน CUNET ของตนเอง |
| Use default cert bundle | ปิด `[ ]` |
| Enable server certificate domain validation | ปิด `[ ]` เฉพาะ baseline ที่ใช้ Internal TLS (ดูข้อจำกัดด้านล่าง) |

ใช้ username รูปแบบเดียวกับบัญชีที่ใช้เข้า ChulaWiFi ได้จริง ไม่ต้องใช้ username ของเจ้าของ repository

PEAP ใช้ MSCHAPv2 เป็น inner authentication ในการตั้งค่าที่ทดสอบนี้ ไม่ต้องเปลี่ยน `Phase2 method for TTLS` เพราะ option ดังกล่าวใช้เฉพาะ EAP-TTLS ไม่ใช่ PEAP

### 5.3 ตั้งค่า TLS Backend สำหรับ Wi-Fi Enterprise

ใน `menuconfig` เข้า `Component config → Wi-Fi` (ชื่อเมนูอาจต่างเล็กน้อย) หรือค้นหา `ESP_WIFI_MBEDTLS_TLS_CLIENT` ด้วย `/`

| Option | ค่า |
| --- | --- |
| Enable enterprise option (`ESP_WIFI_ENTERPRISE_SUPPORT`) | เปิด |
| Use MbedTLS crypto APIs (`ESP_WIFI_MBEDTLS_CRYPTO`) | เปิด (คงค่า default) |
| Use MbedTLS TLS client for WiFi Enterprise connection (`ESP_WIFI_MBEDTLS_TLS_CLIENT`) | ปิด |
| Enable EAP-TLS v1.3 Support for WiFi Enterprise connection | ปิด / ไม่แสดงเมื่อปิด MbedTLS TLS client |

การปิด **MbedTLS TLS client สำหรับ Wi-Fi Enterprise** ทำให้ Wi-Fi supplicant ใช้ Internal TLS implementation ใน baseline เดิม เพื่อรองรับ TLS รุ่นเก่าที่พบในการทดสอบ ChulaWiFi (TLS 1.0) ไม่ใช่การปิดการเข้ารหัส Wi-Fi ทั้งหมด และไม่ต้องปิด MbedTLS crypto APIs หรือ MbedTLS ของทั้งโปรเจกต์

> **Security limitation:** TLS 1.0 ล้าสมัย และการปิด explicit domain validation ลดความรัดกุมในการตรวจสอบตัวตนของ server แม้จะยังตรวจ CA อยู่ก็ตาม ค่านี้บันทึกไว้เพื่อทำซ้ำ Proof of Concept ที่ทดสอบได้เท่านั้น ไม่ใช่ข้อแนะนำสำหรับ production หรือทุกเครือข่าย หาก IT จุฬาฯ รองรับ TLS รุ่นใหม่และการตรวจ domain ให้ปรับตามข้อกำหนดล่าสุด ห้ามแก้ปัญหาด้วยการปิด `Validate server` หรือใช้ CA ที่ไม่ทราบแหล่งที่มา

เหตุผลที่ปิด domain validation ใน baseline: การทดสอบเดิมที่เปิดตัวเลือกนี้กับ Internal TLS พบ `ESP_ERR_NOT_SUPPORTED` จาก `esp_eap_client_set_domain_name()` ทำให้บอร์ด reboot เพราะ `ESP_ERROR_CHECK()`

### 5.4 Save และตรวจค่า

บันทึกแล้วออกจาก `menuconfig` ค่าจะอยู่ในไฟล์ `sdkconfig` ที่ root

ตรวจสอบเฉพาะค่าที่ไม่ใช่ Credentials โดยใช้ PowerShell:

```powershell
Select-String -Path sdkconfig -Pattern '^(CONFIG_EXAMPLE_WIFI_SSID=|CONFIG_EXAMPLE_WPA2_ENTERPRISE=|CONFIG_EXAMPLE_EAP_METHOD_PEAP=|CONFIG_EXAMPLE_VALIDATE_SERVER_CERT=|# CONFIG_EXAMPLE_USE_DEFAULT_CERT_BUNDLE is not set|# CONFIG_EXAMPLE_VALIDATE_SERVER_CERT_DOMAIN is not set|# CONFIG_ESP_WIFI_MBEDTLS_TLS_CLIENT is not set)'
```

ค่าหลักที่ควรตรงกับ baseline:

```text
CONFIG_EXAMPLE_WIFI_SSID="ChulaWiFi"
CONFIG_EXAMPLE_WPA2_ENTERPRISE=y
CONFIG_EXAMPLE_EAP_METHOD_PEAP=y
CONFIG_EXAMPLE_VALIDATE_SERVER_CERT=y
# CONFIG_EXAMPLE_USE_DEFAULT_CERT_BUNDLE is not set
# CONFIG_EXAMPLE_VALIDATE_SERVER_CERT_DOMAIN is not set
# CONFIG_ESP_WIFI_MBEDTLS_TLS_CLIENT is not set
```

ไม่ต้องส่ง `sdkconfig` ทั้งไฟล์ให้คนอื่น เพราะ EAP ID, username และ password ถูกเก็บอยู่ในไฟล์นี้

## 6. ตั้งค่า NETPIE

### 6.1 สร้าง Device

1. เข้า [NETPIE Portal](https://portal.netpie.io/) และ Login
2. สร้าง Project ใหม่ เช่น `Human-Following-Robot` หรือเข้า Project ที่ทีมใช้อยู่
3. เข้าเมนู Device แล้วสร้าง Device เช่น `ESP32-S3` (ใช้ Device แยกสำหรับบอร์ดที่เชื่อมพร้อมกัน)
4. เปิดรายละเอียด Device และตรวจว่า Enable อยู่
5. คัดลอก Client ID และ Token ไปใช้ในเครื่องของตนเอง ไม่ต้องส่งให้เพื่อนผ่านช่องสาธารณะ

Secret ไม่จำเป็นสำหรับ MQTT authentication ที่ทดสอบใน baseline นี้ หาก Device ของทีมกำหนดนโยบายบังคับใช้ Secret จะต้องปรับ MQTT configuration เพิ่มเติมตามนโยบาย

### 6.2 สร้างไฟล์ Credentials

จาก root ของโปรเจกต์:

```powershell
Copy-Item main/netpie_credentials.example.h main/netpie_credentials.h
```

ถ้าไฟล์จริงมีอยู่แล้ว ให้เปิดแก้ไฟล์เดิม ไม่ต้องคัดลอกทับ

ถ้า template ยังไม่มีใน repository ให้สร้าง `main/netpie_credentials.h` ด้วยเนื้อหาตัวอย่างต่อไปนี้โดยตรง:

```c
#pragma once

#define NETPIE_BROKER_URI "mqtt://mqtt.netpie.io:1883"
#define NETPIE_CLIENT_ID  "YOUR_CLIENT_ID"
#define NETPIE_TOKEN      "YOUR_TOKEN"
```

แทนที่เฉพาะ `YOUR_CLIENT_ID` และ `YOUR_TOKEN` ด้วยข้อมูลจริงจากหน้า Device แล้ว Save

| MQTT Parameter | ค่า |
| --- | --- |
| Broker Host | `mqtt.netpie.io` |
| Port | `1883` |
| Broker URI | `mqtt://mqtt.netpie.io:1883` |
| Transport | MQTT over TCP |
| Protocol | MQTT 3.1.1 |
| Client ID | Device Client ID |
| Username | Device Token |
| Password | ไม่ระบุใน baseline |

อย่าใช้ Client ID เดียวกันกับหลาย MQTT Client ที่ออนไลน์พร้อมกัน เพราะอาจทำให้การเชื่อมต่อเดิมถูกตัด

> Port 1883 ไม่เข้ารหัส MQTT credentials หรือ payload แบบ end-to-end แม้ ChulaWiFi จะเข้ารหัสการสื่อสาร Wi-Fi ก็ตาม NETPIE ระบุ port 1884 สำหรับ MQTT over TLS; การย้ายไปใช้ TLS ต้องเปลี่ยน URI และตั้งค่าการตรวจ certificate ของ MQTT broker ให้ถูกต้อง ไม่ใช่แค่เปลี่ยน port ทั้งนี้ยังไม่อยู่ในขอบเขต baseline ที่ทดสอบ

## 7. ตรวจสอบไฟล์และ Build

### 7.1 ตรวจสอบ CMake

`main/CMakeLists.txt` ควรเพิ่ม `netpie.c` ใน sources และ `mqtt` ใน dependencies โดยคง dependency เดิมไว้

หาก Clone มาแล้วไม่มี `client.crt` และ `client.key` แต่ CMake ยังอ้างถึงไฟล์ทั้งสองแบบ unconditional ให้แก้เป็นรูปแบบต่อไปนี้เพื่อให้ PEAP สามารถ Build ได้โดยไม่ต้องมี EAP-TLS private key:

```cmake
set(embed_files ca.pem)

if(CONFIG_EXAMPLE_EAP_METHOD_TLS)
    list(APPEND embed_files client.crt client.key)
endif()

idf_component_register(
    SRCS "wifi_enterprise_main.c" "netpie.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_wifi wpa_supplicant nvs_flash mqtt
    EMBED_TXTFILES ${embed_files}
)
```

ตัวอย่างนี้อิงจาก CMake ที่ใช้ในโปรเจกต์เดิม โดยการทำ embed แบบมีเงื่อนไขเป็นข้อเสนอเพื่อให้ Clone ได้สะดวก ยังไม่ได้ทดสอบบนบอร์ดซ้ำหลังแก้ CMake ดังกล่าว หาก repository มี dependency อื่นเพิ่ม ให้เก็บไว้ด้วย

### 7.2 Build

```powershell
idf.py build
```

ครั้งแรก ESP-IDF จะสร้าง build directory และ compile firmware ทั้งโปรเจกต์ เมื่อสำเร็จจะมีข้อความ `Project build complete` และแสดงขนาด application

หากแก้ Source Code, Credentials หรือ Menuconfig ให้ Build ใหม่ก่อน Flash

ถ้าสงสัยว่า build cache มีปัญหา:

```powershell
idf.py fullclean
idf.py build
```

`fullclean` ลบ build artifacts ไม่ได้ลบ `sdkconfig` หรือ Credentials ที่ตั้งค่าไว้

## 8. Flash และ Monitor

### 8.1 หา Serial Port

1. ต่อบอร์ด ESP32-S3 เข้าคอมด้วยสาย USB data
2. เปิด Windows Device Manager → `Ports (COM & LPT)`
3. สังเกต COM Port ที่เพิ่มขึ้นเมื่อเสียบบอร์ด (เช่น `COM8`)
4. หากไม่พบ ให้ลองสาย/ช่อง USB ที่รองรับ data และตรวจ driver ที่ตรงกับ USB-to-UART chip หรือ native USB ของบอร์ด

ใน PowerShell สามารถตรวจสอบ port ที่ระบบเห็นได้ด้วย:

```powershell
[System.IO.Ports.SerialPort]::GetPortNames()
```

### 8.2 Flash Firmware

เปลี่ยน `COM8` ให้ตรงกับบอร์ดของตนเอง:

```powershell
idf.py -p COM8 flash monitor
```

คำสั่งนี้ Flash firmware แล้วเปิด Serial Monitor เพื่อดู Boot Log ต่อทันที

หาก Flash ไม่เข้า bootloader และบอร์ดมีปุ่ม BOOT/RESET ให้กด BOOT ค้าง กดแล้วปล่อย RESET (EN) จากนั้นปล่อย BOOT แล้วลอง Flash อีกครั้งตามวิธีของบอร์ดรุ่นนั้น

### 8.3 เปิด/ปิด Monitor

หาก Flash ไปแล้วและต้องการดู Log อย่างเดียว:

```powershell
idf.py -p COM8 monitor
```

ออกจาก Monitor ด้วย `Ctrl+]` (Ctrl และปุ่มวงเล็บเหลี่ยมปิด) ก่อนเปิดโปรแกรมอื่นที่ใช้ COM Port เดียวกัน

## 9. ตรวจสอบผลการเชื่อมต่อ

### 9.1 Expected Serial Log

ตัวอย่างจากการทดสอบจริงวันที่ 4 ธันวาคม 2026 (ปกปิด IP ภายใน):

```text
I (555) example: Starting WiFi connection
I (765) wifi:connected with ChulaWiFi, ...
I (795) example: WiFi connected. Waiting for IP
I (1815) example: SUCCESS! IP: xxx.xxx.xxx.xxx
I (1815) NETPIE: MQTT client started
I (3545) NETPIE: Connected to NETPIE!
```

| Log | ความหมาย |
| --- | --- |
| `connected with ChulaWiFi` | Wi-Fi เชื่อมต่อกับ Access Point สำเร็จ |
| `SUCCESS! IP:` | ได้ IP Address จาก DHCP |
| `MQTT client started` | MQTT task เริ่มทำงาน ยังไม่ยืนยันว่า broker เชื่อมต่อสำเร็จ |
| `Connected to NETPIE!` | ได้รับ MQTT_EVENT_CONNECTED หลัง broker ยอมรับ connection |

ผลเดิมใช้เวลาประมาณ **3.545 วินาที** จากเวลาเริ่มต้นตาม Boot Log จนถึง MQTT Connected (1.815 วินาทีถึง DHCP และอีก 1.730 วินาทีถึง MQTT Connected) เป็นผลจากการทดสอบหนึ่งครั้ง ไม่ใช่เวลาที่รับประกันทุกครั้ง

### 9.2 NETPIE Portal

เปิด Project → Device ที่ใช้ Credentials ใน firmware แล้วตรวจสถานะการเชื่อมต่อว่าขึ้น Online/Connected หรือไม่ หากหน้าเว็บแสดงสถานะไม่ตรงกับ Log ให้ลอง Refresh หรือ Resync Status ถ้ามี

เกณฑ์ผ่านสำหรับ baseline คือได้รับ `MQTT_EVENT_CONNECTED` และสามารถตรวจสอบ Device ที่ตรงกันบน Portal ได้ การทดสอบเดิมมี Serial Log ยืนยัน MQTT Connected ส่วนสถานะ Portal ไม่ได้ถูกบันทึกเป็นหลักฐานใน Log ดังกล่าว

### 9.3 การใช้งานหลัง Flash

เมื่อบอร์ดได้รับไฟจาก USB หรือแหล่งจ่ายที่เหมาะสม จะ boot และพยายามเชื่อมต่อ ChulaWiFi → NETPIE เอง ไม่ต้องเปิด VS Code ค้างไว้ และไม่ต้องมีคอมพิวเตอร์ต่ออยู่ตลอดเวลา แต่ต้องอยู่ในพื้นที่เครือข่ายที่ใช้งานได้และ Credentials ยังถูกต้อง

ถ้าต้องเปลี่ยนบัญชี Wi-Fi หรือ NETPIE ให้แก้ menuconfig หรือ header แล้ว Build/Flash ใหม่ การ Clone Source Code อย่างเดียวไม่ได้เปลี่ยน Credentials ที่อยู่ในบอร์ด

## 10. Troubleshooting

| อาการ | จุดที่ควรตรวจสอบ |
| --- | --- |
| `idf.py` not recognized | เปิด ESP-IDF Terminal และตรวจ installation/version |
| `netpie_credentials.h: No such file` | สร้างไฟล์จริงจาก template ตามข้อ 6.2 |
| หา `client.key` / `client.crt` ไม่พบตอน Build | ตรวจ EAP method เป็น PEAP และ CMake ตามข้อ 7.1 |
| หา `ca.pem` ไม่พบ | เตรียม CA ตามข้อ 4 |
| `ESP_ERR_NOT_SUPPORTED` จาก `esp_eap_client_set_domain_name` | ตรวจว่าใช้ Internal TLS ตาม baseline หรือไม่ และตรวจ domain-validation option ตามข้อ 5.3 |
| Wi-Fi Authentication ล้มเหลวหรือหลุดซ้ำ | ตรวจ CUNET credentials, WPA2_ENT, PEAP, CA ที่ถูกต้อง และ Wi-Fi TLS backend; ตรวจ Log reason code อย่าปิดการตรวจ CA |
| Wi-Fi connected แต่ไม่มี IP | ตรวจ DHCP/สัญญาณ/เครือข่ายและรอดู IP event |
| ได้ IP แต่ไม่มี `Connected to NETPIE!` | ตรวจ broker URI, port, DNS, สิทธิ์การเข้าถึง Internet และ Device Credentials |
| MQTT หลุดซ้ำ ๆ | ตรวจว่ามี Client ID เดียวกันเชื่อมต่อจากอุปกรณ์อื่นหรือไม่ และดู Wi-Fi disconnect events |
| Portal ขึ้น Offline แต่ Log connected | ตรวจ Device ID ว่าตรงกัน ลอง Refresh/Resync Status และตรวจว่าไม่ได้มี MQTT disconnect ตามมา |
| Flash ไม่สำเร็จ / COM Port busy | ตรวจสาย USB, COM Port, ปิด Monitor อื่น, driver และ bootloader mode |
| Firmware ใหญ่เกิน App Partition | ตรวจ Flash Size และ Partition Table ตามหัวข้อถัดไป |

หากต้องขอความช่วยเหลือจากทีม ให้ส่ง Serial Log ที่เกี่ยวข้องโดยปกปิด Credentials, MAC address หรือ IP ภายในที่ไม่จำเป็น และระบุ ESP-IDF version/ขั้นตอนที่ล้มเหลว

### Flash Size Warning ที่พบใน baseline

```text
Detected size(16384k) larger than the size in the binary image header(2048k).
```

บอร์ดที่ทดสอบตรวจพบ Flash 16 MB แต่ firmware กำหนดไว้ 2 MB และ factory app partition มีขนาด 1 MB ซึ่งยัง Build/Flash ได้ในการทดสอบนี้ แต่มีพื้นที่เหลือไม่มาก

ก่อนรวมระบบ ให้ตรวจ Flash Size ของบอร์ดจริง แล้วพิจารณาปรับ `Serial flasher config → Flash size` และ `Partition Table` ใน `idf.py menuconfig` ให้สอดคล้องกัน การเพิ่ม Flash Size เพียงอย่างเดียวไม่ได้ทำให้ App Partition ใหญ่ขึ้นโดยอัตโนมัติ การเปลี่ยน Partition Table ต้องระวังข้อมูลเดิมและทดสอบ Build/Flash ซ้ำ ไม่ควรเปลี่ยนโดยไม่จำเป็นใน baseline นี้

## 11. การทำงานของ Source Code

| File | หน้าที่ |
| --- | --- |
| `wifi_enterprise_main.c` | เริ่ม NVS, Wi-Fi driver, EAP configuration และรับ Wi-Fi/IP events |
| `netpie.c` | สร้าง ESP-MQTT Client, กำหนด broker/credentials และจัดการ MQTT events |
| `netpie.h` | ประกาศ `netpie_start()` ให้ module อื่นเรียกใช้ |
| `netpie_credentials.h` | เก็บค่าการเชื่อมต่อ NETPIE สำหรับเครื่องนี้เท่านั้น |
| `Kconfig.projbuild` | นิยาม Example Configuration ที่ใช้ผ่าน menuconfig |
| `main/CMakeLists.txt` | กำหนด sources, dependencies และ embedded CA |

### Wi-Fi Event Flow

```text
app_main()
  -> nvs_flash_init()
  -> initialise_wifi()
  -> esp_wifi_start()
  -> WIFI_EVENT_STA_START
  -> esp_wifi_connect()
  -> WIFI_EVENT_STA_CONNECTED
  -> IP_EVENT_STA_GOT_IP
  -> netpie_start()
  -> MQTT_EVENT_CONNECTED
```

ใน `wifi_enterprise_main.c` มี `#include "netpie.h"` และเรียก `netpie_start()` หลังได้ IP:

```c
} else if (event_base == IP_EVENT &&
           event_id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t *event = event_data;
    ESP_LOGI(TAG, "SUCCESS! IP: " IPSTR,
             IP2STR(&event->ip_info.ip));
    xEventGroupSetBits(wifi_event_group, CONNECTED_BIT);
    netpie_start();
}
```

เมื่อ `WIFI_EVENT_STA_DISCONNECTED` จะ clear connected bit และเรียก `esp_wifi_connect()` อีกครั้ง

### MQTT Module

`netpie_start()` สร้าง client เพียงครั้งเดียวด้วย guard `if (client != NULL) return;` แล้วใช้ ESP-MQTT API:

```c
const esp_mqtt_client_config_t mqtt_cfg = {
    .broker.address.uri = NETPIE_BROKER_URI,
    .credentials.client_id = NETPIE_CLIENT_ID,
    .credentials.username = NETPIE_TOKEN,
    .session.protocol_ver = MQTT_PROTOCOL_V_3_1_1,
    .network.reconnect_timeout_ms = 5000,
};
```

จากนั้นเรียก `esp_mqtt_client_init()`, `esp_mqtt_client_register_event()` และ `esp_mqtt_client_start()` ตามลำดับ MQTT ทำงานผ่าน task ของตนเอง โดยไม่ต้องสร้าง polling loop เพิ่ม

Event Handler ใน baseline รับ `MQTT_EVENT_CONNECTED`, `MQTT_EVENT_DISCONNECTED` และ `MQTT_EVENT_ERROR` เพื่อรายงานสถานะผ่าน Log มีการตั้ง auto-reconnect แต่ยังไม่ผ่านการทดสอบ network interruption จริง

Task `wifi_enterprise_example_task()` ที่พิมพ์ IP/MASK/GW ทุก 2 วินาทีเป็น debugging task ไม่ใช่ส่วนที่ทำให้ MQTT ทำงาน สามารถพิจารณาลด Log ตอน integration

## 12. Security และ Git

### 12.1 ไฟล์ที่ต้องเก็บไว้ local

เพิ่มหรือรวมรายการเหล่านี้กับ `.gitignore` เดิม:

```gitignore
/build/
/sdkconfig
/sdkconfig.old
/main/netpie_credentials.h
/main/client.crt
*.key
```

ตรวจสอบไฟล์อื่น ๆ เช่น `sdkconfig.defaults`, configuration ของ IDE, logs และ build outputs ว่าไม่มีข้อมูลลับอยู่ด้วย

### 12.2 ก่อน Commit / Push

```powershell
git status --short
git check-ignore -v sdkconfig main/netpie_credentials.h main/client.key
git ls-files -- sdkconfig sdkconfig.old main/netpie_credentials.h main/client.key
git add README.md
git diff --cached --name-only
git diff --cached
```

`git ls-files` สำหรับไฟล์ลับควรไม่มีผลลัพธ์ หากเคยถูก track แล้ว `.gitignore` จะไม่หยุดการ track ให้แก้ index และตรวจ Git history ก่อน Push หากข้อมูลรั่วแล้ว ให้เปลี่ยนรหัสผ่าน/หมุน Token และจัดการประวัติ Git ร่วมกับทีม ไม่ควรเผยแพร่ผล `git diff` ที่อาจมีข้อมูลลับ

หากแก้เฉพาะ README:

```powershell
git commit -m "docs: add detailed network setup guide"
git push
```

### 12.3 Credentials ใน Firmware

- CUNET credentials จาก `sdkconfig` และ NETPIE credentials จาก header จะถูก compile ลง firmware
- `.gitignore` ไม่ได้ป้องกันการอ่าน flash หรือไฟล์ binary ที่สร้างขึ้น
- บอร์ดที่ Flash แล้วจะใช้ Credentials เดิมจนกว่าจะ Flash firmware ใหม่หรือกำจัดข้อมูลเดิมอย่างเหมาะสม
- สมาชิกทีมควรตั้งค่า Credentials ของตนเอง ไม่ส่งรหัสผ่าน CUNET ผ่าน Discord หรือ GitHub
- อย่าเผยแพร่ binary firmware ที่มี Credentials จริง และอย่าใช้บัญชีร่วมกันหากขัดต่อนโยบายมหาวิทยาลัย

## 13. สถานะและข้อจำกัด

- [x] ESP32-S3 เชื่อมต่อ ChulaWiFi ผ่าน WPA2-Enterprise / PEAP
- [x] ได้ IP ผ่าน DHCP
- [x] MQTT Authentication และ Connection กับ NETPIE (ยืนยันจาก Serial Log)
- [ ] ออกแบบ communication protocol ร่วมกับทีม
- [ ] MQTT Publish / Subscribe ตาม protocol ที่ตกลงกัน
- [ ] ทดสอบ reconnect เมื่อ Wi-Fi หรือ Internet หลุดจริง
- [ ] ปรับ security ให้เหมาะกับการใช้งานจริง (Wi-Fi TLS รุ่นใหม่, server identity validation และ MQTT over TLS)
- [ ] รวม Network Module กับระบบควบคุมหุ่นยนต์

คู่มือนี้เรียบเรียงจากค่าที่เคยทดสอบสำเร็จ, Source Code และ Boot Log ของโปรเจกต์เดิม พร้อมตรวจสอบชื่อ menuconfig จาก ESP-IDF v5.5.6 upstream ไม่ใช่ผลการทดสอบ fresh clone บนคอมพิวเตอร์หรือบอร์ดใหม่ เนื้อหา repository จริงและไฟล์ local ต้องได้รับการตรวจสอบก่อนใช้งาน

### References

- [ESP-IDF Extension — Installation](https://docs.espressif.com/projects/vscode-esp-idf-extension/en/latest/installation.html)
- [ESP-IDF v5.5.6 — Wi-Fi Security](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32s3/api-guides/wifi-security.html)
- [ESP-IDF v5.5.6 — Wi-Fi Enterprise Example](https://github.com/espressif/esp-idf/tree/v5.5.6/examples/wifi/wifi_enterprise)
- [ESP-IDF v5.5.6 — Example Kconfig](https://github.com/espressif/esp-idf/blob/v5.5.6/examples/wifi/wifi_enterprise/main/Kconfig.projbuild)
- [ESP-IDF v5.5.6 — Wi-Fi Kconfig](https://github.com/espressif/esp-idf/blob/v5.5.6/components/esp_wifi/Kconfig)
- [Chulalongkorn University IT](https://www.it.chula.ac.th/)
- [ChulaWiFi CA Certificate](https://downloads.it.chula.ac.th/downloads/wifiitchulaacth.cer)
- [NETPIE Portal](https://portal.netpie.io/)
- [NETPIE Getting Started](https://docs.netpie.io/getting-started.html)
- [NETPIE MQTT API](https://docs.netpie.io/mqtt-api.html)
