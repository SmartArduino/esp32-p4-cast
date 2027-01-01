// Writes the decoded pictures of a H.264 file to standard output.
#include "h264_full.h"
#include "h264_info.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int count;

static void show(h264_full_t *d, const uint8_t *data, size_t length)
{
    h264_picture_t p;
    int got = h264_full_decode(d, data, length, &p);
    if (got < 0) {
        fprintf(stderr, "broken picture %d\n", count);
        exit(1);
    }
    if (!got) return;
    count++;
    for (int y = 0; y < p.height; y++) fwrite(p.y + y * p.y_stride, 1, (size_t)p.width, stdout);
    for (int y = 0; y < p.height / 2; y++) fwrite(p.u + y * p.uv_stride, 1, (size_t)p.width / 2, stdout);
    for (int y = 0; y < p.height / 2; y++) fwrite(p.v + y * p.uv_stride, 1, (size_t)p.width / 2, stdout);
}

int main(int argc, char **argv)
{
    static uint8_t data[1 << 20], unit[1 << 20];
    FILE *f = fopen(argv[argc - 1], "rb");
    if (!f) return 1;
    size_t length = fread(data, 1, sizeof(data), f), pos = 0, n, used = 0;
    fclose(f);
    // Parameter sets on their own first, then one picture at a time, as a
    // phone sends them.
    h264_full_t *d = h264_full_open();
    const uint8_t *nal;
    for (int type; (type = h264_next_nal(data, length, &pos, &nal, &n)) >= 0;) {
        memcpy(unit + used, "\0\0\0\1", 4);
        memcpy(unit + used + 4, nal, n);
        used += n + 4;
        if (type == 8 || type == 1 || type == 5) {
            show(d, unit, used);
            used = 0;
        }
    }
    h264_full_close(d);
    return count == 15 ? 0 : 1;
}
