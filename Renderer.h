#pragma once
#include <QOpenGLWidget>
#include <QOpenGLFunctions_4_5_Core>
#include <QOpenGLShaderProgram>
#include <functional>
#include <atomic>

typedef struct AVFrame AVFrame;

using GetFrameFunc = std::function<AVFrame*()>;

class Renderer : public QOpenGLWidget, protected QOpenGLFunctions_4_5_Core {
    Q_OBJECT
public:
    explicit Renderer(QWidget* parent = nullptr) : QOpenGLWidget(parent) {}
    ~Renderer() override = default;

    void start(GetFrameFunc getFrameFunc);
    void stop();

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;

    void initializeShaders();

    void createTexture(int width, int height);
    void updateTexture(AVFrame* frame);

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
};