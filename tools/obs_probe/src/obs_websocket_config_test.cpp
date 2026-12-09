#include "obs_websocket_config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <gtest/gtest.h>

namespace {

// The shape OBS 33 writes (keys checked on a real install, values made up).
constexpr char kSavedConfig[] =
    R"({"alerts_enabled":false,"auth_required":true,"first_load":false,)"
    R"("server_enabled":true,"server_password":"abcdEFGH12345678","server_port":4466})";

}  // namespace

TEST(ObsWebSocketConfigTest, ParsesTheFileOBSWrites) {
    const std::optional<ObsWebSocketConfig> config = parseObsWebSocketConfig(QByteArray(kSavedConfig));
    ASSERT_TRUE(config.has_value());
    EXPECT_TRUE(config->serverEnabled);
    EXPECT_TRUE(config->authenticationRequired);
    EXPECT_EQ(config->serverPort, 4466);
    EXPECT_EQ(config->serverPassword.toStdString(), "abcdEFGH12345678");
}

TEST(ObsWebSocketConfigTest, MissingKeysKeepTheirDefaults) {
    const std::optional<ObsWebSocketConfig> config = parseObsWebSocketConfig(QByteArray("{}"));
    ASSERT_TRUE(config.has_value());
    EXPECT_FALSE(config->serverEnabled);
    EXPECT_TRUE(config->authenticationRequired);
    EXPECT_EQ(config->serverPort, 4455);
    EXPECT_TRUE(config->serverPassword.isEmpty());
}

TEST(ObsWebSocketConfigTest, RejectsWhatIsNotAConfigObject) {
    QString errorMessage;
    EXPECT_FALSE(parseObsWebSocketConfig(QByteArray("{"), &errorMessage).has_value());
    EXPECT_EQ(errorMessage.left(8).toStdString(), "not JSON");

    EXPECT_FALSE(parseObsWebSocketConfig(QByteArray("[]"), &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "not a JSON object");

    EXPECT_FALSE(parseObsWebSocketConfig(QByteArray(R"({"server_port":70000})"), &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "server_port 70000 is not a TCP port");
}

TEST(ObsWebSocketConfigTest, ConfigPathIsInsideThePluginConfigFolder) {
    EXPECT_EQ(obsWebSocketConfigPath(QStringLiteral("C:/Users/someone/AppData/Roaming/obs-studio")).toStdString(),
              "C:/Users/someone/AppData/Roaming/obs-studio/plugin_config/obs-websocket/config.json");
}

TEST(ObsWebSocketConfigTest, DefaultDirectoryIsNamedObsStudio) {
    EXPECT_TRUE(defaultObsConfigDirectory().endsWith(QStringLiteral("/obs-studio")))
        << defaultObsConfigDirectory().toStdString();
}

TEST(ObsWebSocketConfigTest, LoadsFromDisk) {
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const QString path = obsWebSocketConfigPath(directory.path());
    ASSERT_TRUE(QDir().mkpath(QFileInfo(path).absolutePath()));
    {
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(kSavedConfig);
    }

    const std::optional<ObsWebSocketConfig> config = loadObsWebSocketConfig(path);
    ASSERT_TRUE(config.has_value());
    EXPECT_EQ(config->serverPort, 4466);
}

TEST(ObsWebSocketConfigTest, LoadNamesTheFileWhenItFails) {
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const QString missingPath = directory.filePath(QStringLiteral("config.json"));

    QString errorMessage;
    EXPECT_FALSE(loadObsWebSocketConfig(missingPath, &errorMessage).has_value());
    EXPECT_TRUE(errorMessage.startsWith(QStringLiteral("cannot read ")));
    EXPECT_TRUE(errorMessage.contains(QStringLiteral("config.json")));

    {
        QFile file(missingPath);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write("[]");
    }
    EXPECT_FALSE(loadObsWebSocketConfig(missingPath, &errorMessage).has_value());
    EXPECT_TRUE(errorMessage.endsWith(QStringLiteral(": not a JSON object"))) << errorMessage.toStdString();
}
