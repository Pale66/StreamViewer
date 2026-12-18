#pragma once

#include <QFrame>
#include <QString>

// Common lifecycle and presentation interface for every multi-view pane.
// The layout tree stores only pane IDs; LayoutView and MultiViewPage operate
// on this interface so player panes and chat tiles share splitting, dragging,
// swapping, focus modes, and cleanup without recreating pane widgets.
class Pane : public QFrame
{
    Q_OBJECT

public:
    explicit Pane(QWidget* parent = nullptr)
        : QFrame(parent)
    {
    }
    ~Pane() override = default;

    // Stable leaf ID stored in the layout tree.
    virtual QString paneId() const = 0;

    // Releases expensive resources before the pane is hidden or deleted.
    virtual void prepareForClose() {}

    virtual void setActive(bool active) = 0;
    virtual void setFocusState(bool maximized, bool fullscreen) = 0;
    virtual void setDragEnabled(bool enabled) = 0;
    virtual bool isDragEnabled() const = 0;

    // Native child windows have airspace above Qt-painted siblings. A pane
    // that hosts native content hides it while a Qt drop preview is shown.
    virtual void setDropPreviewActive(bool active) { Q_UNUSED(active); }

signals:
    void activated(const QString& paneId);
    void closeRequested(const QString& paneId);
    void maximizeRequested(const QString& paneId);
    void fullscreenRequested(const QString& paneId);
};
