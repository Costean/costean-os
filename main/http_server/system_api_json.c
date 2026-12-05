#include <stdio.h>
#include <string.h>
#include "esp_partition.h"
#include "esp_image_format.h"
#include "esp_wifi.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "global_state.h"
#include "system_api_json.h"
#include "system.h"
#include "nvs_config.h"
#include "nvs.h"
#include "pool_split.h"
#include "discord_alerts.h"
#include "sv2_protocol.h"
#include "vcore.h"
#include "connect.h"
#include "hashrate_monitor_task.h"
#include "cjson_utils.h"
#include "statistics_task.h"
#include "stratum_v2_task.h"
#include "asic.h"
#include "costean/boot_guard.h"

// costean.9: boot slot label, refreshed only from tasks with an internal-RAM stack (main task at start-up, HTTP server
// after an OTA switch). Never touch flash mappings from system_api_get_full_json(): the WebSocket API task calls it.
static char s_boot_label[17];

void system_api_refresh_boot_partition(void)
{
    (void) esp_ota_get_running_partition();   // IDF caches this on first use; make that first use happen here
    const esp_partition_t *boot = esp_ota_get_boot_partition();
    snprintf(s_boot_label, sizeof(s_boot_label), "%s", boot ? boot->label : "");
}


static const char *get_reset_reason_str(esp_reset_reason_t reason)
{
    switch (reason) {
        case ESP_RST_UNKNOWN:    return "Reset reason can not be determined";
        case ESP_RST_POWERON:    return "Reset due to power-on event";
        case ESP_RST_EXT:        return "Reset by external pin (not applicable for ESP32)";
        case ESP_RST_SW:         return "Software reset via esp_restart";
        case ESP_RST_PANIC:      return "Software reset due to exception/panic";
        case ESP_RST_INT_WDT:    return "Reset (software or hardware) due to interrupt watchdog";
        case ESP_RST_TASK_WDT:   return "Reset due to task watchdog";
        case ESP_RST_WDT:        return "Reset due to other watchdogs";
        case ESP_RST_DEEPSLEEP:  return "Reset after exiting deep sleep mode";
        case ESP_RST_BROWNOUT:   return "Brownout reset (software or hardware)";
        case ESP_RST_SDIO:       return "Reset over SDIO";
        case ESP_RST_USB:        return "Reset by USB peripheral";
        case ESP_RST_JTAG:       return "Reset by JTAG";
        case ESP_RST_EFUSE:      return "Reset due to efuse error";
        case ESP_RST_PWR_GLITCH: return "Reset due to power glitch detected";
        case ESP_RST_CPU_LOCKUP: return "Reset due to CPU lock up (double exception)";
        default:                 return "Unknown reset";
    }
}

static void system_api_add_telemetry(cJSON *root, GlobalState *g) {
    if (!root || !g) return;

    // Power Group
    cJSON_AddFloatToObject(root, "power", g->POWER_MANAGEMENT_MODULE.power);
    cJSON_AddFloatToObject(root, "voltage", g->POWER_MANAGEMENT_MODULE.voltage);
    cJSON_AddFloatToObject(root, "current", g->POWER_MANAGEMENT_MODULE.current);
    cJSON_AddFloatToObject(root, "temp", g->POWER_MANAGEMENT_MODULE.chip_temp_avg);
    cJSON_AddFloatToObject(root, "temp2", g->POWER_MANAGEMENT_MODULE.chip_temp2_avg);
    cJSON_AddFloatToObject(root, "vrTemp", g->POWER_MANAGEMENT_MODULE.vr_temp);
    cJSON_AddFloatToObject(root, "coreVoltageActual", g->POWER_MANAGEMENT_MODULE.core_voltage);
    cJSON_AddFloatToObject(root, "actualFrequency", g->POWER_MANAGEMENT_MODULE.actual_frequency);
    cJSON_AddFloatToObject(root, "expectedHashrate", g->POWER_MANAGEMENT_MODULE.expected_hashrate);
    cJSON_AddNumberToObject(root, "fanspeed", g->POWER_MANAGEMENT_MODULE.fan_perc);
    cJSON_AddNumberToObject(root, "fanrpm", g->POWER_MANAGEMENT_MODULE.fan_rpm);
    cJSON_AddNumberToObject(root, "fan2rpm", g->POWER_MANAGEMENT_MODULE.fan2_rpm);

    // Hashrate / Mining Group
    cJSON_AddFloatToObject(root, "hashRate", g->SYSTEM_MODULE.current_hashrate);
    cJSON_AddFloatToObject(root, "hashRate_1m", g->SYSTEM_MODULE.hashrate_1m);
    cJSON_AddFloatToObject(root, "hashRate_10m", g->SYSTEM_MODULE.hashrate_10m);
    cJSON_AddFloatToObject(root, "hashRate_1h", g->SYSTEM_MODULE.hashrate_1h);
    cJSON_AddFloatToObject(root, "errorPercentage", g->SYSTEM_MODULE.error_percentage);
    cJSON_AddNumberToObject(root, "sharesAccepted", g->SYSTEM_MODULE.shares_accepted);
    cJSON_AddNumberToObject(root, "sharesRejected", g->SYSTEM_MODULE.shares_rejected);
    cJSON_AddNumberToObject(root, "sharesPending", g->SYSTEM_MODULE.shares_pending);
    cJSON_AddNumberToObject(root, "bestDiff", g->SYSTEM_MODULE.best_nonce_diff);
    cJSON_AddNumberToObject(root, "bestSessionDiff", g->SYSTEM_MODULE.best_session_nonce_diff);
    cJSON_AddNumberToObject(root, "poolDifficulty", g->pool_difficulty);
    cJSON_AddFloatToObject(root, "responseTime", g->SYSTEM_MODULE.response_time);
    cJSON_AddNumberToObject(root, "responseShareBatch", g->SYSTEM_MODULE.response_share_batch);
    cJSON_AddFloatToObject(root, "processTime", g->SYSTEM_MODULE.process_time);
    cJSON_AddNumberToObject(root, "workReceived", g->SYSTEM_MODULE.work_received);

    // Dynamic Block Info
    cJSON_AddNumberToObject(root, "blockFound", g->SYSTEM_MODULE.block_found);
    cJSON_AddBoolToObject(root, "showNewBlock", g->SYSTEM_MODULE.show_new_block);
    if (g->block_height > 0) {
        cJSON_AddNumberToObject(root, "blockHeight", g->block_height);
        cJSON_AddStringToObject(root, "scriptsig", g->scriptsig);
        cJSON_AddNumberToObject(root, "networkDifficulty", g->network_nonce_diff);
        cJSON_AddNumberToObject(root, "coinbaseValueTotalSatoshis", g->coinbase_value_total_satoshis);
        cJSON_AddNumberToObject(root, "coinbaseValueUserSatoshis", g->coinbase_value_user_satoshis);
    }

    // Dynamic System Stats
    cJSON_AddNumberToObject(root, "freeHeap", esp_get_free_heap_size());
    cJSON_AddNumberToObject(root, "freeHeapInternal", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(root, "freeHeapSpiram", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    cJSON_AddNumberToObject(root, "minFreeHeap", esp_get_minimum_free_heap_size());
    cJSON_AddNumberToObject(root, "maxAllocHeap", heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(root, "uptimeSeconds", g->SYSTEM_MODULE.uptime_seconds);
    cJSON_AddNumberToObject(root, "totalUptimeSeconds", SYSTEM_noinit_get_total_uptime_seconds());
    cJSON_AddNumberToObject(root, "totalHashes", SYSTEM_noinit_get_total_hashes());
    cJSON_AddNumberToObject(root, "totalLog2Work", SYSTEM_noinit_get_total_log2_work());
    cJSON_AddFloatToObject(root, "cpuUsage", g->SYSTEM_MODULE.cpu_usage);
    cJSON_AddBoolToObject(root, "miningPaused", g->SYSTEM_MODULE.mining_paused);
    cJSON_AddNumberToObject(root, "overheat_mode", g->SYSTEM_MODULE.overheat_mode ? 1 : 0);
    cJSON_AddStringToObject(root, "wifiStatus", g->SYSTEM_MODULE.wifi_status);

    int8_t rssi = -90;
    get_wifi_current_rssi(&rssi);
    cJSON_AddNumberToObject(root, "wifiRSSI", rssi);

    // Faults
    if (g->SYSTEM_MODULE.power_fault > 0) {
        cJSON_AddStringToObject(root, "power_fault", VCORE_get_fault_string(g));
    }
    if (g->SYSTEM_MODULE.hardware_fault) {
        cJSON_AddStringToObject(root, "hardware_fault", g->SYSTEM_MODULE.hardware_fault_msg);
    }
}

static void system_api_add_config(cJSON *root, GlobalState *g) {
    if (!root || !g) return;

    // Versions
    cJSON_AddStringToObject(root, "version", g->SYSTEM_MODULE.version ? g->SYSTEM_MODULE.version : "Unknown");
    cJSON_AddStringToObject(root, "axeOSVersion", g->SYSTEM_MODULE.axeOSVersion ? g->SYSTEM_MODULE.axeOSVersion : "Unknown");
    cJSON_AddStringToObject(root, "idfVersion", esp_get_idf_version());
    cJSON_AddStringToObject(root, "boardVersion", g->DEVICE_CONFIG.board_version ? g->DEVICE_CONFIG.board_version : "Unknown");

    // Hardware Details
    cJSON_AddNumberToObject(root, "maxPower", g->DEVICE_CONFIG.family.max_power);
    cJSON_AddNumberToObject(root, "nominalVoltage", g->DEVICE_CONFIG.family.nominal_voltage);
    cJSON_AddNumberToObject(root, "smallCoreCount", g->DEVICE_CONFIG.family.asic.small_core_count);
    cJSON_AddStringToObject(root, "ASICModel", g->DEVICE_CONFIG.family.asic.name ? g->DEVICE_CONFIG.family.asic.name : "Unknown");
    cJSON_AddNumberToObject(root, "isPSRAMAvailable", g->psram_is_available ? 1 : 0);
    cJSON_AddStringToObject(root, "resetReason", get_reset_reason_str(esp_reset_reason()));
    {   // Costean OS: settings-storage health, to tell a full or failing NVS apart from a UI problem
        nvs_stats_t ns;
        cJSON_AddNumberToObject(root, "nvsWriteErrors", nvs_config_write_errors());
        if (nvs_get_stats(NULL, &ns) == ESP_OK) {
            cJSON_AddNumberToObject(root, "nvsUsedEntries", ns.used_entries);
            cJSON_AddNumberToObject(root, "nvsFreeEntries", ns.free_entries);
        }
    }
    
    const esp_partition_t *running = esp_ota_get_running_partition();
    cJSON_AddStringToObject(root, "runningPartition", running ? running->label : "Unknown");
    {   // Costean OS: lets the Update page prove an update really ran (boot slot + build time)
        // costean.9: cached label only. esp_ota_get_boot_partition() maps the otadata sector into the cache, which
        // asserts (s_task_stack_is_sane_when_cache_frozen) when called from a task whose stack is in PSRAM - this
        // function also runs in the WebSocket API task (PSRAM stack), and that crashed the miner whenever the web UI
        // was open (costean.5 to costean.8).
        cJSON_AddStringToObject(root, "bootPartition", s_boot_label[0] ? s_boot_label : "Unknown");
        const esp_app_desc_t *d = esp_app_get_description();
        char built[40];
        snprintf(built, sizeof(built), "%s %s", d->date, d->time);
        cJSON_AddStringToObject(root, "firmwareBuilt", built);
    }

    uint8_t mac[6];
    esp_wifi_get_mac(WIFI_IF_STA, mac);
    char formattedMac[18];
    snprintf(formattedMac, sizeof(formattedMac), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    cJSON_AddStringToObject(root, "macAddr", formattedMac);

    char *hostname = nvs_config_get_string(NVS_CONFIG_HOSTNAME);
    cJSON_AddStringToObject(root, "hostname", hostname ? hostname : "Unknown");
    free(hostname);

    // Network Config
    char *ssid = nvs_config_get_string(NVS_CONFIG_WIFI_SSID);
    cJSON_AddStringToObject(root, "ssid", ssid ? ssid : "Unknown");
    free(ssid);

    cJSON_AddStringToObject(root, "ipv4", g->SYSTEM_MODULE.ip_addr_str);
    cJSON_AddStringToObject(root, "ipv6", g->SYSTEM_MODULE.ipv6_addr_str);
    cJSON_AddNumberToObject(root, "apEnabled", g->SYSTEM_MODULE.ap_enabled ? 1 : 0);
    // Costean OS (costean.6): why the last Wi-Fi join failed, and why the previous run ended.
    {
        wifi_fail_t wf = wifi_last_fail();
        wifi_link_t wl = wifi_link_state();
        cJSON_AddStringToObject(root, "wifiLink", wl == WIFI_LINK_UP ? "up" : wl == WIFI_LINK_DHCP ? "dhcp" : wl == WIFI_LINK_JOINING ? "joining" : "idle");
        cJSON_AddNumberToObject(root, "wifiFailReason", wifi_last_disconnect_reason());
        cJSON_AddStringToObject(root, "wifiFailCode", wifi_fail_code(wf));
        cJSON_AddStringToObject(root, "wifiFailText", wifi_fail_text(wf));
        cJSON_AddStringToObject(root, "wifiFailHint", wifi_fail_hint(wf));
        cJSON_AddNumberToObject(root, "wifiRetries", wifi_retry_count());
        const bg_state_t *bg = boot_guard_state();
        char last[160];
        boot_guard_describe_last(last, sizeof(last));
        cJSON_AddStringToObject(root, "lastResetReason", bg_reason_text(bg->last_reason));
        cJSON_AddNumberToObject(root, "lastResetCode", bg->last_reason);
        cJSON_AddStringToObject(root, "lastResetPhase", bg->last_phase ? bg_phase_text(bg->last_phase) : "");
        cJSON_AddBoolToObject(root, "lastResetUnexpected", bg->last_unexpected);
        cJSON_AddStringToObject(root, "lastResetText", last);
        cJSON_AddStringToObject(root, "lastResetWifi", boot_guard_last_wifi());
        cJSON_AddNumberToObject(root, "bootCount", bg->boots);
        cJSON_AddNumberToObject(root, "quickResets", bg->quick);
        cJSON_AddNumberToObject(root, "safeMode", bg->safe ? 1 : 0);
    }
    cJSON_AddStringToObject(root, "apSsid", g->SYSTEM_MODULE.ap_ssid);   // setup hotspot name (Costean OS setup page)

    // Pool Configuration
    cJSON_AddStringToObject(root, "poolConnectionInfo", g->SYSTEM_MODULE.pool_connection_info);
    cJSON_AddNumberToObject(root, "isUsingFallbackStratum", g->SYSTEM_MODULE.is_using_fallback ? 1 : 0);
    
    uint16_t prim_idx = g->SYSTEM_MODULE.primary_pool_index;
    uint16_t sec_idx = g->SYSTEM_MODULE.secondary_pool_index;

    // The pool this miner is actually mining on right now (not the configured order): the fallback
    // while failed over (or when "use fallback" is chosen), else the main pool. -1 while split runs.
    cJSON_AddNumberToObject(root, "activePoolIndex", pool_split_is_active() ? -1 : (g->SYSTEM_MODULE.is_using_fallback ? sec_idx : prim_idx));
    cJSON_AddStringToObject(root, "activePoolRole", pool_split_is_active() ? "split" : (g->SYSTEM_MODULE.is_using_fallback ? "fallback" : "primary"));
    // Live TLS on the pool that is actually mining (0 while split runs, or when that session is plain / down).
    {
        uint16_t active_tls = 0;
        if (!pool_split_is_active()) {
            uint16_t idx = g->SYSTEM_MODULE.is_using_fallback ? sec_idx : prim_idx;
            if (idx < MAX_POOLS) active_tls = g->SYSTEM_MODULE.pools[idx].tls_connected;
        }
        cJSON_AddNumberToObject(root, "activeTls", active_tls);
    }
    cJSON_AddNumberToObject(root, "primaryPoolIndex", prim_idx);
    cJSON_AddNumberToObject(root, "secondaryPoolIndex", sec_idx);
    cJSON_AddNumberToObject(root, "useFallbackStratum", g->SYSTEM_MODULE.use_fallback_stratum ? 1 : 0);

    cJSON_AddNumberToObject(root, "poolSplitEnabled", nvs_config_get_bool(NVS_CONFIG_POOL_SPLIT_ENABLED) ? 1 : 0);
    cJSON_AddNumberToObject(root, "poolSplitActive", pool_split_is_active() ? 1 : 0);
    cJSON_AddStringToObject(root, "poolSplitError", pool_split_error_string(pool_split_current_error()));
    cJSON_AddNumberToObject(root, "poolSplitFailover", pool_split_failover_active() ? 1 : 0);
    cJSON_AddNumberToObject(root, "poolSplitRestartNeeded", pool_split_restart_needed() ? 1 : 0);
    cJSON *split_stats = cJSON_CreateArray();
    cJSON_AddItemToObject(root, "poolSplitStats", split_stats);
    for (int i = 0; i < pool_split_participant_count(); i++) {
        CosteanPoolRuntime *rt = pool_split_get(i);
        if (!rt) continue;
        cJSON *s = cJSON_CreateObject();
        cJSON_AddNumberToObject(s, "id", rt->pool_index);
        cJSON_AddNumberToObject(s, "configuredPercent", rt->configured_percent);
        cJSON_AddNumberToObject(s, "effectivePercent", rt->effective_percent);
        cJSON_AddBoolToObject(s, "connected", rt->connected);
        cJSON_AddBoolToObject(s, "ready", rt->ready);
        cJSON_AddNumberToObject(s, "jobsSent", (double)rt->jobs_sent);
        cJSON_AddNumberToObject(s, "workReceived", (double)rt->work_received);
        cJSON_AddNumberToObject(s, "sharesAccepted", (double)rt->shares_accepted);
        cJSON_AddNumberToObject(s, "sharesRejected", (double)rt->shares_rejected);
        cJSON_AddNumberToObject(s, "difficulty", rt->difficulty);
        const char *url = g->SYSTEM_MODULE.pools[rt->pool_index].url;
        cJSON_AddStringToObject(s, "stratumURL", url ? url : "");
        pool_split_stats_t st;
        pool_split_stats(i, &st);
        cJSON_AddBoolToObject(s, "healthy", st.healthy);
        cJSON_AddBoolToObject(s, "backup", st.backup);
        cJSON_AddNumberToObject(s, "jobShare", st.job_share);
        cJSON_AddNumberToObject(s, "creditedGhs", st.credited_ghs);
        cJSON_AddItemToArray(split_stats, s);
    }

    cJSON_AddNumberToObject(root, "discordEnabled", nvs_config_get_bool(NVS_CONFIG_DISCORD_ENABLED) ? 1 : 0);
    cJSON_AddNumberToObject(root, "discordConfigured", discord_webhook_is_configured() ? 1 : 0);
    char preview[160] = {0};
    char *hook = nvs_config_get_string(NVS_CONFIG_DISCORD_WEBHOOK);
    discord_webhook_preview(hook, preview, sizeof(preview));
    if (hook) { memset(hook, 0, strlen(hook)); free(hook); }
    cJSON_AddStringToObject(root, "discordWebhookPreview", preview);
    cJSON_AddNumberToObject(root, "discordBlockFound", nvs_config_get_bool(NVS_CONFIG_DISCORD_BLOCK_FOUND) ? 1 : 0);
    cJSON_AddNumberToObject(root, "discordBestDiff", nvs_config_get_bool(NVS_CONFIG_DISCORD_BEST_DIFF) ? 1 : 0);
    cJSON_AddNumberToObject(root, "discordOffline", nvs_config_get_bool(NVS_CONFIG_DISCORD_OFFLINE) ? 1 : 0);
    cJSON_AddNumberToObject(root, "discordOverheat", nvs_config_get_bool(NVS_CONFIG_DISCORD_OVERHEAT) ? 1 : 0);
    cJSON_AddNumberToObject(root, "discordStatusMinutes", nvs_config_get_u16(NVS_CONFIG_DISCORD_STATUS_MINUTES));

    cJSON_AddStringToObject(root, "firmwareName", "Costean OS");

    cJSON *pools_arr = cJSON_CreateArray();
    cJSON_AddItemToObject(root, "pools", pools_arr);
    for (int i = 0; i < MAX_POOLS; i++) {
        PoolConfig *p = &g->SYSTEM_MODULE.pools[i];
        if (p->url && strlen(p->url) > 0) {
            cJSON *p_obj = cJSON_CreateObject();
            cJSON_AddNumberToObject(p_obj, "id", i);
            cJSON_AddStringToObject(p_obj, "stratumProtocol", p->protocol == STRATUM_PROTOCOL_V2 ? STRATUM_V2 : STRATUM_V1);
            cJSON_AddStringToObject(p_obj, "stratumURL", p->url);
            cJSON_AddNumberToObject(p_obj, "stratumPort", p->port);
            cJSON_AddStringToObject(p_obj, "stratumUser", p->user ? p->user : "");
            cJSON_AddStringToObject(p_obj, "stratumPassword", "*****"); // hide password in GET response
            cJSON_AddNumberToObject(p_obj, "stratumSuggestedDifficulty", p->difficulty);
            cJSON_AddBoolToObject(p_obj, "stratumExtranonceSubscribe", p->extranonce_subscribe);
            cJSON_AddNumberToObject(p_obj, "stratumTLS", p->tls);
            cJSON_AddStringToObject(p_obj, "stratumCert", p->cert ? p->cert : "");
            cJSON_AddBoolToObject(p_obj, "stratumDecodeCoinbase", p->decode_coinbase_tx);
            cJSON_AddStringToObject(p_obj, "stratumV2ChannelType", p->sv2_channel_type == SV2_CHANNEL_STANDARD ? SV2_CHANNEL_TYPE_STANDARD : SV2_CHANNEL_TYPE_EXTENDED);
            cJSON_AddStringToObject(p_obj, "stratumV2AuthorityPubkey", p->sv2_authority_pubkey ? p->sv2_authority_pubkey : "");
            cJSON_AddBoolToObject(p_obj, "stratumV2RequireAuth", p->sv2_require_auth);
            cJSON_AddNumberToObject(p_obj, "splitPercent", p->split_percent);
            cJSON_AddStringToObject(p_obj, "lastError", p->last_error);   // costean.7: why the last connection failed ("" = none)
            cJSON_AddNumberToObject(p_obj, "tlsConnected", p->tls_connected);   // costean.8: live handshake (0/1/2), not the saved stratumTLS setting


            cJSON_AddItemToArray(pools_arr, p_obj);
        }
    }

    // Legacy fields for backwards compatibility
    PoolConfig *prim_pool = &g->SYSTEM_MODULE.pools[prim_idx];
    PoolConfig *sec_pool = &g->SYSTEM_MODULE.pools[sec_idx];

    cJSON_AddStringToObject(root, "stratumURL", prim_pool->url ? prim_pool->url : "");
    cJSON_AddNumberToObject(root, "stratumPort", prim_pool->port);
    cJSON_AddStringToObject(root, "stratumUser", prim_pool->user ? prim_pool->user : "");
    cJSON_AddNumberToObject(root, "stratumSuggestedDifficulty", prim_pool->difficulty);
    cJSON_AddBoolToObject(root, "stratumExtranonceSubscribe", prim_pool->extranonce_subscribe);
    cJSON_AddNumberToObject(root, "stratumTLS", prim_pool->tls);
    cJSON_AddStringToObject(root, "stratumCert", prim_pool->cert ? prim_pool->cert : "");
    cJSON_AddBoolToObject(root, "stratumDecodeCoinbase", prim_pool->decode_coinbase_tx);
    cJSON_AddStringToObject(root, "stratumProtocol", prim_pool->protocol == STRATUM_PROTOCOL_V2 ? STRATUM_V2 : STRATUM_V1);
    cJSON_AddStringToObject(root, "stratumV2AuthorityPubkey", prim_pool->sv2_authority_pubkey ? prim_pool->sv2_authority_pubkey : "");
    cJSON_AddStringToObject(root, "stratumV2ChannelType", prim_pool->sv2_channel_type == SV2_CHANNEL_STANDARD ? SV2_CHANNEL_TYPE_STANDARD : SV2_CHANNEL_TYPE_EXTENDED);

    cJSON_AddStringToObject(root, "fallbackStratumURL", sec_pool->url ? sec_pool->url : "");
    cJSON_AddNumberToObject(root, "fallbackStratumPort", sec_pool->port);
    cJSON_AddStringToObject(root, "fallbackStratumUser", sec_pool->user ? sec_pool->user : "");
    cJSON_AddNumberToObject(root, "fallbackStratumSuggestedDifficulty", sec_pool->difficulty);
    cJSON_AddBoolToObject(root, "fallbackStratumExtranonceSubscribe", sec_pool->extranonce_subscribe);
    cJSON_AddNumberToObject(root, "fallbackStratumTLS", sec_pool->tls);
    cJSON_AddStringToObject(root, "fallbackStratumCert", sec_pool->cert ? sec_pool->cert : "");
    cJSON_AddBoolToObject(root, "fallbackStratumDecodeCoinbase", sec_pool->decode_coinbase_tx);
    cJSON_AddStringToObject(root, "fallbackStratumProtocol", sec_pool->protocol == STRATUM_PROTOCOL_V2 ? STRATUM_V2 : STRATUM_V1);
    cJSON_AddStringToObject(root, "fallbackStratumV2AuthorityPubkey", sec_pool->sv2_authority_pubkey ? sec_pool->sv2_authority_pubkey : "");
    cJSON_AddStringToObject(root, "fallbackStratumV2ChannelType", sec_pool->sv2_channel_type == SV2_CHANNEL_STANDARD ? SV2_CHANNEL_TYPE_STANDARD : SV2_CHANNEL_TYPE_EXTENDED);

    // User Preferences
    cJSON_AddNumberToObject(root, "useCustomWWW", nvs_config_get_bool(NVS_CONFIG_USE_CUSTOM_WWW) ? 1 : 0);
    cJSON_AddNumberToObject(root, "overclockEnabled", nvs_config_get_bool(NVS_CONFIG_OVERCLOCK_ENABLED) ? 1 : 0);
    char *disp_name = nvs_config_get_string(NVS_CONFIG_DISPLAY);
    cJSON_AddStringToObject(root, "display", disp_name ? disp_name : "");
    free(disp_name);
    cJSON_AddNumberToObject(root, "rotation", nvs_config_get_u16(NVS_CONFIG_ROTATION));
    cJSON_AddNumberToObject(root, "invertscreen", nvs_config_get_bool(NVS_CONFIG_INVERT_SCREEN) ? 1 : 0);
    cJSON_AddNumberToObject(root, "displayTimeout", nvs_config_get_i32(NVS_CONFIG_DISPLAY_TIMEOUT));
    cJSON_AddNumberToObject(root, "autofanspeed", nvs_config_get_bool(NVS_CONFIG_AUTO_FAN_SPEED) ? 1 : 0);
    cJSON_AddNumberToObject(root, "manualFanSpeed", nvs_config_get_u16(NVS_CONFIG_MANUAL_FAN_SPEED));
    cJSON_AddNumberToObject(root, "minFanSpeed", nvs_config_get_u16(NVS_CONFIG_MIN_FAN_SPEED));
    cJSON_AddNumberToObject(root, "temptarget", nvs_config_get_u16(NVS_CONFIG_TEMP_TARGET));
    cJSON_AddNumberToObject(root, "coreVoltage", nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE));
    cJSON_AddFloatToObject(root, "frequency", nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY));
    cJSON_AddNumberToObject(root, "statsFrequency", nvs_config_get_u16(NVS_CONFIG_STATISTICS_FREQUENCY));
    cJSON_AddNumberToObject(root, "statsLimit", MAX_STATISTICS_COUNT);
}

static void system_api_add_hashrate_monitor(cJSON *root, GlobalState *g) {
    if (!root || !g || !g->HASHRATE_MONITOR_MODULE.is_initialized) return;

    cJSON *monitor = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "hashrateMonitor", monitor);
    
    cJSON *asics = cJSON_CreateArray();
    cJSON_AddItemToObject(monitor, "asics", asics);

    int asic_count = g->DEVICE_CONFIG.family.asic_count;
    int hash_domains = g->DEVICE_CONFIG.family.asic.hash_domains;

    for (int i = 0; i < asic_count; i++) {
        cJSON *asic = cJSON_CreateObject();
        cJSON_AddItemToArray(asics, asic);
        
        cJSON_AddNumberToObject(asic, "total", g->HASHRATE_MONITOR_MODULE.total_measurement[i].hashrate);
        cJSON_AddNumberToObject(asic, "errorCount", g->HASHRATE_MONITOR_MODULE.error_measurement[i].value);
        
        cJSON *domains = cJSON_CreateArray();
        cJSON_AddItemToObject(asic, "domains", domains);
        for (int j = 0; j < hash_domains; j++) {
            asic_domain_measurement_t measurement = {0};
            ASIC_get_domain_measurement(g, i, j, &measurement);
            cJSON_AddItemToArray(domains, cJSON_CreateNumber(measurement.hashrate));
        }
    }
}

static void system_api_add_rejected_reasons(cJSON *root, GlobalState *g) {
    if (!root || !g) return;
    cJSON *rejected_reasons = cJSON_CreateArray();
    if (rejected_reasons) {
        cJSON_AddItemToObject(root, "sharesRejectedReasons", rejected_reasons);
        for (int i = 0; i < g->SYSTEM_MODULE.rejected_reason_stats_count; i++) {
            cJSON *obj = cJSON_CreateObject();
            if (obj) {
                cJSON_AddStringToObject(obj, "message", g->SYSTEM_MODULE.rejected_reason_stats[i].message);
                cJSON_AddNumberToObject(obj, "count", g->SYSTEM_MODULE.rejected_reason_stats[i].count);
                cJSON_AddItemToArray(rejected_reasons, obj);
            }
        }
    }
}

static void system_api_add_block_info(cJSON *root, GlobalState *g) {
    if (!root || !g || g->block_height <= 0) return;

    cJSON *signals = cJSON_CreateArray();
    if (signals) {
        for (int i = 0; i < g->block_signals_count; i++) {
            cJSON_AddItemToArray(signals, cJSON_CreateString(g->block_signals[i]));
        }
        cJSON_AddItemToObject(root, "blockSignals", signals);
    }

    cJSON *outputs = cJSON_CreateArray();
    if (outputs) {
        for (int i = 0; i < g->coinbase_output_count; i++) {
            cJSON *obj = cJSON_CreateObject();
            if (obj) {
                cJSON_AddNumberToObject(obj, "value", g->coinbase_outputs[i].value_satoshis);
                cJSON_AddStringToObject(obj, "address", g->coinbase_outputs[i].address);
                cJSON_AddItemToArray(outputs, obj);
            }
        }
        cJSON_AddItemToObject(root, "coinbaseOutputs", outputs);
    }
}

static void system_api_add_partitions(cJSON *root, GlobalState * GLOBAL_STATE) {
    if (!root || !GLOBAL_STATE) return;

    cJSON *partitions_array = cJSON_CreateArray();
    cJSON_AddItemToObject(root, "partitions", partitions_array);

    for (int i = 0; i < GLOBAL_STATE->SYSTEM_MODULE.cached_partitions_count; i++) {
        cached_partition_t *cp = &GLOBAL_STATE->SYSTEM_MODULE.cached_partitions[i];
        if (cp->part == NULL) continue;

        cJSON *p_obj = cJSON_CreateObject();
        cJSON_AddStringToObject(p_obj, "label", cp->part->label);
        cJSON_AddBoolToObject(p_obj, "isCurrent", cp->isCurrent);
        cJSON_AddBoolToObject(p_obj, "isFactory", cp->part->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY);

        if (cp->version[0] != '\0') {
            cJSON_AddStringToObject(p_obj, "version", cp->version);
            cJSON_AddStringToObject(p_obj, "compileDate", cp->compileDate);
            cJSON_AddStringToObject(p_obj, "compileTime", cp->compileTime);
            if (cp->usagePercent >= 0) {
                cJSON_AddNumberToObject(p_obj, "usagePercent", cp->usagePercent);
            } else {
                cJSON_AddNullToObject(p_obj, "usagePercent");
            }
        } else {
            cJSON_AddNullToObject(p_obj, "version");
            cJSON_AddNullToObject(p_obj, "compileDate");
            cJSON_AddNullToObject(p_obj, "compileTime");
            cJSON_AddNullToObject(p_obj, "usagePercent");
        }
        cJSON_AddItemToArray(partitions_array, p_obj);
    }
}

cJSON* system_api_get_full_json(GlobalState * GLOBAL_STATE) {
    if (!GLOBAL_STATE) return NULL;
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) return NULL;

    system_api_add_telemetry(root, GLOBAL_STATE);
    system_api_add_config(root, GLOBAL_STATE);
    system_api_add_hashrate_monitor(root, GLOBAL_STATE);
    system_api_add_partitions(root, GLOBAL_STATE);

    // Arrays that involve global state loops (not simple addition)
    system_api_add_rejected_reasons(root, GLOBAL_STATE);
    system_api_add_block_info(root, GLOBAL_STATE);

    return root;
}
