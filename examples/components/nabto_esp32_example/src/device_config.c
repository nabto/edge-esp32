#include "device_config.h"

#include <modules/mbedtls/nm_mbedtls_util.h>
#include <platform/np_allocator.h>
#include <platform/np_util.h>

#include "bootloader_random.h"
#include "esp_console.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* TAG = "device_config";

#define NVS_NAMESPACE "nabto_cfg"
#define KEY_WIFI_SSID "wifi_ssid"
#define KEY_WIFI_PASSWORD "wifi_pass"
#define KEY_PRODUCT_ID "product_id"
#define KEY_DEVICE_ID "device_id"
#define KEY_PRIVATE_KEY "priv_key"

static struct device_config config;
static bool initialized = false;

static void init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

/**
 * Load a string from NVS into buffer. If it is not in NVS use fallback.
 */
static void load_string(nvs_handle_t handle, const char* key, char* buffer, size_t bufferSize, const char* fallback)
{
    size_t length = bufferSize;
    if (nvs_get_str(handle, key, buffer, &length) == ESP_OK) {
        return;
    }
    strlcpy(buffer, fallback, bufferSize);
}

/**
 * Load a string of any length from NVS. The result is allocated with malloc.
 */
static char* load_string_alloc(nvs_handle_t handle, const char* key)
{
    size_t length = 0;
    if (nvs_get_str(handle, key, NULL, &length) != ESP_OK || length == 0) {
        return NULL;
    }
    char* str = malloc(length);
    if (str == NULL) {
        return NULL;
    }
    if (nvs_get_str(handle, key, str, &length) != ESP_OK) {
        free(str);
        return NULL;
    }
    return str;
}

static esp_err_t save_strings(const char* keys[], const char* values[], size_t count)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    for (size_t i = 0; i < count && err == ESP_OK; i++) {
        err = nvs_set_str(handle, keys[i], values[i]);
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

static bool compute_fingerprint(const char* privateKeyPem, char* fingerprintHex)
{
    uint8_t fingerprint[32];
    if (nm_mbedtls_get_fingerprint_from_private_key(privateKeyPem, fingerprint) != NABTO_EC_OK) {
        return false;
    }
    np_data_to_hex(fingerprint, sizeof(fingerprint), fingerprintHex);
    fingerprintHex[64] = 0;
    return true;
}

/**
 * Generate a new private key and store it in NVS.
 *
 * The key is generated before WiFi is started. Without WiFi or Bluetooth
 * running the ESP32 hardware RNG is only a true random source while
 * bootloader_random_enable is in effect, so it is enabled while the key is
 * generated.
 */
static char* generate_private_key(void)
{
    ESP_LOGI(TAG, "No private key found, generating a new one.");
    char* key = NULL;
    bootloader_random_enable();
    np_error_code ec = nm_mbedtls_util_create_private_key(&key);
    bootloader_random_disable();
    if (ec != NABTO_EC_OK || key == NULL) {
        ESP_LOGE(TAG, "Could not generate a private key.");
        return NULL;
    }

    char* result = strdup(key);
    np_free(key);
    if (result == NULL) {
        return NULL;
    }

    const char* keys[] = { KEY_PRIVATE_KEY };
    const char* values[] = { result };
    if (save_strings(keys, values, 1) != ESP_OK) {
        ESP_LOGE(TAG, "Could not store the private key in NVS.");
    }
    return result;
}

static void load_config(void)
{
    nvs_handle_t handle;
    ESP_ERROR_CHECK(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle));

    load_string(handle, KEY_WIFI_SSID, config.wifiSsid, sizeof(config.wifiSsid), CONFIG_EXAMPLE_WIFI_SSID);
    load_string(handle, KEY_WIFI_PASSWORD, config.wifiPassword, sizeof(config.wifiPassword), CONFIG_EXAMPLE_WIFI_PASSWORD);
    load_string(handle, KEY_PRODUCT_ID, config.productId, sizeof(config.productId), CONFIG_EXAMPLE_NABTO_PRODUCT_ID);
    load_string(handle, KEY_DEVICE_ID, config.deviceId, sizeof(config.deviceId), CONFIG_EXAMPLE_NABTO_DEVICE_ID);
    config.privateKeyPem = load_string_alloc(handle, KEY_PRIVATE_KEY);
    nvs_close(handle);

    if (config.privateKeyPem == NULL && strlen(CONFIG_EXAMPLE_NABTO_RAW_PRIVATE_KEY) == 0) {
        config.privateKeyPem = generate_private_key();
    }

    config.fingerprint[0] = 0;
    if (config.privateKeyPem != NULL && !compute_fingerprint(config.privateKeyPem, config.fingerprint)) {
        ESP_LOGE(TAG, "The stored private key is invalid. Run 'reset' to generate a new one.");
    }
}

static void restart_soon(void)
{
    printf("Restarting...\n");
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

static int cmd_wifi(int argc, char** argv)
{
    if (argc < 2 || argc > 3) {
        printf("Usage: wifi <ssid> [password]\n");
        return 1;
    }
    const char* ssid = argv[1];
    const char* password = argc == 3 ? argv[2] : "";
    if (strlen(ssid) == 0 || strlen(ssid) > DEVICE_CONFIG_SSID_MAX) {
        printf("The SSID must be 1 to %d characters.\n", DEVICE_CONFIG_SSID_MAX);
        return 1;
    }
    if (strlen(password) > DEVICE_CONFIG_PASSWORD_MAX) {
        printf("The password can be at most %d characters.\n", DEVICE_CONFIG_PASSWORD_MAX);
        return 1;
    }
    const char* keys[] = { KEY_WIFI_SSID, KEY_WIFI_PASSWORD };
    const char* values[] = { ssid, password };
    if (save_strings(keys, values, 2) != ESP_OK) {
        printf("Could not save the WiFi configuration.\n");
        return 1;
    }
    printf("WiFi configuration saved.\n");
    restart_soon();
    return 0;
}

static int cmd_nabto(int argc, char** argv)
{
    if (argc != 3) {
        printf("Usage: nabto <product-id> <device-id>\n");
        return 1;
    }
    if (strncmp(argv[1], "pr-", 3) != 0 || strncmp(argv[2], "de-", 3) != 0) {
        printf("The product id starts with 'pr-' and the device id with 'de-'.\n");
        return 1;
    }
    if (strlen(argv[1]) > DEVICE_CONFIG_ID_MAX || strlen(argv[2]) > DEVICE_CONFIG_ID_MAX) {
        printf("The ids can be at most %d characters.\n", DEVICE_CONFIG_ID_MAX);
        return 1;
    }
    const char* keys[] = { KEY_PRODUCT_ID, KEY_DEVICE_ID };
    const char* values[] = { argv[1], argv[2] };
    if (save_strings(keys, values, 2) != ESP_OK) {
        printf("Could not save the Nabto configuration.\n");
        return 1;
    }
    printf("Nabto configuration saved.\n");
    restart_soon();
    return 0;
}

static void print_config(void)
{
    printf("WiFi SSID:   %s\n", strlen(config.wifiSsid) ? config.wifiSsid : "(not set)");
    printf("Product id:  %s\n", strlen(config.productId) ? config.productId : "(not set)");
    printf("Device id:   %s\n", strlen(config.deviceId) ? config.deviceId : "(not set)");
    if (strlen(config.fingerprint)) {
        printf("Fingerprint: %s\n", config.fingerprint);
    } else {
        printf("Fingerprint: (from the menuconfig private key, printed when the device starts)\n");
    }
}

static int cmd_show(int argc, char** argv)
{
    (void)argc;
    (void)argv;
    print_config();
    return 0;
}

static int cmd_reset(int argc, char** argv)
{
    (void)argc;
    (void)argv;
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) {
        printf("Could not open NVS.\n");
        return 1;
    }
    esp_err_t err = nvs_erase_all(handle);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        printf("Could not erase the configuration.\n");
        return 1;
    }
    printf("Configuration and private key erased. A new key is generated on the next boot.\n");
    restart_soon();
    return 0;
}

static void start_console(void)
{
    esp_console_repl_t* repl = NULL;
    esp_console_repl_config_t replConfig = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    replConfig.prompt = "nabto>";
    replConfig.max_cmdline_length = 256;

    esp_console_dev_uart_config_t uartConfig = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    esp_err_t err = esp_console_new_repl_uart(&uartConfig, &replConfig, &repl);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Could not start the serial console (%s)", esp_err_to_name(err));
        return;
    }

    const esp_console_cmd_t commands[] = {
        { .command = "wifi", .help = "Set the WiFi network and restart. Quote an SSID with spaces.", .hint = "<ssid> [password]", .func = &cmd_wifi },
        { .command = "nabto", .help = "Set the Nabto product id and device id and restart.", .hint = "<product-id> <device-id>", .func = &cmd_nabto },
        { .command = "show", .help = "Show the configuration and the device fingerprint.", .hint = NULL, .func = &cmd_show },
        { .command = "reset", .help = "Erase the configuration and the private key and restart.", .hint = NULL, .func = &cmd_reset },
    };
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        ESP_ERROR_CHECK(esp_console_cmd_register(&commands[i]));
    }
    ESP_ERROR_CHECK(esp_console_register_help_command());
    ESP_ERROR_CHECK(esp_console_start_repl(repl));
}

void device_config_init(void)
{
    if (initialized) {
        return;
    }
    initialized = true;

    init_nvs();
    load_config();
    start_console();

    printf("\n");
    printf("==================== Nabto Edge device configuration ====================\n");
    print_config();

    bool missingWifi = strlen(config.wifiSsid) == 0;
    bool missingNabto = strlen(config.productId) == 0 || strlen(config.deviceId) == 0;
    if (missingWifi || missingNabto) {
        printf("\nThe device is not configured yet. In this serial console:\n");
        if (missingWifi) {
            printf("  wifi <ssid> [password]\n");
        }
        if (missingNabto) {
            printf("  Create a device in the Nabto Cloud Console (https://console.cloud.nabto.com)\n");
            if (strlen(config.fingerprint)) {
                printf("  and register the fingerprint %s for it, then run:\n", config.fingerprint);
            }
            printf("  nabto <product-id> <device-id>\n");
        }
        printf("Type 'help' for all commands.\n");
        printf("==========================================================================\n");
        // The commands which complete the configuration restart the device.
        while (true) {
            vTaskDelay(portMAX_DELAY);
        }
    }
    printf("Type 'help' in this serial console to change the configuration.\n");
    printf("==========================================================================\n");
}

const struct device_config* device_config_get(void)
{
    return &config;
}
