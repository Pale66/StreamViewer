#include "core/dvr/dvr_types.h"

QString dvrModeToValue(DvrMode mode)
{
    switch (mode) {
    case DvrMode::Buffer:
        return QStringLiteral("buffer");
    case DvrMode::Separate:
        return QStringLiteral("separate");
    case DvrMode::Off:
        break;
    }
    return QStringLiteral("off");
}

DvrMode dvrModeFromValue(const QString& value)
{
    const QString normalized = value.trimmed().toLower();
    if (normalized == QStringLiteral("buffer")) {
        return DvrMode::Buffer;
    }
    if (normalized == QStringLiteral("separate")) {
        return DvrMode::Separate;
    }
    return DvrMode::Off;
}
