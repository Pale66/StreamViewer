#pragma once

#include <QPoint>
#include <QToolButton>

class QMouseEvent;

// Sidebar button that creates one chat tile on click and can be dragged onto a
// pane to split it on the nearest side.
class NewChatButton final : public QToolButton
{
    Q_OBJECT

public:
    explicit NewChatButton(QWidget* parent = nullptr);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    void startDrag();

    bool m_pressed = false;
    bool m_dragStarted = false;
    QPoint m_pressGlobal;
};
