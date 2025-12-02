#pragma once
#include <QObject>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>

typedef struct AVFrame AVFrame;
typedef struct AVFormatContext AVFormatContext;
typedef struct AVCodecContext AVCodecContext;
typedef struct AVCodec AVCodec;
typedef struct AVBufferRef AVBufferRef;
typedef struct SwsContext SwsContext;
typedef void* VADisplay;

class Decoder : public QObject {
    Q_OBJECT

public:
    explicit Decoder(QObject *parent = nullptr) : QObject(parent) {}
    ~Decoder();

    bool open(const QString &filePath);
    void close();
    void start();
    void stop();
    AVFrame* getFrame();
    
    // 零拷贝渲染需要访问 VADisplay
    VADisplay getVADisplay() const { return m_vaDisplay; }

private:
    void decodeThreadFunc();
    bool initializeFormatContext(const QString &filePath);
    bool initializeCodecContext();
    bool initializeHwaccel();

private:
    AVFormatContext* m_formatContext{nullptr};
    AVCodecContext* m_codecContext{nullptr};
    const AVCodec* m_codec{nullptr};
    AVBufferRef* m_hwDeviceCtx{nullptr};
    SwsContext* m_swsContext{nullptr};
    int m_videoStreamIndex{-1};
    
    VADisplay m_vaDisplay{nullptr};

    bool m_running{false};
    std::thread m_decodeThread;
    std::mutex m_mutex;
    std::condition_variable m_condition;
    std::queue<AVFrame*> m_frameQueue;

    int m_hwPixelFormat{-1};

    int64_t m_startTimeUs{0};
};