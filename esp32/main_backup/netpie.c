
#include "netpie.h"
#include "netpie_credentials.h"

#include "esp_log.h"
#include "esp_event.h"
#include "esp_err.h"
#include "mqtt_client.h"

static const char *TAG = "NETPIE";

static esp_mqtt_client_handle_t client = NULL;

static void mqtt_event_handler(
    void *handler_args,
    esp_event_base_t base,
    int32_t event_id,
    void *event_data)
{
    switch ((esp_mqtt_event_id_t)event_id) {

        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "Connected to NETPIE!");
            break;

        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "Disconnected from NETPIE");
            break;

        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "MQTT connection error");
            break;

        default:
            break;
    }
}

void netpie_start(void)
{
    // Prevent creating multiple MQTT clients
    if (client != NULL) {
        return;
    }

    const esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = NETPIE_BROKER_URI,

        .credentials.client_id = NETPIE_CLIENT_ID,
        .credentials.username = NETPIE_TOKEN,

        .session.protocol_ver = MQTT_PROTOCOL_V_3_1_1,

        .network.reconnect_timeout_ms = 5000,
    };

    client = esp_mqtt_client_init(&mqtt_cfg);

    if (client == NULL) {
        ESP_LOGE(TAG, "Failed to initialize MQTT client");
        return;
    }

    ESP_ERROR_CHECK(
        esp_mqtt_client_register_event(
            client,
            ESP_EVENT_ANY_ID,
            mqtt_event_handler,
            NULL
        )
    );

    ESP_ERROR_CHECK(
        esp_mqtt_client_start(client)
    );

    ESP_LOGI(TAG, "MQTT client started");
}
