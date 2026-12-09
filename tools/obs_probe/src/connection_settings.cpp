#include "connection_settings.h"

namespace {

constexpr int kDefaultPort = 4455;

}  // namespace

ConnectionSettings resolveConnectionSettings(const ProbeOptions& options,
                                             const std::optional<ObsWebSocketConfig>& obsConfig,
                                             const QString& configError) {
    ConnectionSettings settings;

    if (!obsConfig) {
        settings.notes.append(QStringLiteral("Could not read OBS's WebSocket settings: %1").arg(configError));
    } else if (!obsConfig->serverEnabled) {
        settings.notes.append(QStringLiteral(
            "OBS's settings say the WebSocket server is off. Turn it on in OBS: Tools > WebSocket Server "
            "Settings > Enable WebSocket server."));
    }

    int port = kDefaultPort;
    if (options.port > 0) {
        port = options.port;
        settings.notes.append(QStringLiteral("Port %1 from --port.").arg(port));
    } else if (obsConfig) {
        port = obsConfig->serverPort;
        settings.notes.append(QStringLiteral("Port %1 from OBS's settings.").arg(port));
    } else {
        settings.notes.append(QStringLiteral("Port %1, obs-websocket's default.").arg(port));
    }

    if (!options.environmentPassword.isEmpty()) {
        settings.password = options.environmentPassword;
        settings.notes.append(QStringLiteral("Password from OBS_WEBSOCKET_PASSWORD."));
    } else if (obsConfig && obsConfig->authenticationRequired) {
        settings.password = obsConfig->serverPassword;
        settings.notes.append(QStringLiteral("Password from OBS's settings."));
    } else if (obsConfig) {
        settings.notes.append(QStringLiteral("OBS's settings say no password is needed."));
    } else {
        settings.notes.append(QStringLiteral("No password: set OBS_WEBSOCKET_PASSWORD if OBS asks for one."));
    }

    settings.url.setScheme(QStringLiteral("ws"));
    settings.url.setHost(options.host);
    settings.url.setPort(port);
    return settings;
}
