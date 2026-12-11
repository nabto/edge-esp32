#include <nabto/nabto_device.h>
#include <nabto/nabto_device_experimental.h>
#include <nn/log.h>
#include <string.h>

#include <platform/np_util.h>

#include "device_config.h"
#include "device_event_handler.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "lwip/err.h"
#include "lwip/sys.h"
#include "nvs_flash.h"

static const char* TAG = "nabto_esp32_example";

#define EXAMPLE_NABTO_RAW_PRIVATE_KEY CONFIG_EXAMPLE_NABTO_RAW_PRIVATE_KEY

static NabtoDeviceError set_raw_private_key_from_menuconfig(NabtoDevice* dev)
{
    if (strlen(EXAMPLE_NABTO_RAW_PRIVATE_KEY) != 64) {
        ESP_LOGE(TAG, "The menuconfig private key is not a 64 character long hex string.");
    }

    uint8_t key[32];

    if(!np_hex_to_data(EXAMPLE_NABTO_RAW_PRIVATE_KEY, key, sizeof(key))) {
        ESP_LOGE(TAG, "Cannot convert the menuconfig private key from hex to bytes");
        return NABTO_DEVICE_EC_FAILED;
    }

    return nabto_device_set_private_key_secp256r1(dev, key, sizeof(key));
}

NabtoDeviceError nabto_esp32_example_set_id_and_key(NabtoDevice *dev)
{
    const struct device_config* config = device_config_get();

    NabtoDeviceError err =
        nabto_device_set_product_id(dev, config->productId);
    if (err != NABTO_DEVICE_EC_OK) {
        return err;
    }
    ESP_LOGI(TAG, "Setting nabto product id : %s", config->productId);

    err = nabto_device_set_device_id(dev, config->deviceId);
    if (err != NABTO_DEVICE_EC_OK) {
        return err;
    }
    ESP_LOGI(TAG, "Setting nabto device id : %s", config->deviceId);

    if (config->privateKeyPem != NULL) {
        err = nabto_device_set_private_key(dev, config->privateKeyPem);
    } else {
        err = set_raw_private_key_from_menuconfig(dev);
    }
    if (err != NABTO_DEVICE_EC_OK) {
        return err;
    }

    char* fingerprint = NULL;
    err = nabto_device_get_device_fingerprint(dev, &fingerprint);
    if (err != NABTO_DEVICE_EC_OK) {
        return err;
    }

    ESP_LOGI(TAG, "The fingerprint for the device is: %s", fingerprint);
    nabto_device_string_free(fingerprint);


    return err;
}
