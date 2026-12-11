#ifndef DEVICE_CONFIG_H_
#define DEVICE_CONFIG_H_

#include <stdbool.h>

/**
 * Runtime configuration of the examples.
 *
 * The configuration is stored in the NVS namespace "nabto_cfg" and is set
 * from the serial console (type "help" in a serial monitor). Values which
 * are not in NVS fall back to the CONFIG_EXAMPLE_* values from menuconfig,
 * so a locally built firmware with a filled in menuconfig works without
 * using the console.
 *
 * If no private key is stored and none is set in menuconfig, a key is
 * generated on first boot and stored in NVS.
 */

#define DEVICE_CONFIG_SSID_MAX 32
#define DEVICE_CONFIG_PASSWORD_MAX 64
#define DEVICE_CONFIG_ID_MAX 64

struct device_config {
    char wifiSsid[DEVICE_CONFIG_SSID_MAX + 1];
    char wifiPassword[DEVICE_CONFIG_PASSWORD_MAX + 1];
    char productId[DEVICE_CONFIG_ID_MAX + 1];
    char deviceId[DEVICE_CONFIG_ID_MAX + 1];
    // PEM encoded private key, NULL if the raw key from menuconfig is used.
    char* privateKeyPem;
    // Hex encoded fingerprint of privateKeyPem, empty if privateKeyPem is NULL.
    char fingerprint[65];
};

/**
 * Initialize NVS, load the configuration, generate a private key if needed
 * and start the serial console.
 *
 * If the WiFi or Nabto configuration is missing this function prints what
 * to do and does not return. The console commands which set the missing
 * values restart the device.
 *
 * It can be called more than once, later calls do nothing.
 */
void device_config_init(void);

/**
 * Get the configuration loaded by device_config_init.
 */
const struct device_config* device_config_get(void);

#endif
