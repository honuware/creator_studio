#include "obs_probe_runner.h"

#include <QRegularExpression>
#include <QTextStream>
#include <gtest/gtest.h>

#include <optional>

#include "fake_obs_server.h"
#include "test_wait.h"

using namespace ObsWebSocket;

namespace {

// A probe connected to a fake OBS, printing into text.
struct ProbeSession {
    ObsWebSocketClient client;
    QString text;
    QTextStream output{&text};
    ObsProbeRunner runner;
    std::optional<int> exitCode;

    ProbeSession(FakeObsServer& server, const ProbeOptions& options) : runner(client, options, output) {
        QObject::connect(&client, &ObsWebSocketClient::identified, &runner, &ObsProbeRunner::start);
        QObject::connect(&runner, &ObsProbeRunner::finished, [this](int code) { exitCode = code; });
        client.open(server.url(), QString(), EventSubscription::kAll);
    }

    bool waitUntilFinished(int timeoutMs = 10000) {
        const bool finished = waitForCondition([this]() { return exitCode.has_value(); }, timeoutMs);
        output.flush();
        return finished;
    }

    bool printed(const QString& fragment) const { return text.contains(fragment); }
};

// Short timings: the real defaults record for 8 seconds.
ProbeOptions fastRunOptions() {
    ProbeOptions options;
    options.mode = ProbeMode::Run;
    options.recordMilliseconds = 400;
    options.switchCount = 2;
    options.switchGapMilliseconds = 20;
    options.chapterDelayMilliseconds = 50;
    options.samplingIntervalMilliseconds = 30;
    options.eventTimeoutMilliseconds = 2000;
    return options;
}

// A small studio: two scenes, a webcam, a microphone, mkv recording.
void seedStudio(FakeObsServer& server) {
    server.addScene(QStringLiteral("Scene"));
    server.addScene(QStringLiteral("Camera"));
    server.addInput(QStringLiteral("Webcam"), QStringLiteral("dshow_input"), QStringLiteral("Camera"));
    server.addInput(QStringLiteral("Mic/Aux"), QStringLiteral("wasapi_input_capture"));
    server.setProgramScene(QStringLiteral("Scene"));
}

bool anyRequestStartsWith(const FakeObsServer& server, const QStringList& prefixes) {
    for (const QString& requestType : server.receivedRequestTypes()) {
        for (const QString& prefix : prefixes) {
            if (requestType.startsWith(prefix)) {
                return true;
            }
        }
    }
    return false;
}

// What every run, finished or failed, must leave behind.
void expectStudioUntouched(const FakeObsServer& server) {
    EXPECT_EQ(server.sceneNames(), (QStringList{QStringLiteral("Scene"), QStringLiteral("Camera")}));
    EXPECT_EQ(server.inputNames(), (QStringList{QStringLiteral("Mic/Aux"), QStringLiteral("Webcam")}));
    EXPECT_EQ(server.sceneItemSources(QStringLiteral("Camera")), QStringList{QStringLiteral("Webcam")});
    EXPECT_EQ(server.profileParameter(QStringLiteral("SimpleOutput"), QStringLiteral("RecFormat2")).toStdString(), "mkv");
    EXPECT_FALSE(server.isRecording());
}

}  // namespace

TEST(ObsProbeRunnerTest, ListReportsTheStudioAndChangesNothing) {
    FakeObsServer server;
    seedStudio(server);
    ASSERT_TRUE(server.start());
    ProbeOptions options;
    options.mode = ProbeMode::List;

    ProbeSession probe(server, options);
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 0);
    EXPECT_TRUE(probe.printed(QStringLiteral("OBS 33.0.0, obs-websocket 5.7.0, RPC 1"))) << probe.text.toStdString();
    EXPECT_TRUE(probe.printed(QStringLiteral("CreateRecordChapter is available")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Canvas 1920x1080, output 1280x720, 30.00 fps")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Transition: Fade (300 ms)")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Scenes (2); program scene is \"Scene\":")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Webcam (dshow_input)")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Streaming: no. Recording: no.")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Recording format: mkv (chapter markers need hybrid_mp4)")));
    EXPECT_FALSE(probe.printed(QStringLiteral("Findings")));
    EXPECT_FALSE(anyRequestStartsWith(server, {QStringLiteral("Create"), QStringLiteral("Set"), QStringLiteral("Remove"),
                                               QStringLiteral("Start"), QStringLiteral("Stop")}));
    expectStudioUntouched(server);
}

TEST(ObsProbeRunnerTest, ListShowsScenesTopFirstAsTheUIDoes) {
    FakeObsServer server;
    seedStudio(server);
    ASSERT_TRUE(server.start());
    ProbeOptions options;
    options.mode = ProbeMode::List;

    ProbeSession probe(server, options);
    ASSERT_TRUE(probe.waitUntilFinished());

    // The fake numbers scenes from the bottom like OBS: "Camera" has the higher index.
    EXPECT_LT(probe.text.indexOf(QStringLiteral("\n  Camera\n")), probe.text.indexOf(QStringLiteral("\n  Scene\n")))
        << probe.text.toStdString();
}

TEST(ObsProbeRunnerTest, RunMeasuresEverythingAndLeavesOBSAsItFoundIt) {
    FakeObsServer server;
    seedStudio(server);
    ASSERT_TRUE(server.start());

    ProbeSession probe(server, fastRunOptions());
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 0) << probe.text.toStdString();
    expectStudioUntouched(server);
    EXPECT_EQ(server.programScene().toStdString(), "Scene");
    EXPECT_EQ(server.chapterNames(), (QStringList{QStringLiteral("Probe: picture-in-picture layout"),
                                                  QStringLiteral("Probe: after the scene switches")}));
    EXPECT_TRUE(server.lastRecordingPath().endsWith(QStringLiteral(".mp4")));

    EXPECT_TRUE(probe.printed(QStringLiteral("Recording format switched from mkv to hybrid_mp4 for this run.")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Recording format set back to mkv")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Program scene switched back to \"Scene\"")));
    // The first switch into the probe's layout plus the two timed ones.
    EXPECT_TRUE(probe.printed(QStringLiteral("Scene switch     with transition Fade (300 ms), from sending")))
        << probe.text.toStdString();
    EXPECT_TRUE(probe.printed(QStringLiteral("the response: n=3,")));
    EXPECT_TRUE(probe.printed(QStringLiteral("SceneTransitionStarted: n=3,")));
    EXPECT_TRUE(probe.printed(QStringLiteral("CurrentProgramSceneChanged: n=3,")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Chapter markers  2 of 2 created (recording format hybrid_mp4)")));
    EXPECT_TRUE(probe.printed(QStringLiteral("\"Probe: picture-in-picture layout\" requested at 00:00:00.")));
    EXPECT_TRUE(probe.printed(QStringLiteral("\"Probe: after the scene switches\" requested at 00:00:00.")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Compare: ffprobe -v error -show_chapters \"C:/fake/recording 1.mp4\"")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Record clock     [rec] stamps are wall time since RecordStateChanged STARTED.")));
    // 400 ms of recording is too short to see the settled lag.
    EXPECT_TRUE(probe.printed(QStringLiteral("none after the first second; record longer.")));
    // Bounds, not OBS's width/height, which ignore them.
    EXPECT_TRUE(probe.printed(QStringLiteral(
        "PIP placement    asked for x=1363 y=767 bounds 480x270 OBS_BOUNDS_SCALE_INNER; "
        "OBS has x=1363 y=767 bounds 480x270 OBS_BOUNDS_SCALE_INNER")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Recording file   C:/fake/recording 1.mp4")));
    EXPECT_TRUE(probe.printed(QStringLiteral("[rec --:--:--.---]"))) << "events before recording have no timecode";
    EXPECT_TRUE(probe.printed(QStringLiteral("[rec 00:00:00."))) << "events while recording do";
}

TEST(ObsProbeRunnerTest, RunWorksWhenEventsArriveBeforeResponses) {
    FakeObsServer server;
    seedStudio(server);
    server.setEventsBeforeResponses(true);
    ASSERT_TRUE(server.start());

    ProbeSession probe(server, fastRunOptions());
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 0) << probe.text.toStdString();
    expectStudioUntouched(server);
    EXPECT_EQ(server.programScene().toStdString(), "Scene");
    EXPECT_EQ(server.chapterNames().size(), 2);
    EXPECT_TRUE(probe.printed(QStringLiteral("Recording file   C:/fake/recording 1.mp4"))) << probe.text.toStdString();
}

TEST(ObsProbeRunnerTest, RunBuildsTwoLayoutsFromOneCameraInput) {
    FakeObsServer server;
    seedStudio(server);
    ASSERT_TRUE(server.start());
    ProbeOptions options = fastRunOptions();
    options.recordMilliseconds = 1500;

    ProbeSession probe(server, options);
    ASSERT_TRUE(waitForCondition([&]() { return server.isRecording(); }));

    const QString pictureInPicture = QString::fromLatin1(ProbeNames::kPictureInPictureScene);
    const QString fullScreen = QString::fromLatin1(ProbeNames::kFullScreenScene);
    const QString camera = QString::fromLatin1(ProbeNames::kCameraStandInInput);
    EXPECT_EQ(server.sceneItemSources(pictureInPicture),
              (QStringList{QString::fromLatin1(ProbeNames::kBackgroundInput), camera}));
    EXPECT_EQ(server.sceneItemSources(fullScreen), QStringList{camera});

    const QJsonObject inset = server.sceneItemTransform(pictureInPicture, camera);
    EXPECT_EQ(inset.value(QStringLiteral("boundsWidth")).toDouble(), 480.0);
    EXPECT_EQ(inset.value(QStringLiteral("boundsHeight")).toDouble(), 270.0);
    const QJsonObject full = server.sceneItemTransform(fullScreen, camera);
    EXPECT_EQ(full.value(QStringLiteral("boundsWidth")).toDouble(), 1920.0);
    EXPECT_EQ(full.value(QStringLiteral("boundsHeight")).toDouble(), 1080.0);

    ASSERT_TRUE(probe.waitUntilFinished());
    EXPECT_EQ(*probe.exitCode, 0);
    // 1.5 s of recording leaves samples after the first second.
    EXPECT_TRUE(probe.printed(QStringLiteral("OBS timecode     GetRecordStatus lags that clock by "))) << probe.text.toStdString();
}

TEST(ObsProbeRunnerTest, RunRefusesWhileOBSIsLive) {
    FakeObsServer server;
    seedStudio(server);
    server.setStreaming(true);
    ASSERT_TRUE(server.start());

    ProbeSession probe(server, fastRunOptions());
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 1);
    EXPECT_TRUE(probe.printed(QStringLiteral("OBS is streaming or recording")));
    EXPECT_FALSE(anyRequestStartsWith(server, {QStringLiteral("Create"), QStringLiteral("Set"), QStringLiteral("Remove"),
                                               QStringLiteral("Start"), QStringLiteral("Stop")}));
    EXPECT_EQ(server.programScene().toStdString(), "Scene");
}

TEST(ObsProbeRunnerTest, RunRemovesWhatAnInterruptedRunLeftBehind) {
    FakeObsServer server;
    seedStudio(server);
    server.addScene(QString::fromLatin1(ProbeNames::kPictureInPictureScene));
    server.addInput(QString::fromLatin1(ProbeNames::kBackgroundInput), QStringLiteral("color_source_v3"),
                    QString::fromLatin1(ProbeNames::kPictureInPictureScene));
    server.setProgramScene(QString::fromLatin1(ProbeNames::kPictureInPictureScene));
    ASSERT_TRUE(server.start());

    ProbeSession probe(server, fastRunOptions());
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 0) << probe.text.toStdString();
    EXPECT_TRUE(probe.printed(QStringLiteral("Removing \"obs_probe background\", left over from an earlier run")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Removing \"obs_probe pip layout\", left over from an earlier run")));
    expectStudioUntouched(server);
    // The leftover was on program, so the probe comes back to the top scene of
    // OBS's own (the fake lists "Camera" above "Scene", as OBS would).
    EXPECT_EQ(server.programScene().toStdString(), "Camera");
}

TEST(ObsProbeRunnerTest, FailureBeforeRecordingStillPutsEverythingBack) {
    FakeObsServer server;
    seedStudio(server);
    server.failRequests(QStringLiteral("CreateSceneItem"), RequestStatus::kResourceNotFound, QStringLiteral("Scripted failure."));
    ASSERT_TRUE(server.start());

    ProbeSession probe(server, fastRunOptions());
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 1);
    EXPECT_TRUE(probe.printed(QStringLiteral("FAILED: CreateSceneItem failed: code 600: Scripted failure.")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Putting OBS back:")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Run failed       CreateSceneItem failed")));
    expectStudioUntouched(server);
    EXPECT_EQ(server.programScene().toStdString(), "Scene");
}

TEST(ObsProbeRunnerTest, FailureWhileRecordingStopsTheRecordingAndReportsUndosThatFail) {
    FakeObsServer server;
    seedStudio(server);
    // The switch into the probe's layout works; the first timed switch, and the
    // switch back to "Scene" while putting OBS back, do not.
    server.failRequests(QStringLiteral("SetCurrentProgramScene"), 702, QStringLiteral("Scripted."), 1);
    ASSERT_TRUE(server.start());

    ProbeSession probe(server, fastRunOptions());
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 1);
    EXPECT_TRUE(probe.printed(QStringLiteral("FAILED: SetCurrentProgramScene failed: code 702: Scripted.")));
    EXPECT_TRUE(probe.printed(QStringLiteral("  Recording stopped\n"))) << probe.text.toStdString();
    EXPECT_TRUE(probe.printed(QStringLiteral("Program scene switched back to \"Scene\" FAILED: code 702: Scripted.")));
    EXPECT_TRUE(probe.printed(QStringLiteral("Some of OBS could not be put back.")));
    // Everything else was still undone.
    expectStudioUntouched(server);
}

TEST(ObsProbeRunnerTest, KeepRecordFormatLeavesTheProfileAloneAndReportsRefusedChapters) {
    FakeObsServer server;
    seedStudio(server);
    ASSERT_TRUE(server.start());
    ProbeOptions options = fastRunOptions();
    options.keepRecordFormat = true;

    ProbeSession probe(server, options);
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 0) << "a refused chapter is a finding, not a failure";
    EXPECT_FALSE(server.receivedRequestTypes().contains(QStringLiteral("SetProfileParameter")));
    EXPECT_TRUE(server.chapterNames().isEmpty());
    EXPECT_TRUE(probe.printed(QStringLiteral("Chapter markers  0 of 2 created (recording format mkv)")));
    EXPECT_TRUE(probe.printed(QStringLiteral("does not support chapter markers")));
    expectStudioUntouched(server);
}

TEST(ObsProbeRunnerTest, HybridMp4AlreadySetIsLeftAsIs) {
    FakeObsServer server;
    seedStudio(server);
    server.setProfileParameter(QStringLiteral("SimpleOutput"), QStringLiteral("RecFormat2"), QStringLiteral("hybrid_mp4"));
    ASSERT_TRUE(server.start());

    ProbeSession probe(server, fastRunOptions());
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 0);
    EXPECT_FALSE(server.receivedRequestTypes().contains(QStringLiteral("SetProfileParameter")));
    EXPECT_EQ(server.chapterNames().size(), 2);
}

TEST(ObsProbeRunnerTest, AdvancedOutputModeChangesTheAdvancedRecordingFormat) {
    FakeObsServer server;
    seedStudio(server);
    server.setProfileParameter(QStringLiteral("Output"), QStringLiteral("Mode"), QStringLiteral("Advanced"));
    server.setProfileParameter(QStringLiteral("AdvOut"), QStringLiteral("RecFormat2"), QStringLiteral("mov"));
    server.setProfileParameter(QStringLiteral("AdvOut"), QStringLiteral("RecType"), QStringLiteral("Standard"));
    ASSERT_TRUE(server.start());

    ProbeSession probe(server, fastRunOptions());
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 0) << probe.text.toStdString();
    EXPECT_EQ(server.chapterNames().size(), 2);
    EXPECT_EQ(server.profileParameter(QStringLiteral("AdvOut"), QStringLiteral("RecFormat2")).toStdString(), "mov");
    EXPECT_EQ(server.profileParameter(QStringLiteral("SimpleOutput"), QStringLiteral("RecFormat2")).toStdString(), "mkv");
    EXPECT_TRUE(probe.printed(QStringLiteral("Output mode: Advanced")));
}

TEST(ObsProbeRunnerTest, AdvancedCustomOutputIsFlagged) {
    FakeObsServer server;
    seedStudio(server);
    server.setProfileParameter(QStringLiteral("Output"), QStringLiteral("Mode"), QStringLiteral("Advanced"));
    server.setProfileParameter(QStringLiteral("AdvOut"), QStringLiteral("RecType"), QStringLiteral("FFmpeg"));
    ASSERT_TRUE(server.start());
    ProbeOptions options;
    options.mode = ProbeMode::List;

    ProbeSession probe(server, options);
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_TRUE(probe.printed(QStringLiteral("Recording type is FFmpeg; chapter markers need the Standard type")));
}

TEST(ObsProbeRunnerTest, OBSGoingAwayMidRunFailsTheRun) {
    FakeObsServer server;
    seedStudio(server);
    ASSERT_TRUE(server.start());
    ProbeOptions options = fastRunOptions();
    options.recordMilliseconds = 3000;

    ProbeSession probe(server, options);
    ASSERT_TRUE(waitForCondition([&]() { return server.isRecording(); }));
    server.closeSessions(1001, QStringLiteral("OBS is shutting down."));
    ASSERT_TRUE(probe.waitUntilFinished());

    EXPECT_EQ(*probe.exitCode, 1);
    EXPECT_TRUE(probe.printed(QStringLiteral("FAILED: the session with OBS ended:"))) << probe.text.toStdString();
}

TEST(ObsProbeRunnerTest, WatchPrintsEventsWithTheRecordTimecode) {
    FakeObsServer server;
    seedStudio(server);
    ASSERT_TRUE(server.start());
    ProbeOptions options;
    options.mode = ProbeMode::Watch;
    options.watchMilliseconds = 1500;
    options.samplingIntervalMilliseconds = 30;

    ProbeSession probe(server, options);
    ASSERT_TRUE(waitForCondition([&]() { return probe.printed(QStringLiteral("Watching events for 1 s.")); }));

    QJsonObject scene;
    scene.insert(QStringLiteral("sceneName"), QStringLiteral("Camera"));
    server.sendEvent(QStringLiteral("CurrentProgramSceneChanged"), EventSubscription::kScenes, scene);
    ASSERT_TRUE(waitForCondition([&]() { return probe.printed(QStringLiteral("CurrentProgramSceneChanged")); }));

    server.setRecording(true);
    QJsonObject started;
    started.insert(QStringLiteral("outputActive"), true);
    started.insert(QStringLiteral("outputState"), QStringLiteral("OBS_WEBSOCKET_OUTPUT_STARTED"));
    server.sendEvent(QStringLiteral("RecordStateChanged"), EventSubscription::kOutputs, started);
    pumpEventLoop(100);
    server.sendEvent(QStringLiteral("CurrentProgramSceneChanged"), EventSubscription::kScenes, scene);

    ASSERT_TRUE(probe.waitUntilFinished());
    EXPECT_EQ(*probe.exitCode, 0);
    EXPECT_TRUE(probe.printed(QStringLiteral("[rec --:--:--.---] CurrentProgramSceneChanged {\"sceneName\":\"Camera\"}")))
        << probe.text.toStdString();
    EXPECT_TRUE(probe.printed(QStringLiteral("] CurrentProgramSceneChanged {\"sceneName\":\"Camera\"}")));
    EXPECT_TRUE(probe.text.contains(QRegularExpression(QStringLiteral(
        R"(\[rec 00:00:00\.\d{3}\] CurrentProgramSceneChanged)"))))
        << probe.text.toStdString();
}

TEST(ObsProbeRunnerTest, WatchJoinsARecordingAlreadyUnderWay) {
    FakeObsServer server;
    seedStudio(server);
    server.setRecording(true);
    ASSERT_TRUE(server.start());
    ProbeOptions options;
    options.mode = ProbeMode::Watch;
    options.watchMilliseconds = 1000;
    options.samplingIntervalMilliseconds = 30;

    ProbeSession probe(server, options);
    ASSERT_TRUE(waitForCondition([&]() { return probe.printed(QStringLiteral("Watching events")); }));
    pumpEventLoop(100);
    server.sendEvent(QStringLiteral("StudioModeStateChanged"), EventSubscription::kUi);

    ASSERT_TRUE(probe.waitUntilFinished());
    EXPECT_TRUE(probe.text.contains(QRegularExpression(QStringLiteral(
        R"(\[rec 00:00:00\.\d{3}\] StudioModeStateChanged)"))))
        << probe.text.toStdString();
}
