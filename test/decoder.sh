#!/bin/bash
# Decodes the samples with the OpenH264 copy in components/ and compares every
# picture with what FFmpeg made of them (test/fixtures/*.md5).
set -euo pipefail
cd "$(dirname "$0")/.."
cache=$1/decoder
src=components/openh264
mkdir -p "$cache"
flags=(-include $src/own_names.h -O2 -w -fno-strict-aliasing -DWELS_DECODER_ONLY=1 -I$src -I$src/codec/api -I$src/codec/api/wels -I$src/codec/common/inc
       -I$src/codec/decoder/core/inc -I$src/codec/decoder/plus/inc)
find $src -name '*.cpp' | xargs -P 8 -I{} sh -c '
    o='"$cache"'/$(basename {} .cpp).o
    [ "$o" -nt {} ] || g++ '"${flags[*]}"' -c {} -o "$o"'
gcc -std=c11 -Wall -Wextra -Werror -O2 -Imain -I$src -c test/test_decoder.c -o "$cache/test_decoder.o"
gcc -std=c11 -Wall -Wextra -Werror -O2 -Imain -c main/h264_info.c -o "$cache/h264_info.o"
g++ "$cache"/*.o -lpthread -o "$cache/decoder"
for name in phone_base phone_high wide_main; do
    "$cache/decoder" test/fixtures/$name.h264 > "$cache/$name.yuv"
    [[ $(md5sum < "$cache/$name.yuv" | cut -d' ' -f1) == $(cat test/fixtures/$name.md5) ]] ||
        { echo "FAILED: $name differs from FFmpeg" >&2; exit 1; }
done
echo "decoder: 3 samples, every picture matches FFmpeg"
