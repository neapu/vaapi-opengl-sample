#include <QApplication>
#include "logger/logger.h"
#include <QDebug>
#include "Decoder.h"
#include "Renderer.h"

// clang-format off
void qtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
    switch (type) {
    case QtDebugMsg:
        neapu::Logger(NEAPU_LOG_LEVEL_DEBUG, context.file, context.line, context.function) << msg.toStdString();
        break;
    case QtInfoMsg:
        neapu::Logger(NEAPU_LOG_LEVEL_INFO, context.file, context.line, context.function) << msg.toStdString();
        break;
    case QtWarningMsg:
        neapu::Logger(NEAPU_LOG_LEVEL_WARNING, context.file, context.line, context.function) << msg.toStdString();
        break;
    case QtCriticalMsg:
    case QtFatalMsg:
        neapu::Logger(NEAPU_LOG_LEVEL_ERROR, context.file, context.line, context.function) << msg.toStdString();
        break;
    }
}
// clang-format on

int main(int argc, char* argv[])
{
    neapu::Logger::setPrintLevel(NEAPU_LOG_LEVEL_INFO);
#ifdef DEBUG
    neapu::Logger::setLogLevel(NEAPU_LOG_LEVEL_DEBUG, SOURCE_DIR "/logs", "VaapiOpenGLSample");
#else
    neapu::Logger::setLogLevel(NEAPU_LOG_LEVEL_DEBUG, "logs", "VaapiOpenGLSample");
#endif
    qInstallMessageHandler(qtMessageHandler);

    QApplication app(argc, argv);

    Renderer renderer;
    renderer.resize(800, 600);
    renderer.show();

    Decoder decoder;
    if (!decoder.open("/home/neapu/Videos/test-hevc-10bit.mp4")) {
        qWarning() << "Failed to open video file.";
        return -1;
    }
    decoder.start();
    renderer.start([&decoder]() -> AVFrame* {
        return decoder.getFrame();
    }, decoder.getVADisplay());

    return app.exec();
}