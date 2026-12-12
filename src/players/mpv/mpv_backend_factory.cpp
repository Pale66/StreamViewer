#include "players/mpv/mpv_backend_factory.h"

#include "players/mpv/mpv_backend.h"

#include <utility>

MpvBackendFactory::MpvBackendFactory(QString ytdlpPath, QString cookiesFile)
    : m_ytdlpPath(std::move(ytdlpPath))
    , m_cookiesFile(std::move(cookiesFile))
{
}

IPlayerBackend* MpvBackendFactory::create(QObject* parent)
{
    return new MpvBackend(m_ytdlpPath, m_cookiesFile, parent);
}
