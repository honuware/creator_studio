#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

// The obs-websocket server settings OBS saves on this machine
// (Tools > WebSocket Server Settings). Reading them lets the probe connect
// without anyone typing the password, and without it ever being printed.
struct ObsWebSocketConfig {
    bool serverEnabled = false;
    int serverPort = 4455;
    bool authenticationRequired = true;
    QString serverPassword;
};

// <obsConfigDirectory>/plugin_config/obs-websocket/config.json
QString obsWebSocketConfigPath(const QString& obsConfigDirectory);

// Where OBS keeps its settings: %APPDATA%/obs-studio on Windows,
// ~/Library/Application Support/obs-studio on macOS, ~/.config/obs-studio
// elsewhere. Portable OBS installs keep them beside the program instead; pass
// --obs-config for those.
QString defaultObsConfigDirectory();

// Missing keys keep their defaults. Fails on anything that is not a JSON object
// or on a port outside 1-65535.
std::optional<ObsWebSocketConfig> parseObsWebSocketConfig(const QByteArray& json,
                                                          QString* errorMessage = nullptr);

std::optional<ObsWebSocketConfig> loadObsWebSocketConfig(const QString& path,
                                                         QString* errorMessage = nullptr);
