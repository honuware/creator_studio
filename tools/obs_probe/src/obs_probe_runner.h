#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <QTimer>

#include <functional>
#include <memory>

#include "obs_websocket_client.h"
#include "probe_command_line.h"
#include "record_clock.h"

// Names of everything a run creates. They share kPrefix, so a run can find and
// remove what an earlier, interrupted run left behind.
namespace ProbeNames {
inline constexpr char kPrefix[] = "obs_probe ";
inline constexpr char kPictureInPictureScene[] = "obs_probe pip layout";
inline constexpr char kFullScreenScene[] = "obs_probe full layout";
inline constexpr char kBackgroundInput[] = "obs_probe background";
inline constexpr char kCameraStandInInput[] = "obs_probe camera stand-in";
}  // namespace ProbeNames

// The probe itself: a sequence of requests against an identified
// ObsWebSocketClient, printing as it goes.
//
// Run mode changes OBS, and every change it makes is paired with an undo
// (CleanupAction) the moment it succeeds. Whether the run finishes or fails
// part-way, the undos run newest first, so OBS ends where it started: same
// program scene, same recording format, no probe scenes or inputs. The only
// thing left behind is the short recording, whose path is printed.
class ObsProbeRunner : public QObject {
    Q_OBJECT

public:
    ObsProbeRunner(ObsWebSocketClient& client, const ProbeOptions& options, QTextStream& output,
                   QObject* parent = nullptr);

    // Call once the client has identified.
    void start();

    bool isStarted() const { return phase_ != Phase::NotStarted; }
    bool isFinished() const { return phase_ == Phase::Finished; }
    // 0 when everything worked, 1 when a step or an undo failed.
    int exitCode() const { return exitCode_; }

signals:
    void finished(int exitCode);

private:
    enum class Phase { NotStarted, Running, CleaningUp, Finished };

    using Step = std::function<void()>;
    using DataHandler = std::function<void(const QJsonObject&)>;
    using EventMatcher = std::function<bool(const QJsonObject&)>;

    struct CleanupAction {
        QString key;
        QString description;
        QString requestType;
        QJsonObject requestData;
        // A failure with this code means "already undone" (e.g. 501 when the
        // recording has already stopped).
        int toleratedCode = 0;
    };

    struct EventWaiter {
        int id = 0;
        QString eventType;
        EventMatcher matches;
        DataHandler onEvent;
    };

    struct ChapterResult {
        QString name;
        // Record clock when the request went out; compare with the file's
        // chapter list (ffprobe -show_chapters).
        qint64 requestedAtMilliseconds = 0;
        bool created = false;
        QString failure;
    };

    // One timed scene switch, measured from sending SetCurrentProgramScene.
    struct SwitchTiming {
        qint64 startedMicroseconds = 0;
        qint64 responseMicroseconds = -1;
        qint64 transitionStartedMicroseconds = -1;
        qint64 programChangedMicroseconds = -1;
    };

    // --- Sequencing -----------------------------------------------------------
    void addStep(Step step);
    void addStepsNext(const QList<Step>& steps);
    void advance();
    void advanceAfter(qint64 milliseconds);
    void fail(const QString& reason);
    void beginCleanup();
    void runNextCleanup();
    void finish();
    void pushCleanup(const CleanupAction& action);
    void dropCleanup(const QString& key);

    // --- Talking to OBS -------------------------------------------------------
    // Fails the run if OBS refuses.
    void request(const QString& requestType, const QJsonObject& requestData, DataHandler onSuccess);
    // Fails the run if no matching event arrives in time. Register before
    // sending the request that causes the event: OBS may send it first.
    void expectEvent(const QString& eventType, EventMatcher matches, DataHandler onEvent);
    void handleEvent(const ObsWebSocket::Event& event);
    void handleSessionEnded(const QString& reason);
    void setSampling(bool sampling);
    void sampleRecordTimecode();

    // --- The modes ------------------------------------------------------------
    void planList();
    void planRun();
    void planWatch();
    void createScene(const QString& sceneName);
    void switchProgramScene(const QString& sceneName, Step done);
    void createChapter(const QString& chapterName);

    // --- Output ---------------------------------------------------------------
    void print(const QString& line);
    void printVerbose(const QString& line);
    QString stamp(qint64 wallMilliseconds) const;
    QString describeJson(const QJsonObject& object) const;
    void printFindings();

    qint64 nowMilliseconds() const { return clock_.elapsed(); }
    qint64 nowMicroseconds() const { return clock_.nsecsElapsed() / 1000; }

    ObsWebSocketClient& client_;
    ProbeOptions options_;
    QTextStream& output_;

    Phase phase_ = Phase::NotStarted;
    QString failureReason_;
    bool cleanupFailed_ = false;
    int exitCode_ = 0;
    QList<Step> steps_;
    QList<CleanupAction> cleanup_;
    QList<EventWaiter> waiters_;
    int nextWaiterId_ = 0;

    QElapsedTimer clock_;
    qint64 lastEventArrivalMicroseconds_ = 0;
    qint64 lastResponseArrivalMicroseconds_ = 0;
    RecordClock recordClock_;
    QTimer samplingTimer_;
    bool sampleInFlight_ = false;

    // What OBS told us.
    QString obsVersion_;
    QString webSocketVersion_;
    int rpcVersion_ = 0;
    bool hasRecordChapter_ = false;
    int canvasWidth_ = 1920;
    int canvasHeight_ = 1080;
    QStringList sceneNames_;
    QStringList inputNames_;
    QString originalProgramScene_;
    bool streaming_ = false;
    bool recording_ = false;
    QString recordFormatCategory_;
    QJsonValue originalRecordFormat_;
    QString activeRecordFormat_;
    QString colorSourceKind_;
    QString transitionDescription_;

    // What the run measured.
    QJsonObject requestedPictureInPicture_;
    QJsonObject reportedPictureInPicture_;
    std::shared_ptr<SwitchTiming> activeSwitch_;
    QList<qint64> switchResponseMicroseconds_;
    QList<qint64> switchTransitionStartedMicroseconds_;
    QList<qint64> switchEventMicroseconds_;
    QList<ChapterResult> chapters_;
    QString recordingPath_;
};
