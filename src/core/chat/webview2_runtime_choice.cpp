#include "core/chat/webview2_runtime_choice.h"

namespace webview2_runtime {

QList<Candidate> candidates(const Inventory& inventory)
{
    const QString overrideFolder = inventory.overrideFolder.trimmed();
    if (!overrideFolder.isEmpty()) {
        if (!inventory.overrideValid) {
            return {};
        }
        Candidate candidate;
        candidate.source = Source::Override;
        candidate.folder = overrideFolder;
        return {candidate};
    }

    QList<Candidate> result;
    const QString systemVersion = inventory.systemVersion.trimmed();
    if (!systemVersion.isEmpty()) {
        Candidate candidate;
        candidate.source = Source::System;
        candidate.version = systemVersion;
        result.append(candidate);
    }
    const QString managedFolder = inventory.managedFolder.trimmed();
    if (!managedFolder.isEmpty()) {
        Candidate candidate;
        candidate.source = Source::Managed;
        candidate.folder = managedFolder;
        result.append(candidate);
    }
    return result;
}

bool available(const Inventory& inventory)
{
    return !candidates(inventory).isEmpty();
}

} // namespace webview2_runtime
