#include "camera_upload.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "cJSON.h"
#include "muse_wire.h"
#include "camera.h"
#include "esp_jpeg_enc.h"
#include "esp_heap_caps.h"
#include "netpie.h"
#include "esp_random.h"
#include "mbedtls/base64.h"
#include <stdio.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <stdint.h>
#include <string.h>

#define CHUNK_TOPIC "@msg/muse/image/chunk"
#define CHUNK_SIZE 1024
#define JPG_MAX (256 * 1024)
static const char *TAG = "MUSE_UPLOAD";
static EventGroupHandle_t s_wifi_events;
static EventBits_t s_connected_bit;

static uint32_t fnv1a(const uint8_t *data, size_t len)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < len; ++i) hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

static bool upload_jpeg(const uint8_t *jpg, int length, const char *id)
{
    char b64[4 * ((CHUNK_SIZE + 2) / 3) + 1];
    char payload[1700];
    int total = (length + CHUNK_SIZE - 1) / CHUNK_SIZE;
    uint32_t hash = fnv1a(jpg, length);
    int64_t deadline = esp_timer_get_time() + 30000000LL;
    for (int i = 0; i < total; ++i) {
        if (esp_timer_get_time() >= deadline) return false;
        int offset = i * CHUNK_SIZE;
        int n = length - offset;
        if (n > CHUNK_SIZE) n = CHUNK_SIZE;
        size_t out = 0;
        if (mbedtls_base64_encode((unsigned char *)b64, sizeof(b64), &out, jpg + offset, n) != 0) return false;
        b64[out] = 0;
        int written = snprintf(payload, sizeof(payload),
            "{\"image_id\":\"%s\",\"chunk_index\":%d,\"total_chunks\":%d,\"size\":%d,\"fnv1a\":\"%08" PRIx32 "\",\"data\":\"%s\"}",
            id, i, total, length, hash, b64);
        if (written < 0 || written >= sizeof(payload)) return false;
        if (!netpie_publish_confirmed(CHUNK_TOPIC, payload, written)) return false;
        ESP_LOGI(TAG, "CHUNK_ACK id=%s %d/%d", id, i+1, total);
    }
    ESP_LOGI(TAG, "WAIT_BACKEND_ACK id=%s", id);
    return netpie_wait_image_ack(id, pdMS_TO_TICKS(15000));
}


#define LINK UART_NUM_1
/* Prefix LF so a damaged/unfinished line cannot consume the next command. */
static bool send_frame(const char *body) {
    char wire[MUSE_LINE_MAX+1];
    wire[0]='\n';
    size_t len=strlen(body);
    if(len>=MUSE_LINE_MAX) return false;
    memcpy(wire+1,body,len+1);
    size_t n=muse_seal(wire+1,MUSE_LINE_MAX);
    return n && uart_write_bytes(LINK,wire,n+1)==(int)(n+1) &&
        uart_wait_tx_done(LINK,pdMS_TO_TICKS(200))==ESP_OK;
}
static bool send_status(const char *status,uint32_t token) {
    char line[64]; snprintf(line,sizeof(line),"%s %08" PRIx32,status,token);
    bool ok=send_frame(line);
    if(!ok) ESP_LOGE(TAG,"UART TX failed: %s", status);
    else ESP_LOGI(TAG,"UART_TX %s token=%08" PRIx32, status, token);
    return ok;
}
/* One parser shared by the idle and ACK-wait paths. Preserve partial lines
 * across reads; reset on LF and log invalid frames instead of silent drops. */
static bool read_frame(char *out, TickType_t timeout) {
    static char rx[MUSE_LINE_MAX];
    static size_t used;
    static bool discard;
    TickType_t start=xTaskGetTickCount();
    for(;;) {
        uint8_t ch;
        TickType_t elapsed=xTaskGetTickCount()-start;
        if(elapsed>=timeout) return false;
        if(uart_read_bytes(LINK,&ch,1,timeout-elapsed)!=1) return false;
        if(ch=='\n') {
            bool valid=false;
            if(discard) ESP_LOGW(TAG,"UART_RX discarded line");
            else if(used) {
                rx[used]=0;
                if(muse_open(rx)){strcpy(out,rx);valid=true;}
                else ESP_LOGW(TAG,"UART_RX checksum/format error len=%u",(unsigned)used);
            }
            used=0; discard=false;
            if(valid) return true;
        } else if(ch<32||ch>126||used>=sizeof(rx)-1) discard=true;
        else if(!discard) rx[used++]=(char)ch;
    }
    return false;
}
static bool parse_status(const char *line,const char *kind,uint32_t *token) {
    size_t n=strlen(kind); const char *tail;
    return !strncmp(line,kind,n)&&line[n]==' '&&muse_token(line+n+1,token,&tail)&&!*tail;
}
/* Retry only the same UART message. Never redo the image upload or AI call. */
static bool send_reliable(const char *body,const char *ack,uint32_t token) {
    char rx[MUSE_LINE_MAX];
    for(unsigned attempt=1;attempt<=4;attempt++) {
        if(!send_frame(body)) ESP_LOGW(TAG,"UART TX failed waiting for %s",ack);
        TickType_t start=xTaskGetTickCount(), timeout=pdMS_TO_TICKS(750);
        while(xTaskGetTickCount()-start<timeout) {
            TickType_t elapsed=xTaskGetTickCount()-start;
            if(elapsed>=timeout) break;
            uint32_t id;
            if(!read_frame(rx,timeout-elapsed)) break;
            if(parse_status(rx,ack,&id)&&id==token) {
                ESP_LOGI(TAG,"UART_ACK %s token=%08" PRIx32 " attempt=%u",ack,token,attempt);
                return true;
            }
            if(parse_status(rx,"CAPTURE",&id)&&id==token)
                send_status("ACCEPTED",token);
            else ESP_LOGW(TAG,"UART_RX ignored while waiting for %s",ack);
        }
        ESP_LOGW(TAG,"UART_RETRY %s token=%08" PRIx32 " attempt=%u",ack,token,attempt);
    }
    ESP_LOGE(TAG,"UART_ACK_TIMEOUT %s token=%08" PRIx32,ack,token);
    return false;
}
static bool json_int(const cJSON *j,int min,int max,int *v) {
    if(!cJSON_IsNumber(j)||j->valuedouble<min||j->valuedouble>max||j->valuedouble!=(double)j->valueint) return false;
    *v=j->valueint; return true;
}
/* Ignore old or malformed MQTT messages; only forward the current image. */
static bool forward_melody(const char *json,const char *id,uint32_t token, bool *delivered) {
    cJSON *obj=cJSON_ParseWithOpts(json,NULL,1); if(!obj) return false;
    bool ok=false; int version,total_ms; char line[MUSE_LINE_MAX];
    cJSON *image=cJSON_GetObjectItemCaseSensitive(obj,"image_id");
    cJSON *notes=cJSON_GetObjectItemCaseSensitive(obj,"notes");
    int count=cJSON_GetArraySize(notes);
    if(!cJSON_IsObject(obj)||!cJSON_IsString(image)||strcmp(image->valuestring,id)||
        !json_int(cJSON_GetObjectItemCaseSensitive(obj,"v"),1,1,&version)||
        !json_int(cJSON_GetObjectItemCaseSensitive(obj,"duration_ms"),1,30000,&total_ms)||
        !cJSON_IsArray(notes)||count<1||count>MUSE_MAX_NOTES) goto done;
    int pos=snprintf(line,sizeof(line),"MELODY %08" PRIx32 " %d",token,count), sum=0;
    for(int i=0;i<count;i++) {
        cJSON *pair=cJSON_GetArrayItem(notes,i); int f,d;
        if(!cJSON_IsArray(pair)||cJSON_GetArraySize(pair)!=2||
           !json_int(cJSON_GetArrayItem(pair,0),0,10000,&f)||(f!=0&&f<20)||
           !json_int(cJSON_GetArrayItem(pair,1),1,10000,&d)) goto done;
        sum+=d;
        int n=snprintf(line+pos,sizeof(line)-pos," %d %d",f,d);
        if(n<0||n>=(int)sizeof(line)-pos) goto done;
        pos+=n;
    }
    if(sum!=total_ms) goto done;
    /* A valid composition is consumed even if the UART ACK ultimately fails. */
    ESP_LOGI(TAG,"MELODY_UART id=%s notes=%d",id,count);
    *delivered=send_reliable(line,"MELODY_ACK",token);
    ok=true;
done: cJSON_Delete(obj); return ok;
}
/* A discarded or expired review releases the matching hardware capture only. */
static bool is_cancel(const char *json, const char *id) {
    cJSON *obj = cJSON_ParseWithOpts(json, NULL, 1);
    if (!obj) return false;
    cJSON *image = cJSON_GetObjectItemCaseSensitive(obj, "image_id");
    cJSON *action = cJSON_GetObjectItemCaseSensitive(obj, "action");
    int version;
    bool ok = cJSON_IsObject(obj) && cJSON_IsString(image) &&
        !strcmp(image->valuestring, id) && cJSON_IsString(action) &&
        !strcmp(action->valuestring, "cancel") &&
        json_int(cJSON_GetObjectItemCaseSensitive(obj, "v"), 1, 1, &version);
    cJSON_Delete(obj);
    return ok;
}
static void upload_task(void *arg)
{
    (void)arg;
    uint8_t *raw = NULL, *jpg = NULL;
    jpeg_enc_handle_t enc = NULL;
    uart_config_t uart_cfg = {.baud_rate=115200,.data_bits=UART_DATA_8_BITS,
        .parity=UART_PARITY_DISABLE,.stop_bits=UART_STOP_BITS_1,
        .flow_ctrl=UART_HW_FLOWCTRL_DISABLE,.source_clk=UART_SCLK_DEFAULT};
    ESP_ERROR_CHECK(uart_param_config(LINK,&uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(LINK,17,18,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(LINK,2048,0,0,NULL,0));
    ESP_ERROR_CHECK(gpio_pullup_en(GPIO_NUM_18));
    ESP_ERROR_CHECK(uart_flush_input(LINK));
    raw = heap_caps_aligned_alloc(16, CAM_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    jpg = heap_caps_aligned_alloc(16, JPG_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bool camera_ok=false;
    if(raw && jpg) {
        jpeg_enc_config_t cfg=DEFAULT_JPEG_ENC_CONFIG();
        cfg.width=CAM_W; cfg.height=CAM_H; cfg.src_type=JPEG_PIXEL_FORMAT_RGB565_BE;
        cfg.subsampling=JPEG_SUBSAMPLE_420; cfg.quality=80;
        if(jpeg_enc_open(&cfg,&enc)==JPEG_ERR_OK && camera_start()==ESP_OK) camera_ok=true;
    }
    ESP_LOGI(TAG,"UART ready; camera=%s; waiting for CAPTURE",camera_ok?"OK":"FAILED");
    char line[MUSE_LINE_MAX];
    uint32_t nonce=esp_random(), request_seq=0;
    uint32_t last_hello=0, grant=0;
    bool grant_valid=false, consumed=false;
    for(;;) {
        if(!read_frame(line,pdMS_TO_TICKS(100))) continue;
        uint32_t token;
        if(parse_status(line,"HELLO",&token)) {
            /* Repeated HELLO before CAPTURE gets the same grant. A new
             * handshake after consumption issues a fresh ESP-side token. */
            if(!grant_valid || consumed || token!=last_hello) {
                uint32_t next;
                do {next=esp_random();} while(!next || (grant_valid && next==grant));
                grant=next; last_hello=token; grant_valid=true; consumed=false;
            }
            char ready[64]; snprintf(ready,sizeof(ready),"READY %08" PRIx32 " %08" PRIx32,token,grant);
            if(send_frame(ready)) ESP_LOGI(TAG,"UART_READY hello=%08" PRIx32 " token=%08" PRIx32,token,grant);
            continue;
        }
        if(!parse_status(line,"CAPTURE",&token)) {ESP_LOGW(TAG,"UART_RX unknown/stale command");continue;}
        if(!grant_valid || token!=grant) {ESP_LOGW(TAG,"UART_RX CAPTURE without current grant");continue;}
        if(consumed) {ESP_LOGW(TAG,"UART_RX duplicate CAPTURE token=%08" PRIx32,token);send_status("ACCEPTED",token);continue;}
        consumed=true;
        send_status("ACCEPTED",token);
        ESP_LOGI(TAG,"CAPTURE token=%08" PRIx32,token);
        if (!camera_ok) {
            ESP_LOGE(TAG, "CAPTURE_FAILED camera initialization failed");
            send_status("ERROR", token); continue;
        }
        EventBits_t bits = xEventGroupGetBits(s_wifi_events);
        ESP_LOGI(TAG, "CHECK_WIFI bits=0x%08" PRIx32, (uint32_t)bits);
        if (!(bits & s_connected_bit)) {
            ESP_LOGE(TAG, "CAPTURE_FAILED Wi-Fi not connected");
            send_status("ERROR", token); continue;
        }
        ESP_LOGI(TAG, "WAIT_MQTT");
        if (!netpie_wait_ready(pdMS_TO_TICKS(3000))) {
            ESP_LOGE(TAG, "CAPTURE_FAILED MQTT not ready");
            send_status("ERROR", token); continue;
        }
        uint32_t seq = 0;
        const uint8_t *frame = NULL;
        for (unsigned attempt = 1; attempt <= 3; ++attempt) {
            camera_stats_t st;
            camera_get_stats(&st);
            ESP_LOGI(TAG, "FRAME_WAIT attempt=%u frames=%" PRIu32 " short=%" PRIu32
                     " restarts=%" PRIu32 " last_size=%" PRIu32 " fps=%.2f",
                     attempt, st.frames, st.short_frames, st.restarts,
                     st.last_size, (double)st.fps);
            frame = camera_get_frame(&seq, 2000);
            if (frame) break;
            ESP_LOGW(TAG, "FRAME_TIMEOUT attempt=%u", attempt);
            if (attempt < 3) vTaskDelay(pdMS_TO_TICKS(200));
        }
        if (!frame) {
            camera_stats_t st;
            camera_get_stats(&st);
            ESP_LOGE(TAG, "CAPTURE_FAILED no complete frame: frames=%" PRIu32
                     " short=%" PRIu32 " restarts=%" PRIu32 " last_size=%" PRIu32,
                     st.frames, st.short_frames, st.restarts, st.last_size);
            cam_pin_report_t pins[CAM_PIN_COUNT];
            camera_check_pins(100, pins);
            for (int i = 0; i < CAM_PIN_COUNT; ++i) {
                ESP_LOGI(TAG, "DVP %s GPIO%d toggles=%" PRIu32 " high_permille=%u",
                         pins[i].name, pins[i].gpio, pins[i].toggles,
                         (unsigned)pins[i].high_permille);
            }
            send_status("ERROR", token); continue;
        }
        ESP_LOGI(TAG, "FRAME_OK seq=%" PRIu32, seq);
        memcpy(raw, frame, CAM_FRAME_BYTES); camera_release();
        int length = 0;
        ESP_LOGI(TAG, "JPEG_START");
        int64_t encode_start = esp_timer_get_time();
        jpeg_error_t err = jpeg_enc_process(enc, raw, CAM_FRAME_BYTES, jpg, JPG_MAX, &length);
        if(err!=JPEG_ERR_OK||length<4||length>JPG_MAX||jpg[0]!=0xff||jpg[1]!=0xd8||jpg[length-2]!=0xff||jpg[length-1]!=0xd9){
            ESP_LOGE(TAG, "CAPTURE_FAILED JPEG err=%d len=%d", (int)err, length);
            send_status("ERROR",token);continue;
        }
        ESP_LOGI(TAG, "JPEG_OK bytes=%d encode=%.1f ms", length,
                 (esp_timer_get_time() - encode_start) / 1000.0);
        char id[17]; snprintf(id,sizeof(id),"%08" PRIx32 "%08" PRIx32,nonce,++request_seq);
        ESP_LOGI(TAG, "UPLOAD_START id=%s bytes=%d", id, length);
        if(!upload_jpeg(jpg,length,id)){ESP_LOGW(TAG,"UPLOAD_FAILED id=%s",id);send_status("ERROR",token);continue;}
        ESP_LOGI(TAG,"UPLOAD_OK id=%s bytes=%d",id,length);
        char uploaded[64]; snprintf(uploaded,sizeof(uploaded),"UPLOADED %08" PRIx32,token);
        if(!send_reliable(uploaded,"UPLOAD_ACK",token)) {
            send_status("ERROR",token); continue;
        }
        TickType_t started=xTaskGetTickCount(); bool sent=false, delivered=false, cancelled=false;
        netpie_melody_t msg;
        /* Review (60s) + Gemini (90s) + MQTT/ACK headroom. */
        while(xTaskGetTickCount()-started<pdMS_TO_TICKS(180000)) {
            if(!netpie_receive_melody(&msg,pdMS_TO_TICKS(200))) continue;
            if(is_cancel(msg.json,id)) {
                cancelled=true;
                ESP_LOGI(TAG,"REVIEW_CANCELLED id=%s",id);
                send_status("ERROR",token);
                break;
            }
            if(forward_melody(msg.json,id,token,&delivered)){sent=true;break;}
        }
        if(cancelled) continue;
        if(!sent){ESP_LOGW(TAG,"MELODY_TIMEOUT id=%s",id);send_status("ERROR",token);}
        else if(!delivered) {ESP_LOGE(TAG,"MELODY delivery unconfirmed id=%s",id);send_status("ERROR",token);}
        else ESP_LOGI(TAG,"TRANSACTION_OK id=%s",id);
    }
}

esp_err_t camera_upload_start(EventGroupHandle_t wifi_events, EventBits_t connected_bit)
{
    if (!wifi_events || !connected_bit) return ESP_ERR_INVALID_ARG;
    s_wifi_events = wifi_events;
    s_connected_bit = connected_bit;
    return xTaskCreate(upload_task, "camera_upload", 12288, NULL, 4, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
