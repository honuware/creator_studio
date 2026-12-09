#pragma once

#include <QString>
#include <QStringList>

#include <optional>

enum class ProbeMode {
    List,   // read-only: versions, canvas, scenes, inputs, output state
    Run,    // the Phase 0.1 probe: build two layouts, switch, record, chapter, clean up
    Watch,  // print every event, with the record timecode while recording
};

struct ProbeOptions {
    ProbeMode mode = ProbeMode::List;
    QString host = QStringLiteral("127.0.0.1");
    // 0 means "the port in OBS's settings, else 4455".
    int port = 0;
    // From OBS_WEBSOCKET_PASSWORD. Empty means "the password in OBS's settings".
    // There is deliberately no --password option: a command line ends up in
    // shell history and process listings.
    QString environmentPassword;
    // Overrides the location of obs-websocket's config.json.
    QString obsConfigPath;
    bool verbose = false;

    // Run mode.
    int recordMilliseconds = 8000;
    int switchCount = 6;
    int switchGapMilliseconds = 600;
    int chapterDelayMilliseconds = 1000;
    int samplingIntervalMilliseconds = 250;
    int eventTimeoutMilliseconds = 10000;
    // Leave the profile's recording format alone instead of switching it to
    // Hybrid MP4 for the run (chapter markers need Hybrid MP4).
    bool keepRecordFormat = false;

    // Watch mode. 0 means "until interrupted".
    int watchMilliseconds = 0;
};

struct ParsedCommandLine {
    std::optional<ProbeOptions> options;
    bool helpRequested = false;
    QString helpText;
    QString error;
};

// arguments includes the program name, as QCoreApplication::arguments() does.
ParsedCommandLine parseProbeCommandLine(const QStringList& arguments, const QString& environmentPassword);
