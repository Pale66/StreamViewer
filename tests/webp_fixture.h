#pragma once

#include <QByteArray>

// 8x8 solid-colour WebP image, generated with the bundled FFmpeg. Exercises
// the Qt WebP plugin without a network round trip.
inline QByteArray webpFixture()
{
    return QByteArray::fromBase64(
        "UklGRjoAAABXRUJQVlA4IC4AAADwAQCdASoIAAgAAgA0JaACdLoB+AAEyAAA/su3/9cB+cB+cB/Mt/+QXLC64jAA");
}
