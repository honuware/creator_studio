#include "probe_command_line.h"

#include <QCommandLineOption>
#include <QCommandLineParser>

namespace {

constexpr char kDescription[] =
    "Drives OBS Studio over obs-websocket 5 and reports how it behaves\n"
    "(Video Streaming Platform plan, Phase 0.1).\n"
    "\n"
    "Modes:\n"
    "  list   read-only: versions, canvas, scenes, inputs, output state (default)\n"
    "  run    build two layouts, switch between them while recording Hybrid MP4,\n"
    "         add chapter markers, then put everything back and print findings\n"
    "  watch  print every event, with the record timecode while recording\n"
    "\n"
    "The port and password come from OBS's own settings file unless --port or\n"
    "the OBS_WEBSOCKET_PASSWORD environment variable says otherwise.";

// A whole number within [minimum, maximum], or nullopt.
std::optional<int> boundedNumber(const QString& text, int minimum, int maximum) {
    bool ok = false;
    const int value = text.toInt(&ok);
    if (!ok || value < minimum || value > maximum) {
        return std::nullopt;
    }
    return value;
}

}  // namespace

ParsedCommandLine parseProbeCommandLine(const QStringList& arguments, const QString& environmentPassword) {
    QCommandLineParser parser;
    parser.setApplicationDescription(QString::fromLatin1(kDescription));
    const QCommandLineOption helpOption = parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("mode"), QStringLiteral("list, run or watch."), QStringLiteral("[mode]"));

    const QCommandLineOption hostOption(QStringLiteral("host"), QStringLiteral("OBS host (default 127.0.0.1)."),
                                        QStringLiteral("host"));
    const QCommandLineOption portOption(QStringLiteral("port"),
                                        QStringLiteral("obs-websocket port (default: OBS's setting, else 4455)."),
                                        QStringLiteral("port"));
    const QCommandLineOption configOption(QStringLiteral("obs-config"),
                                          QStringLiteral("Path to obs-websocket's config.json (portable OBS)."),
                                          QStringLiteral("path"));
    const QCommandLineOption recordOption(QStringLiteral("record-seconds"),
                                          QStringLiteral("run: how long to record, 3-600 (default 8)."),
                                          QStringLiteral("seconds"));
    const QCommandLineOption switchesOption(QStringLiteral("switches"),
                                            QStringLiteral("run: timed scene switches while recording, 0-50 (default 6)."),
                                            QStringLiteral("count"));
    const QCommandLineOption keepFormatOption(
        QStringLiteral("keep-record-format"),
        QStringLiteral("run: do not switch the recording format to Hybrid MP4 for the run."));
    const QCommandLineOption secondsOption(QStringLiteral("seconds"),
                                           QStringLiteral("watch: stop after this many seconds (default: never)."),
                                           QStringLiteral("seconds"));
    const QCommandLineOption verboseOption(QStringLiteral("verbose"),
                                           QStringLiteral("Print every request, response and timecode sample."));
    parser.addOptions({hostOption, portOption, configOption, recordOption, switchesOption, keepFormatOption,
                       secondsOption, verboseOption});

    ParsedCommandLine result;
    result.helpText = parser.helpText();
    if (!parser.parse(arguments)) {
        result.error = parser.errorText();
        return result;
    }
    if (parser.isSet(helpOption)) {
        result.helpRequested = true;
        return result;
    }

    ProbeOptions options;
    options.environmentPassword = environmentPassword;

    const QStringList positional = parser.positionalArguments();
    if (positional.size() > 1) {
        result.error = QStringLiteral("give one mode, not %1").arg(positional.size());
        return result;
    }
    const QString mode = positional.isEmpty() ? QStringLiteral("list") : positional.first();
    if (mode == QLatin1String("list")) {
        options.mode = ProbeMode::List;
    } else if (mode == QLatin1String("run")) {
        options.mode = ProbeMode::Run;
    } else if (mode == QLatin1String("watch")) {
        options.mode = ProbeMode::Watch;
    } else {
        result.error = QStringLiteral("unknown mode \"%1\" (use list, run or watch)").arg(mode);
        return result;
    }

    if (parser.isSet(hostOption)) {
        options.host = parser.value(hostOption);
        if (options.host.isEmpty()) {
            result.error = QStringLiteral("--host is empty");
            return result;
        }
    }
    if (parser.isSet(portOption)) {
        const std::optional<int> port = boundedNumber(parser.value(portOption), 1, 65535);
        if (!port) {
            result.error = QStringLiteral("--port must be 1-65535");
            return result;
        }
        options.port = *port;
    }
    if (parser.isSet(configOption)) {
        options.obsConfigPath = parser.value(configOption);
    }
    if (parser.isSet(recordOption)) {
        const std::optional<int> seconds = boundedNumber(parser.value(recordOption), 3, 600);
        if (!seconds) {
            result.error = QStringLiteral("--record-seconds must be 3-600");
            return result;
        }
        options.recordMilliseconds = *seconds * 1000;
    }
    if (parser.isSet(switchesOption)) {
        const std::optional<int> count = boundedNumber(parser.value(switchesOption), 0, 50);
        if (!count) {
            result.error = QStringLiteral("--switches must be 0-50");
            return result;
        }
        options.switchCount = *count;
    }
    if (parser.isSet(secondsOption)) {
        const std::optional<int> seconds = boundedNumber(parser.value(secondsOption), 1, 24 * 60 * 60);
        if (!seconds) {
            result.error = QStringLiteral("--seconds must be 1-86400");
            return result;
        }
        options.watchMilliseconds = *seconds * 1000;
    }
    options.keepRecordFormat = parser.isSet(keepFormatOption);
    options.verbose = parser.isSet(verboseOption);

    result.options = options;
    return result;
}
