#include "arcade_log_network.h"
#include "arcade_log.h"
#include "arcade_wifi_key.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if __has_include("esp_random.h")
#include "esp_random.h"
#endif
#include "esp_wifi.h"
#include "nvs_flash.h"

namespace ArcadeLogNetwork {
namespace {
httpd_handle_t server;
esp_netif_t* ap;
bool wifiInitialized, wifiStarted, networkInitialized;
const char* runningApp;
char session[9];
}
bool authorized(httpd_req_t* req) {
    char key[sizeof(kArcadeWifiKey)];
    return httpd_req_get_hdr_value_str(req, "X-Arcade-Key", key, sizeof(key)) == ESP_OK &&
        strcmp(key, kArcadeWifiKey) == 0;
}

esp_err_t logs(httpd_req_t* req) {
    if (!authorized(req))
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Invalid key");
    char query[40], value[24];
    uint64_t cursor = 0;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "offset", value, sizeof(value)) == ESP_OK) {
        if (!value[0] || strspn(value, "0123456789") != strlen(value))
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid offset");
        cursor = strtoull(value, nullptr, 10);
    }
    char data[2048];
    const size_t count = ArcadeLog::read(cursor, data, sizeof(data));
    char start[24], next[24];
    std::snprintf(start, sizeof(start), "%llu", static_cast<unsigned long long>(cursor));
    std::snprintf(next, sizeof(next), "%llu", static_cast<unsigned long long>(cursor + count));
    httpd_resp_set_hdr(req, "X-Arcade-App", runningApp);
    httpd_resp_set_hdr(req, "X-Arcade-Session", session);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Log-Start", start);
    httpd_resp_set_hdr(req, "X-Log-Next", next);
    return httpd_resp_send(req, data, count);
}

void stop() {
    if (server) { httpd_stop(server); server = nullptr; }
    if (wifiStarted) { esp_wifi_stop(); wifiStarted = false; }
    if (wifiInitialized) { esp_wifi_deinit(); wifiInitialized = false; }
    if (ap) { esp_netif_destroy_default_wifi(ap); ap = nullptr; }
}

static bool openNetwork(unsigned stackSize) {
    if (!networkInitialized) {
        if (nvs_flash_init() != ESP_OK || esp_netif_init() != ESP_OK) return false;
        const esp_err_t event = esp_event_loop_create_default();
        if (event != ESP_OK && event != ESP_ERR_INVALID_STATE) return false;
        networkInitialized = true;
    }
    ap = esp_netif_create_default_wifi_ap();
    if (!ap) return false;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.static_rx_buf_num = 4;
    init.dynamic_rx_buf_num = 12;
    init.dynamic_tx_buf_num = 8;
#if ESP_IDF_VERSION_MAJOR >= 5
    init.mgmt_sbuf_num = 8;
#endif
    init.ampdu_rx_enable = 0;
    init.nvs_enable = 0;
    if (esp_wifi_init(&init) != ESP_OK) return false;
    wifiInitialized = true;
    const uint32_t dmaCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
    const auto freeDma = heap_caps_get_free_size(dmaCaps);
    const auto largestDma = heap_caps_get_largest_free_block(dmaCaps);
    if (freeDma < 6144 || largestDma < 1600) {
        ArcadeLog::print("ARCADE WIFI: low DMA memory, free=%u largest=%u\n",
                         unsigned(freeDma), unsigned(largestDma));
        return false;
    }
    wifi_config_t config = {};
    memcpy(config.ap.ssid, Network, sizeof(Network));
    memcpy(config.ap.password, kArcadeWifiKey, sizeof(kArcadeWifiKey));
    config.ap.channel = 6;
    config.ap.max_connection = 1;
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    if (esp_wifi_set_mode(WIFI_MODE_AP) != ESP_OK ||
        esp_wifi_set_config(WIFI_IF_AP, &config) != ESP_OK || esp_wifi_start() != ESP_OK) return false;
    wifiStarted = true;

    httpd_config_t http = HTTPD_DEFAULT_CONFIG();
    http.stack_size = stackSize;
    http.max_open_sockets = 2;
    http.max_uri_handlers = 11;
    http.recv_wait_timeout = 5;
    const esp_err_t httpError = httpd_start(&server, &http);
    if (httpError != ESP_OK) {
        ArcadeLog::print("ARCADE WIFI: HTTP start failed: %s, largest internal block=%u\n",
                         esp_err_to_name(httpError),
                         unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
        return false;
    }
    httpd_uri_t logUri = {};
    logUri.uri = "/logs";
    logUri.method = HTTP_GET;
    logUri.handler = logs;
    return httpd_register_uri_handler(server, &logUri) == ESP_OK;
}
httpd_handle_t start(const char* app, unsigned stackSize) {
    if (server) return server;
    runningApp = app;
    std::snprintf(session, sizeof(session), "%08x", unsigned(esp_random()));
    if (!openNetwork(stackSize)) {
        stop();
        ArcadeLog::line("ARCADE WIFI: could not start AP or HTTP server");
        return nullptr;
    }
    ArcadeLog::print("ARCADE WIFI: %s at 192.168.4.1 (%s)\n", Network, app);
    return server;
}
namespace {
esp_err_t returnToLauncher(httpd_req_t* request) {
    if (!authorized(request))
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN, "Invalid key");
    char command[4];
    if (request->content_len != sizeof(command))
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Expected MENU");
    for (size_t read = 0; read < sizeof(command);) {
        const int count = httpd_req_recv(request, command + read, sizeof(command) - read);
        if (count <= 0) return ESP_FAIL;
        read += count;
    }
    if (memcmp(command, "MENU", sizeof(command)) != 0)
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Expected MENU");
    const auto* launcher = esp_partition_find_first(ESP_PARTITION_TYPE_APP,
                                                     ESP_PARTITION_SUBTYPE_ANY, "launcher");
    if (!launcher || esp_ota_set_boot_partition(launcher) != ESP_OK)
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not select launcher");

    const auto reply = httpd_resp_sendstr(request, "OK queued\n");
    vTaskDelay(pdMS_TO_TICKS(250));
    esp_restart();
    return reply;
}
}

httpd_handle_t startGame(const char* app) {
    const auto handle = start(app);
    if (!handle) return nullptr;

    httpd_uri_t control = {};
    control.uri = "/control";
    control.method = HTTP_POST;
    control.handler = returnToLauncher;
    if (httpd_register_uri_handler(handle, &control) != ESP_OK)
        ArcadeLog::print("ARCADE WIFI: could not register controls for %s\n", app);
    return handle;
}

}
