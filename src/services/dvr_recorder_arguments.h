#pragma once

#include "core/player/stream_info.h"

#include <QString>
#include <QStringList>

// Builds the FFmpeg invocation that copies the selected media inputs into a
// segmenting HLS recording. FFmpeg only writes source.m3u8 and segment files;
// DvrBuffer publishes the playlist that playback reads.
QStringList buildDvrRecorderArguments(const QList<MediaInput>& inputs, const QString& directory,
                                      const QString& cookiesFile = QString());
