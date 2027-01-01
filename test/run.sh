#!/bin/bash
# Host tests. Needs GCC, Python 3 with async_upnp_client and pillow.
#   test/run.sh core      wire formats, H.264 headers, placement, DLNA texts
#   test/run.sh network   the real servers against a phone, a PC and a DLNA app
#   CHROME=... node test/test_page.mjs   the web page
#   test/preview.sh       the touch screen, writes the pictures in docs/
#   test/run.sh certificate   the certificate for the web page (needs CMake, OpenSSL)
#   test/run.sh decoder   OpenH264 as built here against reference pictures
set -euo pipefail
cd "$(dirname "$0")/.."
cache="${TMPDIR:-/tmp}/p4-cast-$(id -u)"
mkdir -p "$cache"
json=
for dir in "${CJSON_DIR:-}" "${IDF_PATH:-/nowhere}/components/json/cJSON" /mnt/c/Espressif/v5.5.3/esp-idf/components/json/cJSON; do
    if [[ -f $dir/cJSON.c ]]; then json=$dir; break; fi
done
[[ $json ]] || { echo "Set CJSON_DIR to the directory with cJSON.c" >&2; exit 2; }
flags=(-std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
       -Imain -isystem "$json")

core() {
    gcc "${flags[@]}" test/test_core.c main/{mirror_proto,h264_info,fit,yuv,dlna_core,jpeg_info,audio_kind,cover}.c "$json/cJSON.c" -lm -o "$cache/core"
    "$cache/core"
}

network() {
    gcc "${flags[@]}" test/host_cast.c main/{mirror_proto,mirror_server,dlna_core,dlna_server,sys}.c "$json/cJSON.c" \
        -lm -lpthread -o "$cache/host_cast"
    "${PYTHON:-python3}" test/test_network.py "$cache/host_cast"
}

decoder() {
    bash test/decoder.sh "$cache"
}

# The certificate for the web page, checked with OpenSSL. Leaves it in build/
# for test/test_page.mjs.
certificate() {
    tls=${MBEDTLS_DIR:-$(dirname "$json")/../mbedtls/mbedtls}
    if [[ ! -f $cache/mbedtls/library/libmbedcrypto.a ]]; then
        cp -R "$tls" "$cache/mbedtls-src"
        cmake -S "$cache/mbedtls-src" -B "$cache/mbedtls" -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF -DMBEDTLS_FATAL_WARNINGS=OFF -DGEN_FILES=OFF
        cmake --build "$cache/mbedtls" -j 8 --target mbedx509
    fi
    gcc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -Imain -isystem "$cache/mbedtls-src/include" \
        test/make_certificate.c main/certificate.c "$cache"/mbedtls/library/libmbedx509.a "$cache"/mbedtls/library/libmbedcrypto.a -o "$cache/make_certificate"
    mkdir -p build
    for i in 1 2 3 4 5; do
        "$cache/make_certificate" build/test-key.der build/test-cert.der
        openssl x509 -inform DER -in build/test-cert.der -out build/test-cert.pem
        openssl verify -CAfile build/test-cert.pem -check_ss_sig build/test-cert.pem
        openssl ec -inform DER -in build/test-key.der -out build/test-key.pem 2> /dev/null
        [[ $(openssl pkey -in build/test-key.pem -pubout) == $(openssl x509 -in build/test-cert.pem -noout -pubkey) ]]
    done
    openssl x509 -in build/test-cert.pem -noout -text | grep -E "Version|Serial|Not |Subject:|CA:"
}

for name in "${@:-core}"; do "$name"; done
