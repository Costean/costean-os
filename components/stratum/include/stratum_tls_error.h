#ifndef STRATUM_TLS_ERROR_H
#define STRATUM_TLS_ERROR_H

#include <stddef.h>

/* Costean OS (costean.7): turn a failed Stratum connection into one short sentence for the Pools page and
 * the log. Pure C (no ESP-IDF calls) so it is unit tested on the host.
 *   esp_err   : esp_tls_last_error.last_error (0x8000 + n from esp_tls_errors.h, or an errno / 0)
 *   mbedtls   : esp_tls_last_error.esp_tls_error_code (a negative mbedTLS code, or 0)
 *   cert_flags: esp_tls_last_error.esp_tls_flags (MBEDTLS_X509_BADCERT_* bits, or 0)
 *   tls_mode  : 0 plain, 1 certificate bundle, 2 custom certificate
 * Always writes a NUL-terminated string (empty only when n == 0). Returns out. */
const char *stratum_tls_error_text(int esp_err, int mbedtls, int cert_flags, int tls_mode, char *out, size_t n);

#endif
