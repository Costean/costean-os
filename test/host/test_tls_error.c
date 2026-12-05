/* costean.7: the sentence shown on the Pools page when a Stratum TLS connection fails. Run with AddressSanitizer. */
#include <stdio.h>
#include <string.h>
#include "../../components/stratum/stratum_tls_error.c"

static int g_fail;
#define EXPECT(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)
#define HAS(s, sub) (strstr((s), (sub)) != NULL)

int main(void)
{
    char b[160];
    /* certificate problems (esp-tls reports last_error 0x801a, mbedtls -0x2700 and the x509 flags) */
    stratum_tls_error_text(0x801a, -0x2700, 0x04, 1, b, sizeof b); EXPECT(HAS(b, "different host name")); EXPECT(HAS(b, "-0x2700")); EXPECT(HAS(b, "cert 0x4"));
    stratum_tls_error_text(0x801a, -0x2700, 0x01, 1, b, sizeof b); EXPECT(HAS(b, "expired"));
    stratum_tls_error_text(0x801a, -0x2700, 0x200, 1, b, sizeof b); EXPECT(HAS(b, "not valid yet"));
    stratum_tls_error_text(0x801a, -0x2700, 0x02, 1, b, sizeof b); EXPECT(HAS(b, "revoked"));
    stratum_tls_error_text(0x801a, -0x2700, 0x08, 1, b, sizeof b); EXPECT(HAS(b, "trusted authority")); EXPECT(HAS(b, "custom certificate option"));
    stratum_tls_error_text(0x801a, -0x2700, 0x08, 2, b, sizeof b); EXPECT(HAS(b, "does not match your custom certificate"));
    stratum_tls_error_text(0x801a, -0x2700, 0x0c, 1, b, sizeof b); EXPECT(HAS(b, "different host name"));   /* CN mismatch wins over not trusted */
    stratum_tls_error_text(0x801a, -0x2700, 0, 1, b, sizeof b); EXPECT(HAS(b, "could not be verified"));
    /* TLS on a plain port: the pool answers with JSON or closes the connection */
    stratum_tls_error_text(0x801a, -0x7200, 0, 1, b, sizeof b); EXPECT(HAS(b, "did not answer with TLS")); EXPECT(HAS(b, "plain Stratum V1"));
    stratum_tls_error_text(0x801a, -0x7280, 0, 1, b, sizeof b); EXPECT(HAS(b, "closed the connection"));
    stratum_tls_error_text(0x801a, -0x7780, 0, 1, b, sizeof b); EXPECT(HAS(b, "refused the handshake"));
    stratum_tls_error_text(0x801a, -141, 0, 1, b, sizeof b); EXPECT(HAS(b, "out of memory"));
    stratum_tls_error_text(0x8004, 0, 0, 1, b, sizeof b); EXPECT(HAS(b, "TLS: could not open a connection")); EXPECT(HAS(b, "wrong port"));
    stratum_tls_error_text(0x8006, 0, 0, 1, b, sizeof b); EXPECT(HAS(b, "timed out"));
    stratum_tls_error_text(0x8001, 0, 0, 1, b, sizeof b); EXPECT(HAS(b, "DNS"));
    stratum_tls_error_text(0x8015, -0x2180, 0, 2, b, sizeof b); EXPECT(HAS(b, "custom certificate could not be read"));
    stratum_tls_error_text(0, 0, 0, 1, b, sizeof b); EXPECT(HAS(b, "TLS: could not connect"));
    /* plain pools: no TLS wording, no raw codes */
    stratum_tls_error_text(0x8004, 0, 0, 0, b, sizeof b); EXPECT(HAS(b, "wrong port")); EXPECT(!HAS(b, "TLS")); EXPECT(!HAS(b, "mbedtls"));
    stratum_tls_error_text(0x8001, 0, 0, 0, b, sizeof b); EXPECT(HAS(b, "DNS"));
    /* always NUL terminated and bounded, also into a tiny buffer; n == 0 and NULL are safe */
    char t[8]; memset(t, 'x', sizeof t); stratum_tls_error_text(0x801a, -0x2700, 0x04, 1, t, sizeof t); EXPECT(t[sizeof t - 1] == '\0'); EXPECT(strlen(t) == 7);
    char one[1] = { 'x' }; stratum_tls_error_text(0x801a, -0x2700, 0x04, 1, one, 1); EXPECT(one[0] == '\0');
    stratum_tls_error_text(0, 0, 0, 1, b, 0); stratum_tls_error_text(0, 0, 0, 1, NULL, 5);
    /* every message fits the 160-byte PoolConfig.last_error with room for the codes */
    int codes[] = { 0x2700, 0x7200, 0x7280, 0x7780, 0x6800 }; int flags[] = { 0, 1, 2, 4, 8, 0x200, 0x0c };
    for (unsigned i = 0; i < sizeof codes / sizeof *codes; i++) for (unsigned j = 0; j < sizeof flags / sizeof *flags; j++) for (int m = 0; m < 3; m++) {
        stratum_tls_error_text(0x801a, -codes[i], flags[j], m, b, 160); EXPECT(strlen(b) < 159);
    }
    if (g_fail) { fprintf(stderr, "%d failure(s)\n", g_fail); return 1; }
    printf("tls error text: all checks passed\n");
    return 0;
}
