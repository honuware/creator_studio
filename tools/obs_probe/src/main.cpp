#include <QCoreApplication>
#include <QTextStream>

#include "connection_settings.h"
#include "obs_probe_runner.h"
#include "obs_websocket_client.h"
#include "obs_websocket_config.h"
#include "probe_command_line.h"

// obs_probe: Phase 0.1 of the Video Streaming Platform plan. See README.md.
//
// Exit codes: 0 everything worked, 1 a probe step or an undo failed, 2 the
// command line was wrong or OBS could not be reached.
int main(int argc, char* argv[]) {
    QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("obs_probe"));

    QTextStream output(stdout);
    QTextStream errors(stderr);

    const ParsedCommandLine parsed =
        parseProbeCommandLine(application.arguments(), qEnvironmentVariable("OBS_WEBSOCKET_PASSWORD"));
    if (parsed.helpRequested) {
        output << parsed.helpText << Qt::endl;
        return 0;
    }
    if (!parsed.options) {
        errors << "obs_probe: " << parsed.error << Qt::endl << Qt::endl << parsed.helpText << Qt::endl;
        return 2;
    }
    const ProbeOptions& options = *parsed.options;

    const QString configPath =
        options.obsConfigPath.isEmpty() ? obsWebSocketConfigPath(defaultObsConfigDirectory()) : options.obsConfigPath;
    QString configError;
    const std::optional<ObsWebSocketConfig> obsConfig = loadObsWebSocketConfig(configPath, &configError);
    const ConnectionSettings connection = resolveConnectionSettings(options, obsConfig, configError);
    for (const QString& note : connection.notes) {
        output << note << Qt::endl;
    }
    output << "Connecting to " << connection.url.toString() << " ..." << Qt::endl;

    ObsWebSocketClient client;
    ObsProbeRunner runner(client, options, output);
    bool exiting = false;
    const auto exitWith = [&application, &exiting](int exitCode) {
        if (!exiting) {
            exiting = true;
            application.exit(exitCode);
        }
    };

    QObject::connect(&client, &ObsWebSocketClient::identified, &runner, &ObsProbeRunner::start);
    QObject::connect(&client, &ObsWebSocketClient::sessionEnded, &application,
                     [&runner, &errors, &exitWith](const QString& reason) {
                         // Once the runner has started it owns failures; before that, nothing will.
                         if (!runner.isStarted()) {
                             errors << "obs_probe: " << reason << Qt::endl;
                             exitWith(2);
                         }
                     });
    QObject::connect(&runner, &ObsProbeRunner::finished, &application, [&client, &exitWith](int exitCode) {
        client.close();
        exitWith(exitCode);
    });

    client.open(connection.url, connection.password,
                ObsWebSocket::EventSubscription::kAll);
    return application.exec();
}
