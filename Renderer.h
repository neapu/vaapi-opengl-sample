#pragma once
#include <QOpenGLWidget>
#include <QOpenGLFunctions_4_5_Core>
#include <QOpenGLShaderProgram>
#include <functional>
#include <atomic>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <va/va.h>
#include <va/va_drmcommon.h>

typedef struct AVFrame AVFrame;

using GetFrameFunc = std::function<AVFrame*()>;

class Renderer : public QOpenGLWidget, protected QOpenGLFunctions_4_5_Core {
    Q_OBJECT
public:
    explicit Renderer(QWidget* parent = nullptr) : QOpenGLWidget(parent) {}
    ~Renderer() override;

    void start(GetFrameFunc getFrameFunc, VADisplay vaDisplay);
    void stop();

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;

    void initializeShaders();
    void initializeEGL();
    
    // 零拷贝：从 VAAPI surface 创建 EGL 纹理
    bool updateTextureFromVAAPI(AVFrame* frame);
    void cleanupEGLImages();

private:
    GetFrameFunc m_getFrameFunc;
    QOpenGLShaderProgram* m_shaderProgram{nullptr};
    GLuint m_vao{0};
    GLuint m_vbo{0};
    std::atomic_bool m_running{false};
    int m_textureWidth{0};
    int m_textureHeight{0};
    GLuint m_textureY{0};
    GLuint m_textureUV{0};
    
    // VAAPI/EGL 零拷贝相关
    VADisplay m_vaDisplay{nullptr};
    EGLDisplay m_eglDisplay{EGL_NO_DISPLAY};
    EGLImage m_eglImageY{EGL_NO_IMAGE};
    EGLImage m_eglImageUV{EGL_NO_IMAGE};
    
    // EGL 扩展函数
    PFNEGLCREATEIMAGEKHRPROC m_eglCreateImageKHR{nullptr};
    PFNEGLDESTROYIMAGEKHRPROC m_eglDestroyImageKHR{nullptr};
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC m_glEGLImageTargetTexture2DOES{nullptr};
};