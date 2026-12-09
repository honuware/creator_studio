#include "obs_probe_runner.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <memory>
#include <utility>

#include "duration_statistics.h"
#include "scene_layout.h"

using namespace ObsWebSocket;

namespace {

constexpr char kOutputStarted[] = "OBS_WEBSOCKET_OUTPUT_STARTED";
constexpr char kOutputStopped[] = "OBS_WEBSOCKET_OUTPUT_STOPPED";
constexpr char kHybridMp4[] = "hybrid_mp4";

// OBS colors are 0xAABBGGRR.
constexpr qint64 kBackgroundColor = 0xFF5A3A1E;   // dark blue
constexpr qint64 kCameraStandInColor = 0xFF1E8CF0;  // orange

constexpr int kMaximumJsonCharacters = 240;

QString name(const char* probeName) {
    return QString::fromLatin1(probeName);
}

bool isProbeName(const QString& candidate) {
    return candidate.startsWith(name(ProbeNames::kPrefix));
}

QJsonObject sceneNameField(const QString& sceneName) {
    QJsonObject data;
    data.insert(QStringLiteral("sceneName"), sceneName);
    return data;
}

QJsonObject profileParameterFields(const QString& category, const QString& parameter) {
    QJsonObject data;
    data.insert(QStringLiteral("parameterCategory"), category);
    data.insert(QStringLiteral("parameterName"), parameter);
    return data;
}

QJsonObject colorSourceSettings(qint64 color, int width, int height) {
    QJsonObject settings;
    settings.insert(QStringLiteral("color"), color);
    settings.insert(QStringLiteral("width"), width);
    settings.insert(QStringLiteral("height"), height);
    return settings;
}

QJsonObject transformRequest(const QString& sceneName, int sceneItemId, const QJsonObject& transform) {
    QJsonObject data = sceneNameField(sceneName);
    data.insert(QStringLiteral("sceneItemId"), sceneItemId);
    data.insert(QStringLiteral("sceneItemTransform"), transform);
    return data;
}

// Position and bounds. Not width/height: OBS reports those as source size times
// scale, which ignores the bounds (a bounded 480x270 PIP of a 1920x1080 source
// reads back as 1920x1080, though it renders at 480x270 -- seen 10/29/2026).
QString describePlacement(const QJsonObject& transform) {
    return QStringLiteral("x=%1 y=%2 bounds %3x%4 %5")
        .arg(transform.value(QStringLiteral("positionX")).toDouble())
        .arg(transform.value(QStringLiteral("positionY")).toDouble())
        .arg(transform.value(QStringLiteral("boundsWidth")).toDouble())
        .arg(transform.value(QStringLiteral("boundsHeight")).toDouble())
        .arg(transform.value(QStringLiteral("boundsType")).toString());
}

QString signedNumber(qint64 value) {
    return value > 0 ? QStringLiteral("+%1").arg(value) : QString::number(value);
}

}  // namespace

ObsProbeRunner::ObsProbeRunner(ObsWebSocketClient& client, const ProbeOptions& options, QTextStream& output,
                               QObject* parent)
    : QObject(parent), client_(client), options_(options), output_(output) {
    clock_.start();
    samplingTimer_.setInterval(options_.samplingIntervalMilliseconds);
    connect(&samplingTimer_, &QTimer::timeout, this, &ObsProbeRunner::sampleRecordTimecode);
    connect(&client_, &ObsWebSocketClient::eventReceived, this, &ObsProbeRunner::handleEvent);
    connect(&client_, &ObsWebSocketClient::sessionEnded, this, &ObsProbeRunner::handleSessionEnded);
}

void ObsProbeRunner::start() {
    if (phase_ != Phase::NotStarted) {
        return;
    }
    phase_ = Phase::Running;
    print(QStringLiteral("Connected to OBS (obs-websocket %1, RPC %2).")
              .arg(client_.hello().obsWebSocketVersion)
              .arg(client_.negotiatedRpcVersion()));

    switch (options_.mode) {
    case ProbeMode::List:
        planList();
        break;
    case ProbeMode::Run:
        planList();
        planRun();
        break;
    case ProbeMode::Watch:
        planWatch();
        break;
    }
    advance();
}

// --- Sequencing ---------------------------------------------------------------

void ObsProbeRunner::addStep(Step step) {
    steps_.append(std::move(step));
}

void ObsProbeRunner::addStepsNext(const QList<Step>& steps) {
    for (qsizetype index = steps.size() - 1; index >= 0; --index) {
        steps_.prepend(steps.at(index));
    }
}

void ObsProbeRunner::advance() {
    if (phase_ != Phase::Running) {
        return;
    }
    if (steps_.isEmpty()) {
        beginCleanup();
        return;
    }
    const Step step = steps_.takeFirst();
    step();
}

void ObsProbeRunner::advanceAfter(qint64 milliseconds) {
    QTimer::singleShot(static_cast<int>(std::max<qint64>(0, milliseconds)), this, [this]() { advance(); });
}

void ObsProbeRunner::fail(const QString& reason) {
    if (phase_ != Phase::Running) {
        return;
    }
    failureReason_ = reason;
    print(QStringLiteral("FAILED: %1").arg(reason));
    beginCleanup();
}

void ObsProbeRunner::beginCleanup() {
    phase_ = Phase::CleaningUp;
    steps_.clear();
    waiters_.clear();
    activeSwitch_.reset();
    setSampling(false);
    if (!cleanup_.isEmpty()) {
        print(QStringLiteral("Putting OBS back:"));
    }
    runNextCleanup();
}

void ObsProbeRunner::runNextCleanup() {
    if (phase_ != Phase::CleaningUp) {
        return;
    }
    if (cleanup_.isEmpty()) {
        finish();
        return;
    }
    const CleanupAction action = cleanup_.takeLast();
    client_.sendRequest(action.requestType, action.requestData, [this, action](const RequestResponse& response) {
        if (phase_ != Phase::CleaningUp) {
            return;
        }
        if (response.succeeded) {
            print(QStringLiteral("  %1").arg(action.description));
        } else if (action.toleratedCode != 0 && response.code == action.toleratedCode) {
            print(QStringLiteral("  %1 (already done)").arg(action.description));
        } else {
            cleanupFailed_ = true;
            print(QStringLiteral("  %1 FAILED: %2").arg(action.description, describeFailure(response)));
        }
        runNextCleanup();
    });
}

void ObsProbeRunner::finish() {
    phase_ = Phase::Finished;
    setSampling(false);
    if (options_.mode == ProbeMode::Run) {
        printFindings();
    }
    if (cleanupFailed_) {
        print(QStringLiteral(
            "Some of OBS could not be put back. Probe scenes and inputs are all named \"obs_probe ...\"; the next "
            "run removes any it finds."));
    }
    exitCode_ = (failureReason_.isEmpty() && !cleanupFailed_) ? 0 : 1;
    emit finished(exitCode_);
}

void ObsProbeRunner::pushCleanup(const CleanupAction& action) {
    cleanup_.append(action);
}

void ObsProbeRunner::dropCleanup(const QString& key) {
    cleanup_.removeIf([&key](const CleanupAction& action) { return action.key == key; });
}

// --- Talking to OBS -------------------------------------------------------------

void ObsProbeRunner::request(const QString& requestType, const QJsonObject& requestData, DataHandler onSuccess) {
    printVerbose(QStringLiteral("  -> %1 %2").arg(requestType, describeJson(requestData)));
    client_.sendRequest(requestType, requestData,
                        [this, requestType, onSuccess = std::move(onSuccess)](const RequestResponse& response) {
                            lastResponseArrivalMicroseconds_ = nowMicroseconds();
                            if (phase_ != Phase::Running) {
                                return;
                            }
                            printVerbose(QStringLiteral("  <- %1 %2 %3")
                                             .arg(requestType)
                                             .arg(response.code)
                                             .arg(describeJson(response.responseData)));
                            if (!response.succeeded) {
                                fail(QStringLiteral("%1 failed: %2").arg(requestType, describeFailure(response)));
                                return;
                            }
                            onSuccess(response.responseData);
                        });
}

void ObsProbeRunner::expectEvent(const QString& eventType, EventMatcher matches, DataHandler onEvent) {
    const int waiterId = ++nextWaiterId_;
    waiters_.append(EventWaiter{waiterId, eventType, std::move(matches), std::move(onEvent)});
    QTimer::singleShot(options_.eventTimeoutMilliseconds, this, [this, waiterId, eventType]() {
        const bool stillWaiting = std::any_of(waiters_.cbegin(), waiters_.cend(),
                                              [waiterId](const EventWaiter& waiter) { return waiter.id == waiterId; });
        if (stillWaiting) {
            fail(QStringLiteral("no %1 event within %2 ms").arg(eventType).arg(options_.eventTimeoutMilliseconds));
        }
    });
}

void ObsProbeRunner::handleEvent(const Event& event) {
    lastEventArrivalMicroseconds_ = nowMicroseconds();
    const qint64 now = nowMilliseconds();

    if (event.eventType == QLatin1String("RecordStateChanged")) {
        const QString state = event.eventData.value(QStringLiteral("outputState")).toString();
        if (state == QLatin1String(kOutputStarted)) {
            recordClock_.recordingStarted(now);
            setSampling(true);
        } else if (state == QLatin1String(kOutputStopped)) {
            recordClock_.recordingStopped();
            setSampling(false);
        }
    } else if (event.eventType == QLatin1String("SceneTransitionStarted") && activeSwitch_ &&
               activeSwitch_->transitionStartedMicroseconds < 0) {
        activeSwitch_->transitionStartedMicroseconds = lastEventArrivalMicroseconds_ - activeSwitch_->startedMicroseconds;
    }

    if (phase_ == Phase::NotStarted || phase_ == Phase::Finished) {
        return;
    }
    print(QStringLiteral("%1 %2 %3").arg(stamp(now), event.eventType, describeJson(event.eventData)));

    for (qsizetype index = 0; index < waiters_.size(); ++index) {
        const EventWaiter& waiter = waiters_.at(index);
        if (waiter.eventType == event.eventType && (!waiter.matches || waiter.matches(event.eventData))) {
            const EventWaiter matched = waiters_.takeAt(index);
            matched.onEvent(event.eventData);
            return;
        }
    }
}

void ObsProbeRunner::handleSessionEnded(const QString& reason) {
    if (phase_ == Phase::Running) {
        fail(QStringLiteral("the session with OBS ended: %1").arg(reason));
    }
}

void ObsProbeRunner::setSampling(bool sampling) {
    const bool wanted = sampling && phase_ != Phase::CleaningUp && phase_ != Phase::Finished;
    if (wanted && !samplingTimer_.isActive()) {
        samplingTimer_.start();
        sampleRecordTimecode();
    } else if (!wanted) {
        samplingTimer_.stop();
    }
}

void ObsProbeRunner::sampleRecordTimecode() {
    if (sampleInFlight_ || !recordClock_.isRecording()) {
        return;
    }
    sampleInFlight_ = true;
    const qint64 sentMicroseconds = nowMicroseconds();
    client_.sendRequest(QStringLiteral("GetRecordStatus"), QJsonObject(),
                        [this, sentMicroseconds](const RequestResponse& response) {
                            sampleInFlight_ = false;
                            if (!response.succeeded || !recordClock_.isRecording()) {
                                return;
                            }
                            const QJsonObject& data = response.responseData;
                            if (!data.value(QStringLiteral("outputActive")).toBool()) {
                                return;
                            }
                            // outputDuration and outputTimecode come from the same frame count; the number is
                            // easier to trust than the text.
                            std::optional<qint64> timecode;
                            if (data.value(QStringLiteral("outputDuration")).isDouble()) {
                                timecode = static_cast<qint64>(data.value(QStringLiteral("outputDuration")).toDouble());
                            } else {
                                timecode = parseRecordTimecode(data.value(QStringLiteral("outputTimecode")).toString());
                            }
                            if (!timecode) {
                                return;
                            }
                            const qint64 midpointMilliseconds = (sentMicroseconds + nowMicroseconds()) / 2000;
                            recordClock_.addSample(RecordTimecodeSample{midpointMilliseconds, *timecode});
                            printVerbose(QStringLiteral("%1 sample: OBS reports %2")
                                             .arg(stamp(midpointMilliseconds), formatRecordTimecode(*timecode)));
                        });
}

// --- List mode -------------------------------------------------------------------

void ObsProbeRunner::planList() {
    addStep([this]() {
        request(QStringLiteral("GetVersion"), QJsonObject(), [this](const QJsonObject& data) {
            obsVersion_ = data.value(QStringLiteral("obsVersion")).toString();
            webSocketVersion_ = data.value(QStringLiteral("obsWebSocketVersion")).toString();
            rpcVersion_ = data.value(QStringLiteral("rpcVersion")).toInt();
            const QJsonArray availableRequests = data.value(QStringLiteral("availableRequests")).toArray();
            hasRecordChapter_ = availableRequests.contains(QStringLiteral("CreateRecordChapter"));
            print(QStringLiteral("OBS %1, obs-websocket %2, RPC %3, %4")
                      .arg(obsVersion_, webSocketVersion_)
                      .arg(rpcVersion_)
                      .arg(data.value(QStringLiteral("platformDescription")).toString()));
            print(QStringLiteral("%1 request types; CreateRecordChapter %2.")
                      .arg(availableRequests.size())
                      .arg(hasRecordChapter_ ? QStringLiteral("is available") : QStringLiteral("is NOT available")));
            advance();
        });
    });

    addStep([this]() {
        request(QStringLiteral("GetVideoSettings"), QJsonObject(), [this](const QJsonObject& data) {
            canvasWidth_ = data.value(QStringLiteral("baseWidth")).toInt(canvasWidth_);
            canvasHeight_ = data.value(QStringLiteral("baseHeight")).toInt(canvasHeight_);
            const double denominator = std::max(1.0, data.value(QStringLiteral("fpsDenominator")).toDouble());
            print(QStringLiteral("Canvas %1x%2, output %3x%4, %5 fps")
                      .arg(canvasWidth_)
                      .arg(canvasHeight_)
                      .arg(data.value(QStringLiteral("outputWidth")).toInt())
                      .arg(data.value(QStringLiteral("outputHeight")).toInt())
                      .arg(data.value(QStringLiteral("fpsNumerator")).toDouble() / denominator, 0, 'f', 2));
            advance();
        });
    });

    addStep([this]() {
        request(QStringLiteral("GetCurrentSceneTransition"), QJsonObject(), [this](const QJsonObject& data) {
            const QJsonValue duration = data.value(QStringLiteral("transitionDuration"));
            transitionDescription_ =
                data.value(QStringLiteral("transitionName")).toString() +
                (duration.isDouble() ? QStringLiteral(" (%1 ms)").arg(duration.toInt()) : QString());
            print(QStringLiteral("Transition: %1").arg(transitionDescription_));
            advance();
        });
    });

    addStep([this]() {
        request(QStringLiteral("GetSceneList"), QJsonObject(), [this](const QJsonObject& data) {
            originalProgramScene_ = data.value(QStringLiteral("currentProgramSceneName")).toString();
            // OBS numbers scenes from the bottom of its list; show them top first, as the UI does.
            QList<QPair<int, QString>> indexed;
            for (const QJsonValue& scene : data.value(QStringLiteral("scenes")).toArray()) {
                const QJsonObject sceneObject = scene.toObject();
                indexed.append({sceneObject.value(QStringLiteral("sceneIndex")).toInt(),
                                sceneObject.value(QStringLiteral("sceneName")).toString()});
            }
            std::sort(indexed.begin(), indexed.end(),
                      [](const QPair<int, QString>& left, const QPair<int, QString>& right) {
                          return left.first > right.first;
                      });
            sceneNames_.clear();
            for (const QPair<int, QString>& scene : std::as_const(indexed)) {
                sceneNames_.append(scene.second);
            }
            print(QStringLiteral("Scenes (%1); program scene is \"%2\":").arg(sceneNames_.size()).arg(originalProgramScene_));
            for (const QString& sceneName : std::as_const(sceneNames_)) {
                print(QStringLiteral("  %1").arg(sceneName));
            }
            advance();
        });
    });

    addStep([this]() {
        request(QStringLiteral("GetInputList"), QJsonObject(), [this](const QJsonObject& data) {
            inputNames_.clear();
            const QJsonArray inputs = data.value(QStringLiteral("inputs")).toArray();
            print(QStringLiteral("Inputs (%1):").arg(inputs.size()));
            for (const QJsonValue& input : inputs) {
                const QJsonObject inputObject = input.toObject();
                const QString inputName = inputObject.value(QStringLiteral("inputName")).toString();
                inputNames_.append(inputName);
                print(QStringLiteral("  %1 (%2)").arg(inputName, inputObject.value(QStringLiteral("inputKind")).toString()));
            }
            advance();
        });
    });

    addStep([this]() {
        request(QStringLiteral("GetStreamStatus"), QJsonObject(), [this](const QJsonObject& data) {
            streaming_ = data.value(QStringLiteral("outputActive")).toBool();
            advance();
        });
    });

    addStep([this]() {
        request(QStringLiteral("GetRecordStatus"), QJsonObject(), [this](const QJsonObject& data) {
            recording_ = data.value(QStringLiteral("outputActive")).toBool();
            print(QStringLiteral("Streaming: %1. Recording: %2.")
                      .arg(streaming_ ? QStringLiteral("yes") : QStringLiteral("no"),
                           recording_ ? QStringLiteral("yes") : QStringLiteral("no")));
            advance();
        });
    });

    addStep([this]() {
        request(QStringLiteral("GetProfileParameter"),
                profileParameterFields(QStringLiteral("Output"), QStringLiteral("Mode")),
                [this](const QJsonObject& data) {
                    const QString mode = data.value(QStringLiteral("parameterValue")).toString();
                    recordFormatCategory_ = mode == QLatin1String("Advanced") ? QStringLiteral("AdvOut")
                                                                              : QStringLiteral("SimpleOutput");
                    print(QStringLiteral("Output mode: %1").arg(mode.isEmpty() ? QStringLiteral("Simple") : mode));
                    advance();
                });
    });

    addStep([this]() {
        request(QStringLiteral("GetProfileParameter"),
                profileParameterFields(recordFormatCategory_, QStringLiteral("RecFormat2")),
                [this](const QJsonObject& data) {
                    originalRecordFormat_ = data.value(QStringLiteral("parameterValue"));
                    activeRecordFormat_ = originalRecordFormat_.toString();
                    print(QStringLiteral("Recording format: %1%2")
                              .arg(activeRecordFormat_.isEmpty() ? QStringLiteral("(not set)") : activeRecordFormat_,
                                   activeRecordFormat_ == QLatin1String(kHybridMp4)
                                       ? QString()
                                       : QStringLiteral(" (chapter markers need hybrid_mp4)")));
                    advance();
                });
    });

    addStep([this]() {
        if (recordFormatCategory_ != QLatin1String("AdvOut")) {
            advance();
            return;
        }
        request(QStringLiteral("GetProfileParameter"),
                profileParameterFields(recordFormatCategory_, QStringLiteral("RecType")),
                [this](const QJsonObject& data) {
                    const QString recordingType = data.value(QStringLiteral("parameterValue")).toString();
                    if (!recordingType.isEmpty() && recordingType != QLatin1String("Standard")) {
                        print(QStringLiteral(
                                  "Recording type is %1; chapter markers need the Standard type (Settings > Output > "
                                  "Recording).")
                                  .arg(recordingType));
                    }
                    advance();
                });
    });
}

// --- Run mode ----------------------------------------------------------------------

void ObsProbeRunner::planRun() {
    const QString pictureInPictureScene = name(ProbeNames::kPictureInPictureScene);
    const QString fullScreenScene = name(ProbeNames::kFullScreenScene);
    const QString backgroundInput = name(ProbeNames::kBackgroundInput);
    const QString cameraStandIn = name(ProbeNames::kCameraStandInInput);

    addStep([this]() {
        if (streaming_ || recording_) {
            fail(QStringLiteral(
                "OBS is streaming or recording. The probe only changes an idle OBS; stop the output and run it again."));
            return;
        }
        print(QString());
        print(QStringLiteral("Running the probe. Everything it adds is named \"obs_probe ...\" and is removed at the end."));
        advance();
    });

    // Anything an interrupted run left behind. Inputs first: removing an input
    // also removes it from every scene.
    addStep([this]() {
        QList<Step> removals;
        for (const QString& inputName : std::as_const(inputNames_)) {
            if (!isProbeName(inputName)) {
                continue;
            }
            removals.append([this, inputName]() {
                print(QStringLiteral("Removing \"%1\", left over from an earlier run").arg(inputName));
                QJsonObject data;
                data.insert(QStringLiteral("inputName"), inputName);
                request(QStringLiteral("RemoveInput"), data, [this](const QJsonObject&) { advance(); });
            });
        }
        QStringList remainingScenes;
        for (const QString& sceneName : std::as_const(sceneNames_)) {
            if (!isProbeName(sceneName)) {
                remainingScenes.append(sceneName);
                continue;
            }
            removals.append([this, sceneName]() {
                print(QStringLiteral("Removing \"%1\", left over from an earlier run").arg(sceneName));
                request(QStringLiteral("RemoveScene"), sceneNameField(sceneName),
                        [this](const QJsonObject&) { advance(); });
            });
        }
        if (isProbeName(originalProgramScene_)) {
            if (remainingScenes.isEmpty()) {
                fail(QStringLiteral("OBS has no scene of its own to come back to; add one and run the probe again."));
                return;
            }
            originalProgramScene_ = remainingScenes.first();
        }
        addStepsNext(removals);
        advance();
    });

    addStep([this]() {
        if (options_.keepRecordFormat || activeRecordFormat_ == QLatin1String(kHybridMp4)) {
            advance();
            return;
        }
        QJsonObject data = profileParameterFields(recordFormatCategory_, QStringLiteral("RecFormat2"));
        data.insert(QStringLiteral("parameterValue"), QString::fromLatin1(kHybridMp4));
        request(QStringLiteral("SetProfileParameter"), data, [this](const QJsonObject&) {
            // null puts back "not set", which is what OBS reported.
            QJsonObject restore = profileParameterFields(recordFormatCategory_, QStringLiteral("RecFormat2"));
            restore.insert(QStringLiteral("parameterValue"), originalRecordFormat_);
            const QString originalText =
                originalRecordFormat_.isString() ? originalRecordFormat_.toString() : QStringLiteral("(not set)");
            pushCleanup(CleanupAction{QStringLiteral("record-format"),
                                      QStringLiteral("Recording format set back to %1").arg(originalText),
                                      QStringLiteral("SetProfileParameter"), restore, 0});
            print(QStringLiteral("Recording format switched from %1 to hybrid_mp4 for this run.").arg(originalText));
            activeRecordFormat_ = QString::fromLatin1(kHybridMp4);
            advance();
        });
    });

    addStep([this]() {
        request(QStringLiteral("GetInputKindList"), QJsonObject(), [this](const QJsonObject& data) {
            QStringList kinds;
            for (const QJsonValue& kind : data.value(QStringLiteral("inputKinds")).toArray()) {
                kinds.append(kind.toString());
            }
            colorSourceKind_ = chooseInputKind(kinds, QStringLiteral("color_source"));
            if (colorSourceKind_.isEmpty()) {
                fail(QStringLiteral("this OBS offers no color source"));
                return;
            }
            advance();
        });
    });

    addStep([this, pictureInPictureScene]() { createScene(pictureInPictureScene); });
    addStep([this, fullScreenScene]() { createScene(fullScreenScene); });

    // The picture-in-picture layout: a full-screen background with the camera
    // stand-in in the bottom-right corner.
    addStep([this, pictureInPictureScene, backgroundInput]() {
        QJsonObject data = sceneNameField(pictureInPictureScene);
        data.insert(QStringLiteral("inputName"), backgroundInput);
        data.insert(QStringLiteral("inputKind"), colorSourceKind_);
        data.insert(QStringLiteral("inputSettings"), colorSourceSettings(kBackgroundColor, canvasWidth_, canvasHeight_));
        data.insert(QStringLiteral("sceneItemEnabled"), true);
        request(QStringLiteral("CreateInput"), data, [this, pictureInPictureScene, backgroundInput](const QJsonObject& created) {
            QJsonObject remove;
            remove.insert(QStringLiteral("inputName"), backgroundInput);
            pushCleanup(CleanupAction{QStringLiteral("input-background"),
                                      QStringLiteral("Removed input \"%1\"").arg(backgroundInput),
                                      QStringLiteral("RemoveInput"), remove, 0});
            const int sceneItemId = created.value(QStringLiteral("sceneItemId")).toInt();
            request(QStringLiteral("SetSceneItemTransform"),
                    transformRequest(pictureInPictureScene, sceneItemId,
                                     sceneItemTransformFor(kFullCanvas, canvasWidth_, canvasHeight_)),
                    [this](const QJsonObject&) { advance(); });
        });
    });

    addStep([this, pictureInPictureScene, cameraStandIn]() {
        QJsonObject data = sceneNameField(pictureInPictureScene);
        data.insert(QStringLiteral("inputName"), cameraStandIn);
        data.insert(QStringLiteral("inputKind"), colorSourceKind_);
        data.insert(QStringLiteral("inputSettings"), colorSourceSettings(kCameraStandInColor, canvasWidth_, canvasHeight_));
        data.insert(QStringLiteral("sceneItemEnabled"), true);
        request(QStringLiteral("CreateInput"), data, [this, pictureInPictureScene, cameraStandIn](const QJsonObject& created) {
            QJsonObject remove;
            remove.insert(QStringLiteral("inputName"), cameraStandIn);
            pushCleanup(CleanupAction{QStringLiteral("input-camera"),
                                      QStringLiteral("Removed input \"%1\"").arg(cameraStandIn),
                                      QStringLiteral("RemoveInput"), remove, 0});
            const int sceneItemId = created.value(QStringLiteral("sceneItemId")).toInt();
            requestedPictureInPicture_ = sceneItemTransformFor(bottomRightPictureInPicture(0.25, 0.04),
                                                               canvasWidth_, canvasHeight_);
            request(QStringLiteral("SetSceneItemTransform"),
                    transformRequest(pictureInPictureScene, sceneItemId, requestedPictureInPicture_),
                    [this, pictureInPictureScene, sceneItemId](const QJsonObject&) {
                        QJsonObject query = sceneNameField(pictureInPictureScene);
                        query.insert(QStringLiteral("sceneItemId"), sceneItemId);
                        request(QStringLiteral("GetSceneItemTransform"), query, [this](const QJsonObject& reported) {
                            reportedPictureInPicture_ = reported.value(QStringLiteral("sceneItemTransform")).toObject();
                            print(QStringLiteral("Picture-in-picture: asked for %1, OBS has %2")
                                      .arg(describePlacement(requestedPictureInPicture_),
                                           describePlacement(reportedPictureInPicture_)));
                            advance();
                        });
                    });
        });
    });

    // The full-screen layout reuses the camera stand-in: one input, two scenes,
    // two different transforms -- the layout model in miniature.
    addStep([this, fullScreenScene, cameraStandIn]() {
        QJsonObject data = sceneNameField(fullScreenScene);
        data.insert(QStringLiteral("sourceName"), cameraStandIn);
        data.insert(QStringLiteral("sceneItemEnabled"), true);
        request(QStringLiteral("CreateSceneItem"), data, [this, fullScreenScene](const QJsonObject& created) {
            const int sceneItemId = created.value(QStringLiteral("sceneItemId")).toInt();
            request(QStringLiteral("SetSceneItemTransform"),
                    transformRequest(fullScreenScene, sceneItemId,
                                     sceneItemTransformFor(kFullCanvas, canvasWidth_, canvasHeight_)),
                    [this](const QJsonObject&) { advance(); });
        });
    });

    addStep([this, pictureInPictureScene]() {
        pushCleanup(CleanupAction{QStringLiteral("program-scene"),
                                  QStringLiteral("Program scene switched back to \"%1\"").arg(originalProgramScene_),
                                  QStringLiteral("SetCurrentProgramScene"), sceneNameField(originalProgramScene_), 0});
        switchProgramScene(pictureInPictureScene, [this]() { advance(); });
    });

    addStep([this]() {
        pushCleanup(CleanupAction{QStringLiteral("recording"), QStringLiteral("Recording stopped"),
                                  QStringLiteral("StopRecord"), QJsonObject(), RequestStatus::kOutputNotRunning});
        expectEvent(QStringLiteral("RecordStateChanged"),
                    [](const QJsonObject& data) {
                        return data.value(QStringLiteral("outputState")).toString() == QLatin1String(kOutputStarted);
                    },
                    [this](const QJsonObject&) { advance(); });
        request(QStringLiteral("StartRecord"), QJsonObject(), [](const QJsonObject&) {});
    });

    addStep([this]() { advanceAfter(options_.chapterDelayMilliseconds); });
    addStep([this]() { createChapter(QStringLiteral("Probe: picture-in-picture layout")); });

    for (int switchNumber = 0; switchNumber < options_.switchCount; ++switchNumber) {
        const QString target = switchNumber % 2 == 0 ? fullScreenScene : pictureInPictureScene;
        addStep([this, target]() {
            switchProgramScene(target, [this]() { advanceAfter(options_.switchGapMilliseconds); });
        });
    }

    addStep([this]() { createChapter(QStringLiteral("Probe: after the scene switches")); });

    addStep([this]() {
        const qint64 recorded = nowMilliseconds() - recordClock_.startedWallMilliseconds();
        advanceAfter(options_.recordMilliseconds - recorded);
    });

    addStep([this]() {
        expectEvent(QStringLiteral("RecordStateChanged"),
                    [](const QJsonObject& data) {
                        return data.value(QStringLiteral("outputState")).toString() == QLatin1String(kOutputStopped);
                    },
                    [this](const QJsonObject& data) {
                        if (recordingPath_.isEmpty()) {
                            recordingPath_ = data.value(QStringLiteral("outputPath")).toString();
                        }
                        dropCleanup(QStringLiteral("recording"));
                        advance();
                    });
        request(QStringLiteral("StopRecord"), QJsonObject(), [this](const QJsonObject& data) {
            const QString outputPath = data.value(QStringLiteral("outputPath")).toString();
            if (!outputPath.isEmpty()) {
                recordingPath_ = outputPath;
            }
        });
    });
}

void ObsProbeRunner::createScene(const QString& sceneName) {
    request(QStringLiteral("CreateScene"), sceneNameField(sceneName), [this, sceneName](const QJsonObject&) {
        pushCleanup(CleanupAction{QStringLiteral("scene ") + sceneName, QStringLiteral("Removed scene \"%1\"").arg(sceneName),
                                  QStringLiteral("RemoveScene"), sceneNameField(sceneName), 0});
        advance();
    });
}

void ObsProbeRunner::switchProgramScene(const QString& sceneName, Step done) {
    const auto timing = std::make_shared<SwitchTiming>();
    const auto finishWhenBothArrived = [this, timing, done = std::move(done)]() {
        if (timing->responseMicroseconds < 0 || timing->programChangedMicroseconds < 0) {
            return;
        }
        if (activeSwitch_ == timing) {
            activeSwitch_.reset();
        }
        switchResponseMicroseconds_.append(timing->responseMicroseconds);
        switchEventMicroseconds_.append(timing->programChangedMicroseconds);
        // A cut may not announce a transition at all.
        if (timing->transitionStartedMicroseconds >= 0) {
            switchTransitionStartedMicroseconds_.append(timing->transitionStartedMicroseconds);
        }
        done();
    };

    expectEvent(QStringLiteral("CurrentProgramSceneChanged"),
                [sceneName](const QJsonObject& data) {
                    return data.value(QStringLiteral("sceneName")).toString() == sceneName;
                },
                [this, timing, finishWhenBothArrived](const QJsonObject&) {
                    timing->programChangedMicroseconds = lastEventArrivalMicroseconds_ - timing->startedMicroseconds;
                    finishWhenBothArrived();
                });
    activeSwitch_ = timing;
    timing->startedMicroseconds = nowMicroseconds();
    request(QStringLiteral("SetCurrentProgramScene"), sceneNameField(sceneName),
            [this, timing, finishWhenBothArrived](const QJsonObject&) {
                timing->responseMicroseconds = lastResponseArrivalMicroseconds_ - timing->startedMicroseconds;
                finishWhenBothArrived();
            });
}

void ObsProbeRunner::createChapter(const QString& chapterName) {
    QJsonObject data;
    data.insert(QStringLiteral("chapterName"), chapterName);
    const qint64 requestedAt = recordClock_.elapsed(nowMilliseconds()).value_or(0);
    client_.sendRequest(QStringLiteral("CreateRecordChapter"), data,
                        [this, chapterName, requestedAt](const RequestResponse& response) {
        if (phase_ != Phase::Running) {
            return;
        }
        chapters_.append(ChapterResult{chapterName, requestedAt, response.succeeded,
                                       response.succeeded ? QString() : describeFailure(response)});
        if (response.succeeded) {
            print(QStringLiteral("Chapter marker \"%1\" requested at %2")
                      .arg(chapterName, formatRecordTimecode(requestedAt)));
        } else {
            print(QStringLiteral("Chapter marker \"%1\" refused: %2").arg(chapterName, describeFailure(response)));
        }
        advance();
    });
}

// --- Watch mode ----------------------------------------------------------------------

void ObsProbeRunner::planWatch() {
    addStep([this]() {
        request(QStringLiteral("GetRecordStatus"), QJsonObject(), [this](const QJsonObject& data) {
            if (data.value(QStringLiteral("outputActive")).toBool()) {
                // Joining a recording already under way: back-date the start by
                // OBS's reported duration. That duration lags the file by the
                // encoder's latency (about 0.6 s on 10/29/2026), so these
                // stamps run that much behind; a run started here does not.
                const qint64 duration = static_cast<qint64>(data.value(QStringLiteral("outputDuration")).toDouble());
                recordClock_.recordingStarted(nowMilliseconds() - duration);
                setSampling(true);
            }
            print(options_.watchMilliseconds > 0
                      ? QStringLiteral("Watching events for %1 s.").arg(options_.watchMilliseconds / 1000)
                      : QStringLiteral("Watching events. Press Ctrl+C to stop."));
            advance();
        });
    });

    addStep([this]() {
        if (options_.watchMilliseconds > 0) {
            advanceAfter(options_.watchMilliseconds);
        }
        // Otherwise the probe watches until it is interrupted.
    });
}

// --- Output -----------------------------------------------------------------------------

void ObsProbeRunner::print(const QString& line) {
    output_ << line << Qt::endl;
}

void ObsProbeRunner::printVerbose(const QString& line) {
    if (options_.verbose) {
        print(line);
    }
}

QString ObsProbeRunner::stamp(qint64 wallMilliseconds) const {
    const std::optional<qint64> timecode = recordClock_.elapsed(wallMilliseconds);
    return QStringLiteral("[+%1 s] [rec %2]")
        .arg(static_cast<double>(wallMilliseconds) / 1000.0, 8, 'f', 3)
        .arg(timecode ? formatRecordTimecode(*timecode) : QStringLiteral("--:--:--.---"));
}

QString ObsProbeRunner::describeJson(const QJsonObject& object) const {
    const QString text = QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
    if (options_.verbose || text.size() <= kMaximumJsonCharacters) {
        return text;
    }
    return text.left(kMaximumJsonCharacters) + QStringLiteral("...");
}

void ObsProbeRunner::printFindings() {
    print(QString());
    print(QStringLiteral("Findings"));
    print(QStringLiteral("  OBS              %1 (obs-websocket %2, RPC %3)").arg(obsVersion_, webSocketVersion_).arg(rpcVersion_));

    const std::optional<DurationStatistics> responses = summarizeDurations(switchResponseMicroseconds_);
    const std::optional<DurationStatistics> transitions = summarizeDurations(switchTransitionStartedMicroseconds_);
    const std::optional<DurationStatistics> events = summarizeDurations(switchEventMicroseconds_);
    if (responses && events) {
        print(QStringLiteral("  Scene switch     with transition %1, from sending SetCurrentProgramScene to:")
                  .arg(transitionDescription_.isEmpty() ? QStringLiteral("(unknown)") : transitionDescription_));
        print(QStringLiteral("                   the response: %1").arg(formatDurationStatistics(*responses)));
        print(QStringLiteral("                   SceneTransitionStarted: %1")
                  .arg(transitions ? formatDurationStatistics(*transitions) : QStringLiteral("never sent")));
        print(QStringLiteral("                   CurrentProgramSceneChanged: %1").arg(formatDurationStatistics(*events)));
    } else {
        print(QStringLiteral("  Scene switch     not measured"));
    }

    const qsizetype created =
        std::count_if(chapters_.cbegin(), chapters_.cend(), [](const ChapterResult& chapter) { return chapter.created; });
    print(QStringLiteral("  Chapter markers  %1 of %2 created (recording format %3)")
              .arg(created)
              .arg(chapters_.size())
              .arg(activeRecordFormat_.isEmpty() ? QStringLiteral("not set") : activeRecordFormat_));
    for (const ChapterResult& chapter : std::as_const(chapters_)) {
        print(chapter.created
                  ? QStringLiteral("                   \"%1\" requested at %2").arg(chapter.name, formatRecordTimecode(chapter.requestedAtMilliseconds))
                  : QStringLiteral("                   \"%1\": %2").arg(chapter.name, chapter.failure));
    }
    if (created > 0 && !recordingPath_.isEmpty()) {
        print(QStringLiteral("                   Compare: ffprobe -v error -show_chapters \"%1\"").arg(recordingPath_));
    }

    print(QStringLiteral("  Record clock     [rec] stamps are wall time since RecordStateChanged STARTED."));
    if (const std::optional<RecordClockSummary> summary = recordClock_.summary()) {
        if (summary->settledSampleCount > 0) {
            print(QStringLiteral("  OBS timecode     GetRecordStatus lags that clock by %1 ms (median after the first "
                                 "second: %2 samples, range %3 to %4 ms, change %5 ms).")
                      .arg(summary->settledMedianLagMilliseconds)
                      .arg(summary->settledSampleCount)
                      .arg(summary->settledMinimumLagMilliseconds)
                      .arg(summary->settledMaximumLagMilliseconds)
                      .arg(signedNumber(summary->settledChangeMilliseconds)));
        } else {
            print(QStringLiteral("  OBS timecode     %1 samples, none after the first second; record longer.")
                      .arg(summary->sampleCount));
        }
    } else {
        print(QStringLiteral("  OBS timecode     no samples"));
    }

    if (!requestedPictureInPicture_.isEmpty()) {
        print(QStringLiteral("  PIP placement    asked for %1; OBS has %2")
                  .arg(describePlacement(requestedPictureInPicture_),
                       reportedPictureInPicture_.isEmpty() ? QStringLiteral("nothing")
                                                           : describePlacement(reportedPictureInPicture_)));
    }
    print(QStringLiteral("  Recording file   %1").arg(recordingPath_.isEmpty() ? QStringLiteral("(none)") : recordingPath_));
    if (!failureReason_.isEmpty()) {
        print(QStringLiteral("  Run failed       %1").arg(failureReason_));
    }
}
