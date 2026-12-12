#pragma once

#include "core/player/iplayer_backend.h"

#include <QString>

class MpvBackend;

class MpvBackendFactory final : public IPlayerBackendFactory
{
public:
    MpvBackendFactory(QString ytdlpPath, QString cookiesFile);

    IPlayerBackend* create(QObject* parent) override;

private:
    QString m_ytdlpPath;
    QString m_cookiesFile;
};
