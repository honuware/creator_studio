#include "connection_settings.h"

#include <gtest/gtest.h>

namespace {

ObsWebSocketConfig savedConfig() {
    ObsWebSocketConfig config;
    config.serverEnabled = true;
    config.serverPort = 4466;
    config.authenticationRequired = true;
    config.serverPassword = QStringLiteral("saved-password");
    return config;
}

bool notesMention(const ConnectionSettings& settings, const QString& text) {
    for (const QString& note : settings.notes) {
        if (note.contains(text)) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST(ConnectionSettingsTest, UsesOBSsSavedPortAndPassword) {
    const ConnectionSettings settings = resolveConnectionSettings(ProbeOptions(), savedConfig(), QString());
    EXPECT_EQ(settings.url.toString().toStdString(), "ws://127.0.0.1:4466");
    EXPECT_EQ(settings.password.toStdString(), "saved-password");
    EXPECT_TRUE(notesMention(settings, QStringLiteral("Password from OBS's settings.")));
}

TEST(ConnectionSettingsTest, CommandLineAndEnvironmentWin) {
    ProbeOptions options;
    options.host = QStringLiteral("studio-pc");
    options.port = 4460;
    options.environmentPassword = QStringLiteral("env-password");

    const ConnectionSettings settings = resolveConnectionSettings(options, savedConfig(), QString());
    EXPECT_EQ(settings.url.toString().toStdString(), "ws://studio-pc:4460");
    EXPECT_EQ(settings.password.toStdString(), "env-password");
    EXPECT_TRUE(notesMention(settings, QStringLiteral("from --port")));
    EXPECT_TRUE(notesMention(settings, QStringLiteral("OBS_WEBSOCKET_PASSWORD")));
}

TEST(ConnectionSettingsTest, NoPasswordWhenOBSDoesNotAskForOne) {
    ObsWebSocketConfig config = savedConfig();
    config.authenticationRequired = false;

    const ConnectionSettings settings = resolveConnectionSettings(ProbeOptions(), config, QString());
    EXPECT_TRUE(settings.password.isEmpty());
    EXPECT_TRUE(notesMention(settings, QStringLiteral("no password is needed")));
}

TEST(ConnectionSettingsTest, FallsBackToDefaultsWithoutOBSsSettings) {
    const ConnectionSettings settings =
        resolveConnectionSettings(ProbeOptions(), std::nullopt, QStringLiteral("cannot read config.json"));
    EXPECT_EQ(settings.url.toString().toStdString(), "ws://127.0.0.1:4455");
    EXPECT_TRUE(settings.password.isEmpty());
    EXPECT_TRUE(notesMention(settings, QStringLiteral("cannot read config.json")));
}

TEST(ConnectionSettingsTest, WarnsWhenTheServerIsTurnedOff) {
    ObsWebSocketConfig config = savedConfig();
    config.serverEnabled = false;

    const ConnectionSettings settings = resolveConnectionSettings(ProbeOptions(), config, QString());
    EXPECT_TRUE(notesMention(settings, QStringLiteral("Enable WebSocket server")));
}

TEST(ConnectionSettingsTest, NotesNeverContainThePassword) {
    ProbeOptions withEnvironment;
    withEnvironment.environmentPassword = QStringLiteral("env-password");

    for (const ConnectionSettings& settings :
         {resolveConnectionSettings(ProbeOptions(), savedConfig(), QString()),
          resolveConnectionSettings(withEnvironment, savedConfig(), QString())}) {
        EXPECT_FALSE(notesMention(settings, QStringLiteral("saved-password")));
        EXPECT_FALSE(notesMention(settings, QStringLiteral("env-password")));
    }
}
