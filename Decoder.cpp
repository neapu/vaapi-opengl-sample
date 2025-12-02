#include "Decoder.h"
#include <QDebug>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vaapi.h>
}
#include "logger/logger.h"

static QString getFFmpegErrorString(int errNum)
{
    char errBuf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(errNum, errBuf, sizeof(errBuf));
    return QString::fromUtf8(errBuf);
}

static int64_t getCurrentTimeUs()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

Decoder::~Decoder() 
{
    close();
}

bool Decoder::open(const QString& filePath)
{
    NEAPU_FUNC_TRACE;
    close();

    if (!initializeFormatContext(filePath)) {
        return false;
    }

    if (!initializeCodecContext()) {
        avformat_close_input(&m_formatContext);
        m_formatContext = nullptr;
        return false;
    }

    qInfo() << "Opened video file successfully.";

    return true;
}

void Decoder::close() 
{
    NEAPU_FUNC_TRACE;

    stop();

    {
        std::unique_lock<std::mutex> lock(m_mutex);
        while (!m_frameQueue.empty()) {
            AVFrame* frame = m_frameQueue.front();
            av_frame_free(&frame);
            m_frameQueue.pop();
        }
    }

    if (m_codecContext) {
        avcodec_free_context(&m_codecContext);
        m_codecContext = nullptr;
    }

    if (m_formatContext) {
        avformat_close_input(&m_formatContext);
        m_formatContext = nullptr;
    }

    if (m_hwDeviceCtx) {
        av_buffer_unref(&m_hwDeviceCtx);
        m_hwDeviceCtx = nullptr;
    }
    
    m_vaDisplay = nullptr;
}

void Decoder::start() 
{
    NEAPU_FUNC_TRACE;
    if (m_running) {
        return;
    }
    m_running = true;
    m_startTimeUs = getCurrentTimeUs();
    m_decodeThread = std::thread(&Decoder::decodeThreadFunc, this);
}

void Decoder::stop() 
{
    NEAPU_FUNC_TRACE;
    if (!m_running) {
        return;
    }
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_running = false;
        m_condition.notify_all();
    }
    if (m_decodeThread.joinable()) {
        m_decodeThread.join();
    }
}

AVFrame* Decoder::getFrame()
{
    std::unique_lock<std::mutex> lock(m_mutex);
    if (m_frameQueue.empty()) {
        return nullptr;
    }
    AVFrame* frame = m_frameQueue.front();
    auto timebase = m_formatContext->streams[m_videoStreamIndex]->time_base;
    auto ptsUs = av_rescale_q(frame->pts, timebase, AVRational{1, 1000000});
    auto expectedPlayTimeUs = m_startTimeUs + ptsUs;
    auto currentTimeUs = getCurrentTimeUs();
    if (expectedPlayTimeUs > currentTimeUs) {
        // 还没到渲染时间，跳过
        return nullptr;
    }
    m_frameQueue.pop();
    m_condition.notify_one();
    return frame;
}

void Decoder::decodeThreadFunc()
{
    NEAPU_FUNC_TRACE;
    auto* packet = av_packet_alloc();
    while (m_running) {
        int ret = av_read_frame(m_formatContext, packet);
        if (ret < 0) {
            if (ret == AVERROR_EOF) {
                qInfo() << "End of file reached.";
            } else {
                qWarning() << "Error reading frame:" << getFFmpegErrorString(ret);
            }
            break;
        }

        if (packet->stream_index != m_videoStreamIndex) {
            av_packet_unref(packet);
            continue;
        }

        ret = avcodec_send_packet(m_codecContext, packet);
        if (ret < 0) {
            qWarning() << "Error sending packet to decoder:" << getFFmpegErrorString(ret);
            av_packet_unref(packet);
            continue;
        }

        for (;;) {
            auto* frame = av_frame_alloc();
            ret = avcodec_receive_frame(m_codecContext, frame);
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                av_frame_free(&frame);
                break;
            } else if (ret < 0) {
                qWarning() << "Error receiving frame from decoder:" << getFFmpegErrorString(ret);
                av_frame_free(&frame);
                break;
            }

            // 零拷贝：直接使用硬件帧，不做 GPU->CPU 转换
            if (frame->format != m_hwPixelFormat) {
                qWarning() << "Received frame with unexpected pixel format:" << frame->format;
                av_frame_free(&frame);
                continue;
            }

            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_condition.wait(lock, [this]() { return m_frameQueue.size() < 10 || !m_running; });
                if (!m_running) {
                    av_frame_free(&frame);
                    break;
                }
                m_frameQueue.push(frame);
            }
        }
    }
    av_packet_free(&packet);
}

bool Decoder::initializeFormatContext(const QString& filePath)
{
    int ret = avformat_open_input(&m_formatContext, filePath.toStdString().c_str(), nullptr, nullptr);
    if (ret < 0) {
        qWarning() << "Failed to open input file:" << getFFmpegErrorString(ret);
        return false;
    }

    ret = avformat_find_stream_info(m_formatContext, nullptr);
    if (ret < 0) {
        qWarning() << "Failed to find stream info:" << getFFmpegErrorString(ret);
        avformat_close_input(&m_formatContext);
        m_formatContext = nullptr;
        return false;
    }

    m_videoStreamIndex = av_find_best_stream(m_formatContext, AVMEDIA_TYPE_VIDEO, -1, -1, &m_codec, 0);
    if (m_videoStreamIndex < 0) {
        qWarning() << "Failed to find video stream in the input file.";
        avformat_close_input(&m_formatContext);
        m_formatContext = nullptr;
        return false;
    }

    return true;
}

bool Decoder::initializeCodecContext()
{
    m_codecContext = avcodec_alloc_context3(m_codec);
    if (!m_codecContext) {
        qWarning() << "Failed to allocate codec context.";
        return false;
    }

    auto stream = m_formatContext->streams[m_videoStreamIndex];
    int ret = avcodec_parameters_to_context(m_codecContext, stream->codecpar);
    if (ret < 0) {
        qWarning() << "Failed to copy codec parameters to codec context:" << getFFmpegErrorString(ret);
        avcodec_free_context(&m_codecContext);
        m_codecContext = nullptr;
        return false;
    }

    if (!initializeHwaccel()) {
        avcodec_free_context(&m_codecContext);
        m_codecContext = nullptr;
        return false;
    }

    ret = avcodec_open2(m_codecContext, m_codec, nullptr);
    if (ret < 0) {
        qWarning() << "Failed to open codec:" << getFFmpegErrorString(ret);
        avcodec_free_context(&m_codecContext);
        m_codecContext = nullptr;
        return false;
    }

    return true;
}

bool Decoder::initializeHwaccel()
{
    auto deviceType = AV_HWDEVICE_TYPE_VAAPI;
    for (int i = 0;; i++) {
        const AVCodecHWConfig* config = avcodec_get_hw_config(m_codec, i);
        if (!config) {
            qWarning() << "Decoder does not support the required hardware acceleration.";
            return false;
        }
        if (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX &&
            config->device_type == deviceType) {
            m_hwPixelFormat = config->pix_fmt;
            break;
        }
    }
    if (m_hwPixelFormat == AV_PIX_FMT_NONE) {
        qWarning() << "Decoder does not support the required hardware pixel format.";
        return false;
    }

    int ret = av_hwdevice_ctx_create(&m_hwDeviceCtx, deviceType, nullptr, nullptr, 0);
    if (ret < 0) {
        qWarning() << "Failed to create hardware device context:" << getFFmpegErrorString(ret);
        return false;
    }

    // 获取 VADisplay 用于零拷贝渲染
    auto* hwctx = reinterpret_cast<AVHWDeviceContext*>(m_hwDeviceCtx->data);
    auto* vactx = reinterpret_cast<AVVAAPIDeviceContext*>(hwctx->hwctx);
    m_vaDisplay = vactx->display;
    qInfo() << "VADisplay obtained for zero-copy rendering:" << m_vaDisplay;

    m_codecContext->hw_device_ctx = av_buffer_ref(m_hwDeviceCtx);
    m_codecContext->opaque = this;
    m_codecContext->get_format = [](AVCodecContext *ctx, const enum AVPixelFormat *pix_fmts) -> enum AVPixelFormat {
        Decoder* decoder = static_cast<Decoder*>(ctx->opaque);
        for (const enum AVPixelFormat* p = pix_fmts; *p != AV_PIX_FMT_NONE; p++) {
            if (*p == decoder->m_hwPixelFormat) {
                return *p;
            }
        }
        qWarning() << "Failed to get the required hardware pixel format.";
        return AV_PIX_FMT_NONE;
    };

    return true;
}