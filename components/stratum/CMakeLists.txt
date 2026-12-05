idf_component_register(
SRCS
    "utils.c"
    "mining.c"
    "stratum_api.c"
    "request_timing.c"
    "stratum_socket.c"
    "stratum_tls_error.c"
    "coinbase_decoder.c"
    "segwit_addr.c"
    "base58.c"

INCLUDE_DIRS
    "include"

REQUIRES
    "mbedtls"
    "app_update"
    "esp_timer"
    "tcp_transport"
    "esp_netif"
    "esp_psram"
)
