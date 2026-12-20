#pragma once

#include "core/player/iplayer_backend.h"

#include <QString>

#include <functional>

class MpvBackend;

class MpvBackendFactory final : public IPlayerBackendFactory
{
public:
    MpvBackendFactory(QString ytdlpPath, QString cookiesFile);
    MpvBackendFactory(std::function<QString()> ytdlpPathProvider, QString cookiesFile);

    IPlayerBackend* create(QObject* parent) override;

private:
    std::function<QString()> m_ytdlpPath;
    QString m_cookiesFile;
};
