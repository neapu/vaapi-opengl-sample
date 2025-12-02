#include "Renderer.h"
#include <QDebug>
#include <unistd.h>
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vaapi.h>
#include <libdrm/drm_fourcc.h>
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

Renderer::~Renderer()
{
    cleanupEGLImages();
    if (m_textureY) {
        glDeleteTextures(1, &m_textureY);
    }
    if (m_textureUV) {
        glDeleteTextures(1, &m_textureUV);
    }
}

void Renderer::start(GetFrameFunc getFrameFunc, VADisplay vaDisplay) 
{
    NEAPU_FUNC_TRACE;
    m_getFrameFunc = getFrameFunc;
    m_vaDisplay = vaDisplay;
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

    initializeEGL();
    initializeShaders();

    glGenVertexArrays(1, &m_vao);
    glBindVertexArray(m_vao);

    glGenBuffers(1, &m_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);

    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

    // 位置属性
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);

    // 纹理坐标
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glEnableVertexAttribArray(1);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    // 创建纹理对象
    glGenTextures(1, &m_textureY);
    glGenTextures(1, &m_textureUV);
}

void Renderer::initializeEGL()
{
    // 获取当前 EGL display
    m_eglDisplay = eglGetCurrentDisplay();
    if (m_eglDisplay == EGL_NO_DISPLAY) {
        qWarning() << "Failed to get EGL display";
        return;
    }

    // 加载 EGL 扩展函数
    m_eglCreateImageKHR = reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(
        eglGetProcAddress("eglCreateImageKHR"));
    m_eglDestroyImageKHR = reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(
        eglGetProcAddress("eglDestroyImageKHR"));
    m_glEGLImageTargetTexture2DOES = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(
        eglGetProcAddress("glEGLImageTargetTexture2DOES"));

    if (!m_eglCreateImageKHR || !m_eglDestroyImageKHR || !m_glEGLImageTargetTexture2DOES) {
        qWarning() << "Failed to load EGL extension functions";
        return;
    }

    qInfo() << "EGL initialized for zero-copy rendering";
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
    
    bool success = updateTextureFromVAAPI(frame);
    
    // 释放已使用的帧
    av_frame_free(&frame);
    
    if (!success) {
        if (m_running) {
            update();
        }
        return;
    }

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

void Renderer::cleanupEGLImages()
{
    if (m_eglDestroyImageKHR) {
        if (m_eglImageY != EGL_NO_IMAGE) {
            m_eglDestroyImageKHR(m_eglDisplay, m_eglImageY);
            m_eglImageY = EGL_NO_IMAGE;
        }
        if (m_eglImageUV != EGL_NO_IMAGE) {
            m_eglDestroyImageKHR(m_eglDisplay, m_eglImageUV);
            m_eglImageUV = EGL_NO_IMAGE;
        }
    }
}

bool Renderer::updateTextureFromVAAPI(AVFrame* frame)
{
    if (!frame || !m_vaDisplay || !m_eglCreateImageKHR || !m_glEGLImageTargetTexture2DOES) {
        qWarning() << "Invalid state for VAAPI texture update";
        return false;
    }

    // 获取 VASurfaceID
    VASurfaceID vaSurface = reinterpret_cast<uintptr_t>(frame->data[3]);
    
    // 同步确保解码完成
    VAStatus vaStatus = vaSyncSurface(m_vaDisplay, vaSurface);
    if (vaStatus != VA_STATUS_SUCCESS) {
        qWarning() << "vaSyncSurface failed:" << vaStatus;
        return false;
    }

    // 导出为 DRM PRIME
    VADRMPRIMESurfaceDescriptor primeDesc;
    vaStatus = vaExportSurfaceHandle(
        m_vaDisplay,
        vaSurface,
        VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2,
        VA_EXPORT_SURFACE_READ_ONLY | VA_EXPORT_SURFACE_SEPARATE_LAYERS,
        &primeDesc
    );
    
    if (vaStatus != VA_STATUS_SUCCESS) {
        qWarning() << "vaExportSurfaceHandle failed:" << vaStatus;
        return false;
    }

    // 清理之前的 EGL images
    cleanupEGLImages();

    m_textureWidth = frame->width;
    m_textureHeight = frame->height;

    qDebug() << "VAAPI surface export: num_layers=" << primeDesc.num_layers 
             << ", num_objects=" << primeDesc.num_objects
             << ", frame size=" << frame->width << "x" << frame->height
             << ", fourcc=" << Qt::hex << primeDesc.fourcc;

    // 为每个层（Y 和 UV）创建 EGLImage 和纹理
    for (uint32_t i = 0; i < primeDesc.num_layers && i < 2; i++) {
        const auto& layer = primeDesc.layers[i];
        const auto& object = primeDesc.objects[layer.object_index[0]];

        // 使用 layer 提供的实际 fourcc 格式
        EGLint drmFormat = layer.drm_format;
        
        qDebug() << "Layer" << i << ": drm_format=" << Qt::hex << drmFormat
                 << ", pitch=" << Qt::dec << layer.pitch[0] << ", offset=" << layer.offset[0]
                 << ", num_planes=" << layer.num_planes
                 << ", object_idx=" << layer.object_index[0]
                 << ", drm_modifier=" << Qt::hex << object.drm_format_modifier;
        
        // 计算实际宽高 - 对于 NV12, Y 平面是全尺寸, UV 平面是半尺寸
        EGLint width, height;
        if (i == 0) {
            // Y plane
            width = frame->width;
            height = frame->height;
        } else {
            // UV plane - 对于 NV12/P010 等格式
            width = (frame->width + 1) / 2;
            height = (frame->height + 1) / 2;
        }

        // 创建 EGLImage - 需要支持 DRM modifier (tile 格式)
        // clang-format off
        EGLint attribs[] = {
            EGL_LINUX_DRM_FOURCC_EXT, drmFormat,
            EGL_WIDTH, width,
            EGL_HEIGHT, height,
            EGL_DMA_BUF_PLANE0_FD_EXT, object.fd,
            EGL_DMA_BUF_PLANE0_OFFSET_EXT, static_cast<EGLint>(layer.offset[0]),
            EGL_DMA_BUF_PLANE0_PITCH_EXT, static_cast<EGLint>(layer.pitch[0]),
            EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, static_cast<EGLint>(object.drm_format_modifier & 0xFFFFFFFF),
            EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, static_cast<EGLint>(object.drm_format_modifier >> 32),
            EGL_NONE
        };
        // clang-format on

        EGLImage eglImage = m_eglCreateImageKHR(
            m_eglDisplay,
            EGL_NO_CONTEXT,
            EGL_LINUX_DMA_BUF_EXT,
            nullptr,
            attribs
        );

        if (eglImage == EGL_NO_IMAGE) {
            qWarning() << "Failed to create EGLImage for layer" << i 
                       << ", format:" << Qt::hex << drmFormat
                       << ", size:" << width << "x" << height
                       << ", error:" << eglGetError();
            // 关闭已打开的文件描述符
            for (uint32_t j = 0; j < primeDesc.num_objects; j++) {
                ::close(primeDesc.objects[j].fd);
            }
            return false;
        }

        // 绑定到纹理
        GLuint texture = (i == 0) ? m_textureY : m_textureUV;
        glBindTexture(GL_TEXTURE_2D, texture);
        m_glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, eglImage);
        
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        if (i == 0) {
            m_eglImageY = eglImage;
        } else {
            m_eglImageUV = eglImage;
        }
    }

    glBindTexture(GL_TEXTURE_2D, 0);

    // 关闭文件描述符
    for (uint32_t i = 0; i < primeDesc.num_objects; i++) {
        ::close(primeDesc.objects[i].fd);
    }

    return true;
}
