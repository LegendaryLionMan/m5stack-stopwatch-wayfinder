#pragma once
#include <cstdint>
typedef enum { ESP_GATT_CONN_ESTABLISH = 0, ESP_GATT_CONN_TERMINATE = 1 } esp_gatt_conn_status_t;
typedef struct {
    esp_gatt_conn_status_t status;
    uint16_t conn_id;
} esp_ble_gatts_conn_cb_param_t;
typedef struct {
    esp_ble_gatts_conn_cb_param_t connect;
} esp_ble_gatts_cb_param_t;
