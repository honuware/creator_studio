#pragma once

#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>

#include "obs_websocket_config.h"
#include "probe_command_line.h"

struct ConnectionSettings {
    QUrl url;
    QString password;
    // Where the port and password came from, and anything worth fixing first,
    // for the probe's opening lines. Never contains the password itself.
    QStringList notes;
};

// Decides the URL and password: the command line and OBS_WEBSOCKET_PASSWORD
// win, then OBS's saved settings, then obs-websocket's defaults. obsConfig is
// nullopt when the settings file could not be read, and configError says why.
ConnectionSettings resolveConnectionSettings(const ProbeOptions& options,
                                             const std::optional<ObsWebSocketConfig>& obsConfig,
                                             const QString& configError);
