#pragma once

#include <QList>
#include <QString>

// Chooses which WebView2 runtime chat tiles should use. The explicit
// webview/runtime_path override is exclusive; otherwise the system
// (Evergreen) runtime is preferred and the app-managed Fixed Version runtime
// is the fallback when no system runtime is installed.
namespace webview2_runtime {

enum class Source {
    System,
    Managed,
    Override,
};

// Settings inputs for runtime resolution.
struct Locations {
    // Raw webview/runtime_path value, possibly empty or invalid.
    QString overrideFolder;
    // Folder of an installed app-managed Fixed Version runtime, empty when absent.
    QString managedFolder;
};

struct Inventory {
    // Non-empty when an override is configured, valid or not.
    QString overrideFolder;
    bool overrideValid = false;
    // Valid app-managed Fixed Version runtime folder, empty when absent.
    QString managedFolder;
    // Version of the installed system runtime, empty when absent.
    QString systemVersion;
};

struct Candidate {
    Source source = Source::System;
    // Empty for the system runtime, which WebView2 resolves itself.
    QString folder;
    QString version;
};

// Ordered candidates to try when starting the environment. An override yields
// exactly one candidate when valid and none when invalid, so a misconfigured
// path never silently falls back to another runtime. Without an override the
// system runtime comes first, followed by the app-managed copy.
QList<Candidate> candidates(const Inventory& inventory);

bool available(const Inventory& inventory);

} // namespace webview2_runtime
