#include "photo.h"

#include "esp_jpeg_common.h"
#include "esp_jpeg_dec.h"

enum { FULL_SIZE_MAX = 2400 * 2400 };       // pixels, for pictures that cannot be reduced

uint16_t *photo_decode(const uint8_t *data, size_t length, const jpeg_info_t *info, int fit_w, int fit_h, int *width, int *height)
{
    if (info->progressive) return NULL;
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    if (jpeg_reduced(info, fit_w, fit_h, width, height)) {
        cfg.scale.width = (uint16_t)*width;
        cfg.scale.height = (uint16_t)*height;
    } else {
        *width = info->width;
        *height = info->height;
        if (*width * *height > FULL_SIZE_MAX) return NULL;
    }
    jpeg_dec_handle_t decoder = NULL;
    if (jpeg_dec_open(&cfg, &decoder) != JPEG_ERR_OK) return NULL;
    jpeg_dec_io_t io = {.inbuf = (uint8_t *)data, .inbuf_len = (int)length};
    jpeg_dec_header_info_t header;
    int size = 0;
    uint16_t *out = NULL;
    if (jpeg_dec_parse_header(decoder, &io, &header) == JPEG_ERR_OK && jpeg_dec_get_outbuf_len(decoder, &size) == JPEG_ERR_OK && size > 0) {
        out = jpeg_calloc_align((size_t)size, 128);
        io.outbuf = (uint8_t *)out;
        if (out && jpeg_dec_process(decoder, &io) != JPEG_ERR_OK) {
            jpeg_free_align(out);
            out = NULL;
        }
    }
    jpeg_dec_close(decoder);
    return out;
}

void photo_free(uint16_t *pixels) { jpeg_free_align(pixels); }
