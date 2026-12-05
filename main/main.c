#include <stdlib.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_heap_caps.h"
#include "cJSON.h"

#include "asic_result_task.h"
#include "create_jobs_task.h"
#include "hashrate_monitor_task.h"
#include "fan_controller_task.h"
#include "statistics_task.h"
#include "global_state.h"
#include "system.h"
#include "http_server.h"
#include "protocol_coordinator.h"
#include "pool_split.h"
#include "discord_alerts.h"
#include "costean/costean_core.h"
#include "i2c_bitaxe.h"
#include "adc.h"
#include "nvs_config.h"
#include "self_test.h"
#include "asic.h"
#include "bap/bap.h"
#include "device_config.h"
#include "connect.h"
#include "asic_reset.h"
#include "asic_init.h"
#include "task_monitor.h"
#include "filesystem.h"
#include "log_buffer.h"
#include "setup_ble.h"
#include "esp_ota_ops.h"
#include "costean/boot_guard.h"

static GlobalState GLOBAL_STATE;

static const char * TAG = "bitaxe";

#define DEFAULT_GPIO_I2C_SDA CONFIG_GPIO_I2C_SDA
#define DEFAULT_GPIO_I2C_SCL CONFIG_GPIO_I2C_SCL

#ifdef CONFIG_COSTEAN_STACK_WATCH
#include "esp_timer.h"
static void costean_stack_watch_task(void *arg)
{
    static TaskStatus_t st[48];
    while (1) {
        UBaseType_t n = uxTaskGetSystemState(st, 48, NULL);
        printf("STACKWATCH t=%llds heap_int=%u heap_min_int=%u wifi='%s' link=%d phase=%d\n", esp_timer_get_time() / 1000000,
               (unsigned) heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned) heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
               GLOBAL_STATE.SYSTEM_MODULE.wifi_status, (int) wifi_link_state(), (int) boot_guard_phase());
        for (UBaseType_t i = 0; i < n; i++) printf("  STACKWATCH %-16s free=%u\n", st[i].pcTaskName, (unsigned) st[i].usStackHighWaterMark);
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
#endif

static void heap_alloc_failed_hook(size_t requested_size, uint32_t caps, const char *function_name)
{
    if (caps & MALLOC_CAP_SPIRAM) {
        ESP_EARLY_LOGE(TAG, "%s failed to allocate %zu bytes from PSRAM", function_name, requested_size);
        abort();
    }
}

static void *cjson_malloc_psram(size_t size)
{
    if (esp_psram_is_initialized()) {
        return heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    }
    return malloc(size);
}

static void cjson_free_psram(void *ptr)
{
    free(ptr);
}

void app_main(void)
{
    ESP_ERROR_CHECK(heap_caps_register_failed_alloc_callback(heap_alloc_failed_hook));

    cJSON_Hooks hooks = {
        .malloc_fn = cjson_malloc_psram,
        .free_fn = cjson_free_psram
    };
    cJSON_InitHooks(&hooks);
    if (esp_psram_is_initialized()) {
        GLOBAL_STATE.psram_is_available = true;
        log_buffer_init();
    } else {
        ESP_LOGE(TAG, "No PSRAM available on ESP32 device!");
    }

    ESP_LOGI(TAG, "Welcome to the bitaxe - FOSS || GTFO!");

    if (xTaskCreateWithCaps(cpu_monitor_task, "cpu_monitor", 4096, (void *)&GLOBAL_STATE, 1, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "Error creating cpu monitor task");
    }
#ifdef CONFIG_ENABLE_TASK_MONITOR
    if (xTaskCreateWithCaps(task_monitor_task, "task_monitor", 8192, NULL, 1, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "Error creating task monitor task");
    }
#endif
  
#ifdef CONFIG_COSTEAN_STACK_WATCH
    xTaskCreate(costean_stack_watch_task, "stackwatch", 4096, NULL, 1, NULL);
#endif
    // Initialize RST pin to low early to minimize ASIC power consumption
    ESP_ERROR_CHECK(asic_hold_reset_low());
    ESP_LOGI(TAG, "RST pin initialized to low");

    // Allow the ASIC reset line to settle before continuing startup.
    vTaskDelay(100 / portTICK_PERIOD_MS);
    // Init ADC
    ADC_init();

    // initialize the ESP32 NVS
    if (nvs_config_init() != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init NVS");
        return;
    }

    // Costean OS: record why the previous run ended and decide on safe mode (after repeated quick crashes).
    boot_guard_init();
    boot_guard_set_phase(BG_PHASE_BOOT);
    bool safe_mode = boot_guard_safe_mode();

    // Check firmware version migration (resets useCustomWWW on update/downgrade)
    SYSTEM_check_firmware_migration();

    // Confirm app validity for OTA rollback
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t ota_state;
    if (esp_ota_get_state_partition(running, &ota_state) == ESP_OK) {
        if (ota_state == ESP_OTA_IMG_PENDING_VERIFY) {
            ESP_LOGI(TAG, "First boot after OTA update, confirming app validity");
            esp_ota_mark_app_valid_cancel_rollback();
        }
    }

    // Ensure SSID is initialized before any screen/self-test uses it.
    GLOBAL_STATE.SYSTEM_MODULE.ssid = nvs_config_get_string(NVS_CONFIG_WIFI_SSID);
    if (GLOBAL_STATE.SYSTEM_MODULE.ssid == NULL) {
        ESP_LOGW(TAG, "No SSID configured in NVS, using empty string");
        GLOBAL_STATE.SYSTEM_MODULE.ssid = strdup("");
        if (GLOBAL_STATE.SYSTEM_MODULE.ssid == NULL) {
            ESP_LOGE(TAG, "Failed to allocate memory for SSID");
            return;
        }
    }

    if (device_config_init(&GLOBAL_STATE) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init device config");
        return;
    }

    // Init I2C
    if (GLOBAL_STATE.DEVICE_CONFIG.pins.i2c != NULL) {
        ESP_ERROR_CHECK(i2c_bitaxe_init(GLOBAL_STATE.DEVICE_CONFIG.pins.i2c->sda, GLOBAL_STATE.DEVICE_CONFIG.pins.i2c->scl));
        ESP_LOGI(TAG, "I2C initialized successfully");
    } else {
        ESP_LOGI(TAG, "I2C pins not configured for board; skipping I2C initialization");
    }

    // wait for I2C to init
    vTaskDelay(100 / portTICK_PERIOD_MS);

    if (self_test_init(&GLOBAL_STATE) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init self test");
        return;
    }

    SYSTEM_init_system(&GLOBAL_STATE);
    if (scoreboard_init(&GLOBAL_STATE.SYSTEM_MODULE.scoreboard) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init scoreboard");
    }

    if (!GLOBAL_STATE.SELF_TEST_MODULE.is_active) {
        boot_guard_set_phase(BG_PHASE_WIFI_START);
        wifi_init(&GLOBAL_STATE);
    }
    // A reset counts as "quick" only if it comes within the first 2 minutes.
    boot_guard_start_stable_timer();

    esp_err_t system_init_ret = SYSTEM_init_peripherals(&GLOBAL_STATE);
    
    if (system_init_ret == ESP_OK) {
        if (xTaskCreate(POWER_MANAGEMENT_task, "power management", 8192, (void *) &GLOBAL_STATE, 10, NULL) != pdPASS) {
            ESP_LOGE(TAG, "Error creating power management task");
        }
        if (!GLOBAL_STATE.SELF_TEST_MODULE.is_active) {
            if (xTaskCreate(FAN_CONTROLLER_task, "fan_controller", 8192, (void *) &GLOBAL_STATE, 5, NULL) != pdPASS) {
                ESP_LOGE(TAG, "Error creating fan controller task");
            }
        }
    } else {
        ESP_LOGE(TAG, "Critical peripheral initialization failure (%s). Entering degraded mode.",
                 esp_err_to_name(system_init_ret));
    }
    
    // Read version info (from SPIFFS if custom WWW is active)
    SYSTEM_init_versions(&GLOBAL_STATE);

    if (!GLOBAL_STATE.SELF_TEST_MODULE.is_active) {
        // start the API for AxeOS
        start_rest_server(&GLOBAL_STATE);
    }

    // Pre-cache partition descriptions and space usage percentage
    SYSTEM_init_partitions(&GLOBAL_STATE);

    // Initialize BAP interface
    esp_err_t bap_ret = BAP_init(&GLOBAL_STATE);
    if (bap_ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize BAP interface: %d", bap_ret);
        // Continue anyway, as BAP is not critical for core functionality
    }

    // While the device is still in setup mode (config AP up but no WiFi
    // connection), expose the BLE provisioning service so the miner can be
    // configured over Bluetooth. A short grace period avoids spinning up BLE on
    // a normal boot that connects within a few seconds. setup_ble_start() is
    // idempotent and only takes effect once the AP is actually enabled.
    //
    // Costean OS (costean.6): with a saved network, BLE is no longer started 5 s into a normal join (that put BLE
    // on the radio exactly while the miner was getting its IP, then tore it down again on connect). It only starts
    // with no Wi-Fi saved, or after the saved network has failed for 90 s. Never in safe mode.
    bool has_ssid = GLOBAL_STATE.SYSTEM_MODULE.ssid && GLOBAL_STATE.SYSTEM_MODULE.ssid[0] != '\0';
    int setup_ble_grace_ms = 0;
    bool ble_started = false;
    while (!GLOBAL_STATE.SYSTEM_MODULE.is_connected) {
        if (!GLOBAL_STATE.SELF_TEST_MODULE.is_active) {
            wifi_link_t link = wifi_link_state();
            boot_guard_set_phase(link == WIFI_LINK_DHCP ? BG_PHASE_DHCP : link == WIFI_LINK_JOINING ? BG_PHASE_JOINING : BG_PHASE_WIFI_START);
            boot_guard_note_wifi(GLOBAL_STATE.SYSTEM_MODULE.wifi_status);
        }
        int ble_grace = has_ssid ? 90000 : 5000;
        if (!safe_mode && GLOBAL_STATE.SYSTEM_MODULE.ap_enabled && setup_ble_grace_ms >= ble_grace) {
            setup_ble_start(&GLOBAL_STATE);
            ble_started = true;
        }
        setup_ble_grace_ms += 100;
        vTaskDelay(100 / portTICK_PERIOD_MS);
    }
    boot_guard_set_phase(BG_PHASE_GOT_IP);
    boot_guard_note_wifi(GLOBAL_STATE.SYSTEM_MODULE.wifi_status);

    // Connected to WiFi: tear down the setup BLE service to free the radio (only if it was started).
    if (ble_started) {
        setup_ble_stop();
    }

    if (safe_mode && !GLOBAL_STATE.SELF_TEST_MODULE.is_active) {
        // Safe mode: Wi-Fi and the web UI only. The ASIC stays in reset, no mining or Costean services start, so a
        // crash in any of them cannot loop. The OLED and the web UI explain how to leave safe mode.
        static char safe_msg[320];
        char why[120];
        boot_guard_describe_last(why, sizeof(why));
        snprintf(safe_msg, sizeof(safe_msg), "Mining paused after repeated restarts%s%s. Open http://%s and tap Restart normally.",
                 why[0] ? ": " : "", why, GLOBAL_STATE.SYSTEM_MODULE.ip_addr_str);
        GLOBAL_STATE.SYSTEM_MODULE.asic_status = safe_msg;
        boot_guard_set_phase(BG_PHASE_RUNNING);
        ESP_LOGW(TAG, "Safe mode: %s", safe_msg);
        return;
    }

    queue_init(&GLOBAL_STATE.stratum_queue);

    // The self-test feeds create_jobs_task a hardcoded stratum V1 mock job.
    // SYSTEM_init_system() picked the protocol from the configured pool, so pin
    // V1 here — before create_jobs_task latches it — or an SV2-configured device
    // would cast the mock mining_notify to sv2_job_t.
    if (GLOBAL_STATE.SELF_TEST_MODULE.is_active) {
        GLOBAL_STATE.stratum_protocol = STRATUM_PROTOCOL_V1;
    }

    boot_guard_set_phase(BG_PHASE_ASIC_INIT);
    if (system_init_ret == ESP_OK) {
        if (asic_initialize(&GLOBAL_STATE, ASIC_INIT_COLD_BOOT, 0) == 0) {
            if (!GLOBAL_STATE.SELF_TEST_MODULE.is_active) {
                return;
            }

            self_test_show_message(&GLOBAL_STATE, GLOBAL_STATE.SYSTEM_MODULE.asic_status);
            system_init_ret = ESP_FAIL;
        } else {
            if (xTaskCreate(create_jobs_task, "stratum miner", 8192, (void *) &GLOBAL_STATE, 20, NULL) != pdPASS) {
                ESP_LOGE(TAG, "Error creating stratum miner task");
            }
            if (xTaskCreate(ASIC_result_task, "asic result", 8192, (void *) &GLOBAL_STATE, 15, NULL) != pdPASS) {
                ESP_LOGE(TAG, "Error creating asic result task");
            }

            if (xTaskCreateWithCaps(hashrate_monitor_task, "hashrate monitor", 8192, (void *) &GLOBAL_STATE, 5, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
                ESP_LOGE(TAG, "Error creating hashrate monitor task");
            }
            if (xTaskCreateWithCaps(statistics_task, "statistics", 8192, (void *) &GLOBAL_STATE, 3, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
                ESP_LOGE(TAG, "Error creating statistics task");
            }
        }
    }

    boot_guard_set_phase(BG_PHASE_SERVICES);
    if (!GLOBAL_STATE.SELF_TEST_MODULE.is_active) {
        discord_alerts_start(&GLOBAL_STATE);
        costean_init(&GLOBAL_STATE);
        pool_split_init(&GLOBAL_STATE);
        if (pool_split_is_active()) {
            if (xTaskCreateWithCaps(pool_split_manager_task, "pool split", 8192, (void *) &GLOBAL_STATE, 5, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
                ESP_LOGE(TAG, "Error creating pool split manager task");
            }
        } else {
            protocol_coordinator_init(&GLOBAL_STATE);
            if (xTaskCreateWithCaps(protocol_coordinator_task, "protocol coord", 12288, (void *) &GLOBAL_STATE, 5, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
                ESP_LOGE(TAG, "Error creating protocol coordinator task");
            }
        }
    }

    boot_guard_set_phase(BG_PHASE_RUNNING);
    if (GLOBAL_STATE.SELF_TEST_MODULE.is_active) {
        GLOBAL_STATE.SELF_TEST_MODULE.system_init_ret = system_init_ret;
        if (xTaskCreateWithCaps(self_test_task, "self_test", 8192, (void *) &GLOBAL_STATE, 10, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
            ESP_LOGE(TAG, "Error creating self test task");
        }
    }
}
