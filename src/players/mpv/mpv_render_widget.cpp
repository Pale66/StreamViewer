#include "players/mpv/mpv_render_widget.h"

#include <QDebug>
#include <QMetaObject>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPointer>

#include <mpv/render_gl.h>

MpvRenderWidget::MpvRenderWidget(mpv_handle* mpv, QWidget* parent)
    : QOpenGLWidget(parent)
    , m_mpv(mpv)
{
    setMinimumSize(160, 90);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAutoFillBackground(false);
}

MpvRenderWidget::~MpvRenderWidget()
{
    releaseContext();
}

void MpvRenderWidget::releaseContext()
{
    destroyContext();
}

void MpvRenderWidget::initializeGL()
{
    if (QOpenGLContext* current = context()) {
        if (m_trackedContext != current) {
            m_trackedContext = current;
            connect(current, &QOpenGLContext::aboutToBeDestroyed, this, &MpvRenderWidget::destroyContext,
                    Qt::DirectConnection);
        }
    }
    createContext();
}

void MpvRenderWidget::paintGL()
{
    if (!m_renderContext) {
        QOpenGLFunctions* functions = context() ? context()->functions() : nullptr;
        if (functions) {
            functions->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            functions->glClear(GL_COLOR_BUFFER_BIT);
        }
        return;
    }

    const qreal ratio = devicePixelRatioF();
    const int width = qMax(1, static_cast<int>(this->width() * ratio));
    const int height = qMax(1, static_cast<int>(this->height() * ratio));

    mpv_opengl_fbo fbo;
    fbo.fbo = static_cast<int>(defaultFramebufferObject());
    fbo.w = width;
    fbo.h = height;
    fbo.internal_format = 0;

    int flipY = 1;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flipY},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    mpv_render_context_render(m_renderContext, params);
}

void* MpvRenderWidget::getProcAddress(void* context, const char* name)
{
    Q_UNUSED(context);
    QOpenGLContext* current = QOpenGLContext::currentContext();
    if (!current) {
        return nullptr;
    }
    return reinterpret_cast<void*>(current->getProcAddress(name));
}

void MpvRenderWidget::onMpvUpdate(void* data)
{
    auto* widget = static_cast<MpvRenderWidget*>(data);
    if (!widget) {
        return;
    }
    QMetaObject::invokeMethod(widget, [widget]() { widget->update(); }, Qt::QueuedConnection);
}

void MpvRenderWidget::createContext()
{
    if (m_renderContext || !m_mpv) {
        return;
    }

    mpv_opengl_init_params glInit;
    glInit.get_proc_address = &MpvRenderWidget::getProcAddress;
    glInit.get_proc_address_ctx = nullptr;

    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInit},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    const int result = mpv_render_context_create(&m_renderContext, m_mpv, params);
    if (result < 0) {
        m_renderContext = nullptr;
        qCritical("Could not create the mpv render context: %s", mpv_error_string(result));
        return;
    }

    mpv_render_context_set_update_callback(m_renderContext, &MpvRenderWidget::onMpvUpdate, this);
    update();
}

void MpvRenderWidget::destroyContext()
{
    if (!m_renderContext) {
        return;
    }

    if (context() && context()->isValid()) {
        makeCurrent();
        mpv_render_context_set_update_callback(m_renderContext, nullptr, nullptr);
        mpv_render_context_free(m_renderContext);
        m_renderContext = nullptr;
        doneCurrent();
    } else {
        m_renderContext = nullptr;
    }
}
