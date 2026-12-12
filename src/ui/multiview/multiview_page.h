#pragma once

#include "core/channel/channel.h"

#include <QHash>
#include <QWidget>

class PlayerManager;
class LayoutView;
class PaneWidget;

// The multi-view page. Keeps panes alive independently of page visibility and
// owns the layout container.
class MultiViewPage final : public QWidget
{
    Q_OBJECT

public:
    explicit MultiViewPage(PlayerManager& manager, QWidget* parent = nullptr);
    ~MultiViewPage() override;

    QString openChannel(const Channel& channel);
    void closeAll();

private:
    void addPaneForSession(const QString& sessionId);
    void onSessionRemoved(const QString& sessionId);
    void refreshPane(const QString& sessionId);

    PlayerManager& m_manager;
    LayoutView* m_layout = nullptr;
    QHash<QString, PaneWidget*> m_panes;
    bool m_closing = false;
};
