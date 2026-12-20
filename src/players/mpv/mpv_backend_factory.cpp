#include "players/mpv/mpv_backend_factory.h"

#include "players/mpv/mpv_backend.h"

#include <utility>

MpvBackendFactory::MpvBackendFactory(QString ytdlpPath, QString cookiesFile)
    : MpvBackendFactory([path = std::move(ytdlpPath)]() { return path; }, std::move(cookiesFile))
{
}

MpvBackendFactory::MpvBackendFactory(std::function<QString()> ytdlpPathProvider,
                                     QString cookiesFile)
    : m_ytdlpPath(std::move(ytdlpPathProvider))
    , m_cookiesFile(std::move(cookiesFile))
{
}

IPlayerBackend* MpvBackendFactory::create(QObject* parent)
{
    const QString ytdlpPath = m_ytdlpPath ? m_ytdlpPath().trimmed() : QString();
    return new MpvBackend(ytdlpPath, m_cookiesFile, parent);
}
