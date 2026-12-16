#include "app/build_info.h"

#include "build_info_generated.h"

namespace BuildInfo {

QString commitId()
{
    return QString::fromLatin1(kCommitId);
}

QString buildTimestamp()
{
    return QString::fromLatin1(kBuildTimestamp);
}

} // namespace BuildInfo
