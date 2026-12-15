#pragma once

#include <QToolButton>

class QPropertyAnimation;
class QTimer;

// Semi-transparent sidebar toggle in the top-left corner of the player page.
// It slides out after a short idle delay and slides in when the pointer enters
// a hot zone around the corner that is larger than the button itself.
class SidebarToggleButton final : public QToolButton
{
    Q_OBJECT

public:
    explicit SidebarToggleButton(QWidget* parent);

    void setAvailable(bool available);
    bool isAvailable() const { return m_available; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void updatePointer();
    void reveal();
    void conceal();

    QPropertyAnimation* m_slide = nullptr;
    QTimer* m_pointerTimer = nullptr;
    QTimer* m_hideTimer = nullptr;
    bool m_available = false;
    bool m_desiredVisible = false;
};
