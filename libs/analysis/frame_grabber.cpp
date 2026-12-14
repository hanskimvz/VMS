#include "frame_grabber.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace {

QString avError(int code) {
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, text, sizeof(text));
    return QString::fromLatin1(text);
}

// 압축 패킷 하나를 프레임으로. 돌려준 프레임은 부른 쪽이 av_frame_free 한다. 실패하면 nullptr.
AVFrame* decodeOne(const QString& codecName, const QByteArray& data, QString* error) {
    const AVCodec* codec = avcodec_find_decoder_by_name(codecName.toLatin1().constData());
    if (!codec) {
        *error = "no decoder for " + codecName;
        return nullptr;
    }
    AVCodecContext* context = avcodec_alloc_context3(codec);
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    AVFrame* result = nullptr;
    context->thread_count = 1;
    context->flags |= AV_CODEC_FLAG_LOW_DELAY;

    int ret = avcodec_open2(context, codec, nullptr);
    if (ret >= 0) {
        ret = av_new_packet(packet, data.size());
    }
    if (ret >= 0) {
        memcpy(packet->data, data.constData(), size_t(data.size()));
        packet->flags |= AV_PKT_FLAG_KEY;
        ret = avcodec_send_packet(context, packet);
    }
    if (ret >= 0) {
        // 한 장뿐이므로 끝을 알려 디코더가 쥐고 있는 프레임을 내놓게 한다.
        avcodec_send_packet(context, nullptr);
        ret = avcodec_receive_frame(context, frame);
    }
    if (ret >= 0 && frame->width > 0 && frame->height > 0) {
        result = frame;
        frame = nullptr;
    } else {
        *error = "cannot decode the frame: " + (ret < 0 ? avError(ret) : QString("empty picture"));
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&context);
    return result;
}

// 프레임을 width x height 의 JPEG 로. 실패하면 빈 값.
QByteArray encodeJpeg(const AVFrame* source, int width, int height, QString* error) {
    QByteArray jpeg;
    const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_MJPEG);
    if (!codec) {
        *error = "no JPEG encoder";
        return jpeg;
    }
    SwsContext* scaler = sws_getContext(source->width, source->height, static_cast<AVPixelFormat>(source->format),
                                        width, height, AV_PIX_FMT_YUVJ420P, SWS_BILINEAR, nullptr, nullptr, nullptr);
    AVFrame* scaled = av_frame_alloc();
    AVCodecContext* context = avcodec_alloc_context3(codec);
    AVPacket* packet = av_packet_alloc();

    scaled->format = AV_PIX_FMT_YUVJ420P;
    scaled->width = width;
    scaled->height = height;
    int ret = scaler ? av_frame_get_buffer(scaled, 0) : AVERROR(EINVAL);
    if (ret >= 0) {
        sws_scale(scaler, source->data, source->linesize, 0, source->height, scaled->data, scaled->linesize);
        scaled->pts = 0;
        scaled->quality = FF_QP2LAMBDA * 4;   // 품질: 2(가장 좋음) ~ 31. 4 는 눈에 띄는 손실 없이 원본의 1/10 쯤
        context->pix_fmt = AV_PIX_FMT_YUVJ420P;
        context->color_range = AVCOL_RANGE_JPEG;
        context->width = width;
        context->height = height;
        context->time_base = AVRational{1, 25};
        context->flags |= AV_CODEC_FLAG_QSCALE;
        context->global_quality = FF_QP2LAMBDA * 4;
        ret = avcodec_open2(context, codec, nullptr);
    }
    if (ret >= 0) {
        ret = avcodec_send_frame(context, scaled);
    }
    if (ret >= 0) {
        avcodec_send_frame(context, nullptr);
        ret = avcodec_receive_packet(context, packet);
    }
    if (ret >= 0) {
        jpeg = QByteArray(reinterpret_cast<const char*>(packet->data), packet->size);
    } else {
        *error = "cannot make the JPEG: " + avError(ret);
    }
    av_packet_free(&packet);
    avcodec_free_context(&context);
    av_frame_free(&scaled);
    sws_freeContext(scaler);
    return jpeg;
}

// 프레임을 SIGNATURE_WIDTH x SIGNATURE_HEIGHT 의 밝기 칸으로 줄인다. 실패하면 빈 값(그러면 비교하지 않는다).
QByteArray makeSignature(const AVFrame* source) {
    QByteArray signature;
    const int width = FrameGrabber::SIGNATURE_WIDTH;
    const int height = FrameGrabber::SIGNATURE_HEIGHT;
    // SWS_AREA: 줄일 때 칸 안의 픽셀을 평균한다 (점 하나를 고르면 잡음에 흔들린다).
    SwsContext* scaler = sws_getContext(source->width, source->height, static_cast<AVPixelFormat>(source->format),
                                        width, height, AV_PIX_FMT_GRAY8, SWS_AREA, nullptr, nullptr, nullptr);
    AVFrame* small = av_frame_alloc();
    small->format = AV_PIX_FMT_GRAY8;
    small->width = width;
    small->height = height;
    if (scaler && av_frame_get_buffer(small, 0) >= 0) {
        sws_scale(scaler, source->data, source->linesize, 0, source->height, small->data, small->linesize);
        signature.resize(width * height);
        for (int y = 0; y < height; ++y) {
            memcpy(signature.data() + y * width, small->data[0] + y * small->linesize[0], size_t(width));
        }
    }
    av_frame_free(&small);
    sws_freeContext(scaler);
    return signature;
}

} // namespace

QByteArray FrameGrabber::changeMap(const QByteArray& previous, const QByteArray& current, int delta) {
    QByteArray map;
    if (previous.size() != current.size() || current.isEmpty()) {
        return map;
    }
    const auto* a = reinterpret_cast<const uchar*>(previous.constData());
    const auto* b = reinterpret_cast<const uchar*>(current.constData());
    const int count = int(current.size());
    // 화면 전체의 밝기 이동(자동 노출, 해가 구름에 가림)은 변화로 치지 않는다.
    qint64 sum = 0;
    for (int i = 0; i < count; ++i) {
        sum += int(b[i]) - int(a[i]);
    }
    const int shift = int(sum / count);
    map.resize(count);
    for (int i = 0; i < count; ++i) {
        map[i] = qAbs(int(b[i]) - int(a[i]) - shift) > delta ? 1 : 0;
    }
    return map;
}

int FrameGrabber::countChanged(const QByteArray& map, const QByteArray& mask) {
    const bool masked = mask.size() == map.size();
    int changed = 0;
    for (int i = 0; i < map.size(); ++i) {
        if (map[i] && !(masked && mask[i])) {
            ++changed;
        }
    }
    return changed;
}

FrameGrabber::Result FrameGrabber::grab(const QString& codec, const QByteArray& packet, const QByteArray& previousSignature,
                                        const QByteArray& mask, int maxImageSide, int thumbWidth) {
    Result result;
    AVFrame* frame = decodeOne(codec, packet, &result.error);
    if (!frame) {
        return result;
    }
    result.sourceWidth = frame->width;
    result.sourceHeight = frame->height;
    result.signature = makeSignature(frame);
    if (!previousSignature.isEmpty() && !result.signature.isEmpty()) {
        const QByteArray map = changeMap(previousSignature, result.signature);
        // 크기가 달라 견줄 수 없으면 전부 달라진 것으로 본다.
        result.changedCells = map.isEmpty() ? int(result.signature.size()) : countChanged(map, mask);
        if (result.changedCells < MIN_CHANGED_CELLS) {
            result.unchanged = true;
            result.ok = true;
            av_frame_free(&frame);
            return result;
        }
    }

    // 비율을 지켜 줄인다(늘리지는 않는다). JPEG 4:2:0 이라 짝수로 맞춘다.
    const int longSide = qMax(frame->width, frame->height);
    const double scale = longSide > maxImageSide ? double(maxImageSide) / longSide : 1.0;
    result.width = qMax(2, int(frame->width * scale + 0.5) & ~1);
    result.height = qMax(2, int(frame->height * scale + 0.5) & ~1);
    const int thumbW = qMax(2, qMin(thumbWidth, result.width) & ~1);
    const int thumbH = qMax(2, int(double(thumbW) * frame->height / frame->width + 0.5) & ~1);

    result.image = encodeJpeg(frame, result.width, result.height, &result.error);
    if (!result.image.isEmpty()) {
        result.thumbnail = encodeJpeg(frame, thumbW, thumbH, &result.error);
    }
    result.ok = !result.image.isEmpty() && !result.thumbnail.isEmpty();
    av_frame_free(&frame);
    return result;
}
