#include "Renderer.h"
#include <QDebug>
extern "C" {
#include <libavutil/frame.h>
}
#include "logger/logger.h"

// clang-format off
static const float vertices[] = {
    // x, y, u, v
    -1.0f,  1.0f,   0.0f, 0.0f,  // Top-left
    -1.0f, -1.0f,   0.0f, 1.0f,  // Bottom-left
     1.0f,  1.0f,   1.0f, 0.0f,  // Top-right
     1.0f, -1.0f,   1.0f, 1.0f   // Bottom-right
};
// clang-format on

void Renderer::start(GetFrameFunc getFrameFunc) 
{
    NEAPU_FUNC_TRACE;
    m_getFrameFunc = getFrameFunc;
    m_running = true;
    update();
}

void Renderer::stop() 
{
    NEAPU_FUNC_TRACE;
    m_running = false;
}

void Renderer::initializeGL()
{
    initializeOpenGLFunctions();
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

    initializeShaders();

    glGenVertexArrays(1, &m_vao);
    glBindVertexArray(m_vao);

    glGenBuffers(1, &m_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);

    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

    // 位置熟悉
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);

    // 纹理坐标
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glEnableVertexAttribArray(1);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void Renderer::resizeGL(int w, int h) 
{
    glViewport(0, 0, w, h);
}

void Renderer::paintGL() 
{
    if (!m_running || !m_getFrameFunc) {
        return;
    }
    auto* frame = m_getFrameFunc();
    if (!frame) {
        update();
        return;
    }

    qDebug() << "Rendering frame with PTS:" << frame->pts;

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    updateTexture(frame);

    // 释放已使用的帧，防止内存泄漏
    av_frame_free(&frame);

    m_shaderProgram->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_textureY);
    m_shaderProgram->setUniformValue("yTexture", 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_textureUV);
    m_shaderProgram->setUniformValue("uvTexture", 1);

    glBindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);

    m_shaderProgram->release();

    if (m_running) {
        update();
    }
}

void Renderer::initializeShaders() 
{
    QOpenGLShader vertexShader(QOpenGLShader::Vertex);
    if (!vertexShader.compileSourceFile(":/shaders/video_vert.glsl")) {
        qWarning() << "Vertex shader compilation failed:" << vertexShader.log();
        return;
    }

    QOpenGLShader fragmentShader(QOpenGLShader::Fragment);
    if (!fragmentShader.compileSourceFile(":/shaders/nv12_frag.glsl")) {
        qWarning() << "Fragment shader compilation failed:" << fragmentShader.log();
        return;
    }

    m_shaderProgram = new QOpenGLShaderProgram();
    m_shaderProgram->addShader(&vertexShader);
    m_shaderProgram->addShader(&fragmentShader);
    if (!m_shaderProgram->link()) {
        qWarning() << "Shader program linking failed:" << m_shaderProgram->log();
        delete m_shaderProgram;
        m_shaderProgram = nullptr;
        return;
    }
}

void Renderer::createTexture(int width, int height) 
{
    if (m_textureY) {
        glDeleteTextures(1, &m_textureY);
        m_textureY = 0;
    }
    if (m_textureUV) {
        glDeleteTextures(1, &m_textureUV);
        m_textureUV = 0;
    }

    // 创建Y平面纹理
    glGenTextures(1, &m_textureY);
    glBindTexture(GL_TEXTURE_2D, m_textureY);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RED, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // 创建UV平面纹理
    glGenTextures(1, &m_textureUV);
    glBindTexture(GL_TEXTURE_2D, m_textureUV);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG, width / 2, height / 2, 0, GL_RG, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // 解绑纹理
    glBindTexture(GL_TEXTURE_2D, 0);

    m_textureWidth = width;
    m_textureHeight = height;
}

void Renderer::updateTexture(AVFrame* frame) 
{
    if (!frame) {
        return;
    }

    if (!m_textureY || !m_textureUV ||
        m_textureWidth != frame->width || m_textureHeight != frame->height) {
        createTexture(frame->width, frame->height);
    }

    // 更新Y平面纹理
    glBindTexture(GL_TEXTURE_2D, m_textureY);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, frame->linesize[0]);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, frame->width, frame->height,
                    GL_RED, GL_UNSIGNED_BYTE, frame->data[0]);


    // 更新UV平面纹理
    // linesize[1] 是字节数，UV平面每像素2字节(RG)，所以像素数需要除以2
    glBindTexture(GL_TEXTURE_2D, m_textureUV);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, frame->linesize[1] / 2);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, frame->width / 2, frame->height / 2,
                    GL_RG, GL_UNSIGNED_BYTE, frame->data[1]);

    // 恢复默认行对齐
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
}
