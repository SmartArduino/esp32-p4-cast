#include "h264_full.h"

#include "codec_api.h"

#include <string.h>

extern "C" h264_full_t *h264_full_open(void)
{
    ISVCDecoder *d = nullptr;
    if (WelsCreateDecoder(&d) || !d) return nullptr;
    SDecodingParam p;
    memset(&p, 0, sizeof(p));
    p.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
    // A missing picture is not guessed at, the sender is asked for a new one.
    p.eEcActiveIdc = ERROR_CON_DISABLE;
    int quiet = WELS_LOG_QUIET;
    d->SetOption(DECODER_OPTION_TRACE_LEVEL, &quiet);
    if (d->Initialize(&p)) {
        WelsDestroyDecoder(d);
        return nullptr;
    }
    return reinterpret_cast<h264_full_t *>(d);
}

extern "C" int h264_full_decode(h264_full_t *handle, const uint8_t *data, size_t length, h264_picture_t *out)
{
    auto *d = reinterpret_cast<ISVCDecoder *>(handle);
    unsigned char *planes[3] = {};
    SBufferInfo info;
    memset(&info, 0, sizeof(info));
    if (d->DecodeFrameNoDelay(data, static_cast<int>(length), planes, &info) != dsErrorFree) return -1;
    if (info.iBufferStatus != 1 || !planes[0]) return 0;
    const SSysMEMBuffer &b = info.UsrData.sSystemBuffer;
    *out = {planes[0], planes[1], planes[2], b.iStride[0], b.iStride[1], b.iWidth, b.iHeight};
    return 1;
}

extern "C" void h264_full_close(h264_full_t *handle)
{
    if (!handle) return;
    auto *d = reinterpret_cast<ISVCDecoder *>(handle);
    d->Uninitialize();
    WelsDestroyDecoder(d);
}
