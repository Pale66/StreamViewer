#pragma once

#include <QOpenGLWidget>
#include <QPointer>

#include <mpv/client.h>
#include <mpv/render.h>

// Displays one libmpv render context inside a Qt widget.
//
// The mpv instance is owned by MpvBackend and outlives this widget. When the
// OpenGL context is destroyed (for example while the multi-view page is
// hidden) the render context is freed; initializeGL() creates a new one on
// return, without touching playback.
class MpvRenderWidget final : public QOpenGLWidget
{
    Q_OBJECT

public:
    explicit MpvRenderWidget(mpv_handle* mpv, QWidget* parent = nullptr);
    ~MpvRenderWidget() override;

    // Must be called on the GUI thread while the widget is still alive, before
    // the mpv instance is destroyed.
    void releaseContext();

protected:
    void initializeGL() override;
    void paintGL() override;

private:
    static void* getProcAddress(void* context, const char* name);
    static void onMpvUpdate(void* data);
    void createContext();
    void destroyContext();

    mpv_handle* m_mpv = nullptr;
    mpv_render_context* m_renderContext = nullptr;
    QPointer<QOpenGLContext> m_trackedContext;
};
