#pragma once
#include <cstdint>
#include "esp_bt.h"
typedef enum { ESP_BLE_PHY_1M = 1, ESP_BLE_PHY_2M = 2, ESP_BLE_PHY_CODED = 3 } esp_phy_t;
inline int esp_ble_gap_set_preferred_phy(esp_bt_phy_version_t, esp_phy_t, esp_phy_t) { return 0; }
