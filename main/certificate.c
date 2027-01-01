#include "certificate.h"

#include "mbedtls/ecp.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"

#include <string.h>

// mbedTLS writes DER to the end of its buffer.
static size_t take(uint8_t *out, size_t limit, uint8_t *room, size_t size, int length)
{
    bool ok = length > 0 && (size_t)length <= limit;
    if (ok) memcpy(out, room + size - length, (size_t)length);
    memset(room, 0, size);
    return ok ? (size_t)length : 0;
}

bool certificate_make(certificate_t *out, int (*random)(void *, unsigned char *, size_t))
{
    uint8_t room[1536], serial[8];
    mbedtls_pk_context pk;
    mbedtls_x509write_cert crt;
    memset(out, 0, sizeof(*out));
    mbedtls_pk_init(&pk);
    mbedtls_x509write_crt_init(&crt);
    random(NULL, serial, sizeof(serial));
    serial[0] = (serial[0] & 0x7F) | 0x01;      // positive, and no leading zero
    if (!mbedtls_pk_setup(&pk, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) &&
        !mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(pk), random, NULL)) {
        out->key_length = take(out->key, sizeof(out->key), room, sizeof(room), mbedtls_pk_write_key_der(&pk, room, sizeof(room)));
        mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
        mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
        mbedtls_x509write_crt_set_subject_key(&crt, &pk);
        mbedtls_x509write_crt_set_issuer_key(&crt, &pk);
        // The board has no clock, so the dates are fixed.
        if (!mbedtls_x509write_crt_set_serial_raw(&crt, serial, sizeof(serial)) &&
            !mbedtls_x509write_crt_set_subject_name(&crt, "CN=P4 Cast") && !mbedtls_x509write_crt_set_issuer_name(&crt, "CN=P4 Cast") &&
            !mbedtls_x509write_crt_set_validity(&crt, "20260101000000", "20451231235959") &&
            !mbedtls_x509write_crt_set_basic_constraints(&crt, 0, -1)) {
            out->certificate_length = take(out->certificate, sizeof(out->certificate), room, sizeof(room),
                                           mbedtls_x509write_crt_der(&crt, room, sizeof(room), random, NULL));
        }
    }
    mbedtls_x509write_crt_free(&crt);
    mbedtls_pk_free(&pk);
    if (out->key_length && out->certificate_length) return true;
    memset(out, 0, sizeof(*out));
    return false;
}
