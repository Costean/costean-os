#include <stdio.h>
#include <string.h>
#include "stratum_tls_error.h"

/* mbedTLS X509 verify flags (mbedtls/x509.h). Re-declared so this file builds on a host without mbedTLS;
 * stratum_api.c checks them against the real headers at compile time. */
#define BADCERT_EXPIRED       0x01
#define BADCERT_REVOKED       0x02
#define BADCERT_CN_MISMATCH   0x04
#define BADCERT_NOT_TRUSTED   0x08
#define BADCERT_FUTURE        0x200

/* esp_tls_errors.h */
#define ERR_BASE              0x8000
#define ERR_CANNOT_RESOLVE    (ERR_BASE + 0x01)
#define ERR_CANNOT_SOCKET     (ERR_BASE + 0x02)
#define ERR_FAILED_CONNECT    (ERR_BASE + 0x04)
#define ERR_TIMEOUT           (ERR_BASE + 0x06)
#define ERR_TCP_CLOSED_FIN    (ERR_BASE + 0x08)
#define ERR_HS_TIMEOUT        (ERR_BASE + 0x09)
#define ERR_X509_PARSE        (ERR_BASE + 0x15)
#define ERR_HANDSHAKE_FAILED  (ERR_BASE + 0x1A)
#define ERR_SSL_SETUP         (ERR_BASE + 0x17)
#define ERR_SET_HOSTNAME      (ERR_BASE + 0x12)

/* mbedTLS error codes (positive magnitude) */
#define M_X509_CERT_VERIFY_FAILED  0x2700
#define M_SSL_CONN_EOF             0x7280
#define M_SSL_INVALID_RECORD       0x7200
#define M_SSL_BAD_PROTOCOL_VERSION 0x6E80
#define M_SSL_FATAL_ALERT          0x7780
#define M_SSL_UNEXPECTED_MESSAGE   0x7700
#define M_SSL_TIMEOUT              0x6800
/* mbedTLS 4 reports these two as PSA codes: INSUFFICIENT_MEMORY and INVALID_ARGUMENT */
#define PSA_NO_MEMORY              (-141)
#define PSA_INVALID_ARG            (-135)
#define M_NET_CONN_RESET           0x0050
#define M_SSL_DECODE_ERROR         0x7300

static int mag(int v) { return v < 0 ? -v : v; }

const char *stratum_tls_error_text(int esp_err, int mbedtls, int cert_flags, int tls_mode, char *out, size_t n)
{
    if (!out || n == 0) return out;
    const char *s;
    int m = mag(mbedtls);
    int tls = tls_mode != 0;

    if (tls && cert_flags) {
        if (cert_flags & BADCERT_CN_MISMATCH)
            s = "TLS: the pool's certificate is for a different host name. Check the pool URL.";
        else if (cert_flags & BADCERT_EXPIRED)
            s = "TLS: the pool's certificate has expired.";
        else if (cert_flags & BADCERT_FUTURE)
            s = "TLS: the pool's certificate is not valid yet.";
        else if (cert_flags & BADCERT_REVOKED)
            s = "TLS: the pool's certificate was revoked.";
        else if (cert_flags & BADCERT_NOT_TRUSTED)
            s = tls_mode == 2 ? "TLS: the pool's certificate does not match your custom certificate."
                              : "TLS: the pool's certificate is not signed by a trusted authority (self-signed? use the custom certificate option).";
        else
            s = "TLS: the pool's certificate was rejected.";
    } else if (!tls) {
        if (esp_err == ERR_CANNOT_RESOLVE)      s = "Could not look up the pool host name (DNS).";
        else if (esp_err == ERR_TIMEOUT)        s = "Timed out connecting to the pool.";
        else if (esp_err == ERR_FAILED_CONNECT) s = "Could not open a connection to the pool (wrong port, or the pool is down).";
        else                                    s = "Could not connect to the pool.";
    } else if (m == M_X509_CERT_VERIFY_FAILED) {
        s = "TLS: the pool's certificate could not be verified.";
    } else if (esp_err == ERR_CANNOT_RESOLVE) {
        s = "Could not look up the pool host name (DNS).";
    } else if (esp_err == ERR_TIMEOUT || esp_err == ERR_HS_TIMEOUT || m == M_SSL_TIMEOUT) {
        s = "TLS: timed out during the handshake. Is this the pool's TLS port?";
    } else if (esp_err == ERR_FAILED_CONNECT || esp_err == ERR_CANNOT_SOCKET) {
        s = "TLS: could not open a connection to the pool (wrong port, or the pool is down).";
    } else if (m == M_SSL_INVALID_RECORD || m == M_SSL_BAD_PROTOCOL_VERSION || m == M_SSL_UNEXPECTED_MESSAGE || m == M_SSL_DECODE_ERROR || mbedtls == PSA_INVALID_ARG) {
        s = "TLS: the pool did not answer with TLS on this port. Use its TLS port, or switch to plain Stratum V1.";
    } else if (m == M_SSL_CONN_EOF || m == M_NET_CONN_RESET || esp_err == ERR_TCP_CLOSED_FIN) {
        s = "TLS: the pool closed the connection during the handshake. Check the port, or the pool may not offer TLS.";
    } else if (m == M_SSL_FATAL_ALERT) {
        s = "TLS: the pool refused the handshake (no common TLS version or cipher).";
    } else if (mbedtls == PSA_NO_MEMORY) {
        s = "TLS: out of memory during the handshake.";
    } else if (esp_err == ERR_X509_PARSE) {
        s = tls_mode == 2 ? "TLS: the custom certificate could not be read. Paste a PEM certificate." : "TLS: a certificate could not be read.";
    } else if (esp_err == ERR_SET_HOSTNAME || esp_err == ERR_SSL_SETUP) {
        s = "TLS: could not start the TLS session.";
    } else if (esp_err == ERR_HANDSHAKE_FAILED) {
        s = "TLS: the handshake with the pool failed.";
    } else {
        s = "TLS: could not connect to the pool.";
    }

    /* keep the raw codes, they are what a bug report needs */
    if (tls && (mbedtls || cert_flags || esp_err))
        snprintf(out, n, "%s [esp 0x%x, mbedtls -0x%04x, cert 0x%x]", s, (unsigned)esp_err & 0xffff, (unsigned)m, (unsigned)cert_flags);
    else
        snprintf(out, n, "%s", s);
    return out;
}
