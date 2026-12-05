#include "netpie.h"
#include "netpie_credentials.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_err.h"
#include "mqtt_client.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <string.h>

#define ACK_TOPIC "@msg/muse/image/ack"
#define MELODY_TOPIC "@msg/muse/melody"
#define READY BIT0
static const char *TAG = "NETPIE";
static esp_mqtt_client_handle_t client;
static EventGroupHandle_t events;
static QueueHandle_t pubacks, image_acks;
static int sub_id = -1, melody_sub_id = -1;
static bool ack_subscribed, melody_subscribed;
static QueueHandle_t melodies;
static netpie_melody_t incoming;
static size_t incoming_used, incoming_total;
typedef struct { char id[17]; } image_ack_t;

static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t e = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        xEventGroupClearBits(events, READY);
        ack_subscribed = melody_subscribed = false;
        incoming_total = incoming_used = 0;
        sub_id = esp_mqtt_client_subscribe(client, ACK_TOPIC, 1);
        melody_sub_id = esp_mqtt_client_subscribe(client, MELODY_TOPIC, 1);
        ESP_LOGI(TAG, "Connected to NETPIE; ACK subscription id=%d", sub_id);
        break;
    case MQTT_EVENT_SUBSCRIBED:
        if (sub_id >= 0 && e->msg_id == sub_id) ack_subscribed = true;
        if (melody_sub_id >= 0 && e->msg_id == melody_sub_id) melody_subscribed = true;
        if (ack_subscribed && melody_subscribed) {
            xEventGroupSetBits(events, READY);
            ESP_LOGI(TAG, "MQTT image transport ready");
        }
        break;
    case MQTT_EVENT_DISCONNECTED:
        xEventGroupClearBits(events, READY);
        ESP_LOGW(TAG, "Disconnected from NETPIE");
        break;
    case MQTT_EVENT_PUBLISHED: {
        int mid = e->msg_id;
        (void)xQueueSend(pubacks, &mid, 0);
        break;
    }
    case MQTT_EVENT_DATA:
        if (e->current_data_offset == 0) {
            incoming_total = incoming_used = 0;
            if (!e->retain && e->topic && e->topic_len == strlen(MELODY_TOPIC) &&
                memcmp(e->topic, MELODY_TOPIC, e->topic_len) == 0 &&
                e->total_data_len > 0 && e->total_data_len < sizeof(incoming.json))
                incoming_total = e->total_data_len;
        }
        if (incoming_total) {
            if (e->current_data_offset != incoming_used || e->data_len < 0 ||
                (size_t)e->data_len > incoming_total - incoming_used) {
                incoming_total = incoming_used = 0;
            } else {
                memcpy(incoming.json + incoming_used, e->data, e->data_len);
                incoming_used += e->data_len;
                if (incoming_used == incoming_total) {
                    incoming.json[incoming_used] = 0;
                    if (xQueueSend(melodies, &incoming, 0) != pdTRUE)
                        ESP_LOGW(TAG, "Melody queue full");
                    incoming_total = incoming_used = 0;
                }
            }
        }
        if (e->topic && e->topic_len == strlen(ACK_TOPIC) &&
            memcmp(e->topic, ACK_TOPIC, e->topic_len) == 0 &&
            e->current_data_offset == 0 && e->data_len == 16 && e->total_data_len == 16) {
            image_ack_t ack = {0};
            memcpy(ack.id, e->data, 16);
            (void)xQueueSend(image_acks, &ack, 0);
        }
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT connection error");
        break;
    default: break;
    }
}

void netpie_start(void)
{
    if (client) return;
    events = xEventGroupCreate();
    pubacks = xQueueCreate(16, sizeof(int));
    image_acks = xQueueCreate(8, sizeof(image_ack_t));
    melodies = xQueueCreate(4, sizeof(netpie_melody_t));
    if (!events || !pubacks || !image_acks || !melodies) {
        if (melodies) vQueueDelete(melodies);
        melodies = NULL;
        if (events) vEventGroupDelete(events);
        if (pubacks) vQueueDelete(pubacks);
        if (image_acks) vQueueDelete(image_acks);
        events = NULL; pubacks = NULL; image_acks = NULL;
        ESP_LOGE(TAG, "Cannot allocate MQTT synchronization objects");
        return;
    }
    const esp_mqtt_client_config_t cfg = {
        .broker.address.uri = NETPIE_BROKER_URI,
        .credentials.client_id = NETPIE_CLIENT_ID,
        .credentials.username = NETPIE_TOKEN,
        .session.protocol_ver = MQTT_PROTOCOL_V_3_1_1,
        .network.reconnect_timeout_ms = 5000,
        .buffer.size = 4096,
        .buffer.out_size = 4096,
    };
    client = esp_mqtt_client_init(&cfg);
    ESP_ERROR_CHECK(client ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL));
    ESP_ERROR_CHECK(esp_mqtt_client_start(client));
}

bool netpie_wait_ready(TickType_t timeout)
{
    TickType_t start = xTaskGetTickCount();
    // The Wi-Fi event can wake the capture task just before netpie_start().
    while (!events) {
        if (xTaskGetTickCount() - start >= timeout) return false;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    TickType_t elapsed = xTaskGetTickCount() - start;
    return (xEventGroupWaitBits(events, READY, pdFALSE, pdTRUE,
        elapsed >= timeout ? 0 : timeout - elapsed) & READY) != 0;
}

// Single producer: only the camera task calls this function.
bool netpie_publish_confirmed(const char *topic, const char *payload, int len)
{
    if (!client || !netpie_wait_ready(0)) return false;
    xQueueReset(pubacks);
    int mid = esp_mqtt_client_publish(client, topic, payload, len, 1, 0);
    if (mid < 0) return false;
    TickType_t start = xTaskGetTickCount(), timeout = pdMS_TO_TICKS(5000);
    int got;
    for (;;) {
        TickType_t elapsed = xTaskGetTickCount() - start;
        if (elapsed >= timeout) break;
        TickType_t left = timeout - elapsed;
        if (xQueueReceive(pubacks, &got, left) != pdTRUE) break;
        if (got == mid) return true;
    }
    ESP_LOGW(TAG, "PUBACK timeout mid=%d", mid);
    return false;
}

bool netpie_wait_image_ack(const char *id, TickType_t timeout)
{
    TickType_t start = xTaskGetTickCount();
    image_ack_t ack;
    for (;;) {
        TickType_t elapsed = xTaskGetTickCount() - start;
        if (elapsed >= timeout) break;
        TickType_t left = timeout - elapsed;
        if (xQueueReceive(image_acks, &ack, left) != pdTRUE) break;
        if (strcmp(id, ack.id) == 0) return true;
    }
    return false;
}

bool netpie_receive_melody(netpie_melody_t *out, TickType_t timeout)
{
    return melodies && xQueueReceive(melodies, out, timeout) == pdTRUE;
}
