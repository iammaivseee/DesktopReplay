// Diagnostic: verify FFmpeg can submit D3D11 BGRA surfaces to NVENC.
#include <cstdio>
#include <d3d11.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/opt.h>
}

int main(int argc, char** argv)
{
    AVBufferRef* device = nullptr;
    AVBufferRef* frames = nullptr;
    AVCodecContext* codec = nullptr;
    AVFrame* frame = nullptr;
    AVPacket* packet = nullptr;
    int result = av_hwdevice_ctx_create(&device, AV_HWDEVICE_TYPE_D3D11VA,
                                        argc > 1 ? argv[1] : nullptr, nullptr, 0);
    if (result < 0) { std::printf("D3D11 device: %d\n", result); goto done; }
    frames = av_hwframe_ctx_alloc(device);
    if (!frames) { result = -1; goto done; }
    {
        auto* context = reinterpret_cast<AVHWFramesContext*>(frames->data);
        context->format = AV_PIX_FMT_D3D11;
        context->sw_format = AV_PIX_FMT_BGRA;
        context->width = 1920;
        context->height = 1080;
        context->initial_pool_size = 4;
    }
    result = av_hwframe_ctx_init(frames);
    if (result < 0) { std::printf("D3D11 frames: %d\n", result); goto done; }
    codec = avcodec_alloc_context3(avcodec_find_encoder_by_name("h264_nvenc"));
    if (!codec || !codec->codec) { result = -1; goto done; }
    codec->width = 1920; codec->height = 1080;
    codec->time_base = AVRational{1, 60}; codec->framerate = AVRational{60, 1};
    codec->pix_fmt = AV_PIX_FMT_D3D11; codec->bit_rate = 10000000;
    codec->hw_frames_ctx = av_buffer_ref(frames);
    av_opt_set(codec->priv_data, "preset", "p1", 0);
    result = avcodec_open2(codec, codec->codec, nullptr);
    if (result < 0) { std::printf("NVENC open: %d\n", result); goto done; }
    frame = av_frame_alloc(); packet = av_packet_alloc();
    if (!frame || !packet) { result = -1; goto done; }
    result = av_hwframe_get_buffer(frames, frame, 0);
    if (result < 0) { std::printf("D3D11 frame: %d\n", result); goto done; }
    for (int i = 0; i < 120; ++i) {
        frame->pts = i;
        result = avcodec_send_frame(codec, frame);
        if (result < 0) { std::printf("submit: %d\n", result); goto done; }
        while (avcodec_receive_packet(codec, packet) == 0) av_packet_unref(packet);
    }
    result = avcodec_send_frame(codec, nullptr);
    if (result < 0) goto done;
    { int count = 0; while (avcodec_receive_packet(codec, packet) == 0) { ++count; av_packet_unref(packet); }
      std::printf("D3D11 NVENC submissions succeeded; %d packets on flush\n", count); }
    result = 0;
done:
    av_packet_free(&packet); av_frame_free(&frame); avcodec_free_context(&codec);
    av_buffer_unref(&frames); av_buffer_unref(&device);
    return result < 0 ? 1 : 0;
}
