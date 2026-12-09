#include "obs_websocket_config.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QStandardPaths>

namespace {

void setError(QString* errorMessage, const QString& message) {
    if (errorMessage) {
        *errorMessage = message;
    }
}

}  // namespace

QString obsWebSocketConfigPath(const QString& obsConfigDirectory) {
    return QDir(obsConfigDirectory).filePath(QStringLiteral("plugin_config/obs-websocket/config.json"));
}

QString defaultObsConfigDirectory() {
#if defined(Q_OS_WIN)
    // Roaming AppData, which QStandardPaths only offers per application.
    const QString base = QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA"));
#elif defined(Q_OS_MACOS)
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
#else
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
#endif
    return QDir(base).filePath(QStringLiteral("obs-studio"));
}

std::optional<ObsWebSocketConfig> parseObsWebSocketConfig(const QByteArray& json, QString* errorMessage) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        setError(errorMessage, QStringLiteral("not JSON (%1)").arg(parseError.errorString()));
        return std::nullopt;
    }
    if (!document.isObject()) {
        setError(errorMessage, QStringLiteral("not a JSON object"));
        return std::nullopt;
    }

    const QJsonObject root = document.object();
    ObsWebSocketConfig config;
    config.serverEnabled = root.value(QStringLiteral("server_enabled")).toBool(config.serverEnabled);
    config.authenticationRequired =
        root.value(QStringLiteral("auth_required")).toBool(config.authenticationRequired);
    config.serverPassword = root.value(QStringLiteral("server_password")).toString();
    config.serverPort = root.value(QStringLiteral("server_port")).toInt(config.serverPort);
    if (config.serverPort < 1 || config.serverPort > 65535) {
        setError(errorMessage, QStringLiteral("server_port %1 is not a TCP port").arg(config.serverPort));
        return std::nullopt;
    }
    return config;
}

std::optional<ObsWebSocketConfig> loadObsWebSocketConfig(const QString& path, QString* errorMessage) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(errorMessage, QStringLiteral("cannot read %1 (%2)").arg(QDir::toNativeSeparators(path), file.errorString()));
        return std::nullopt;
    }

    QString parseError;
    std::optional<ObsWebSocketConfig> config = parseObsWebSocketConfig(file.readAll(), &parseError);
    if (!config) {
        setError(errorMessage, QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(path), parseError));
    }
    return config;
}
