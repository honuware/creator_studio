#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QWebSocketServer>

#include "obs_websocket_protocol.h"

class QWebSocket;

// Test-only: a stand-in for OBS's WebSocket server. It speaks obs-websocket 5
// on a free localhost port and keeps just enough state (scenes, inputs, scene
// items, the program scene, recording, profile parameters, chapters) to answer
// the requests obs_probe sends, and to emit the events real OBS would.
//
// Tests script it (setScene..., failRequests, ignoreRequests) and then read
// what the probe left behind (sceneNames, programScene, profileParameter...).
class FakeObsServer : public QObject {
    Q_OBJECT

public:
    explicit FakeObsServer(QObject* parent = nullptr);
    ~FakeObsServer() override;

    // An empty password turns authentication off. False if no port was free.
    bool start(const QString& password = QString());
    QUrl url() const;

    // --- Setting the scene -----------------------------------------------------
    void addScene(const QString& sceneName);
    // Also puts the input in sceneName when one is given.
    void addInput(const QString& inputName, const QString& inputKind, const QString& sceneName = QString());
    void setProgramScene(const QString& sceneName);
    void setStreaming(bool streaming) { streaming_ = streaming; }
    // Changes the state without events, as if OBS was already recording.
    void setRecording(bool recording);
    void setProfileParameter(const QString& category, const QString& name, const QString& value);
    void setInputKinds(const QStringList& inputKinds) { inputKinds_ = inputKinds; }
    // Answers requests of this type with a failure instead of acting on them,
    // after letting the first succeedFirst of them through.
    void failRequests(const QString& requestType, int code, const QString& comment, int succeedFirst = 0);
    // Never answers requests of this type.
    void ignoreRequests(const QString& requestType);
    // Real OBS sends some events before the response to the request that
    // caused them and some after; tests run the probe against both orders.
    void setEventsBeforeResponses(bool eventsFirst) { eventsBeforeResponses_ = eventsFirst; }
    // Sends an event to every identified session subscribed to its category.
    void sendEvent(const QString& eventType, int category, const QJsonObject& eventData = QJsonObject());
    void closeSessions(int closeCode, const QString& reason);

    // --- Reading what happened -------------------------------------------------
    QStringList sceneNames() const { return scenes_; }
    QStringList inputNames() const { return inputs_.keys(); }
    QString programScene() const { return programScene_; }
    bool isRecording() const { return recording_; }
    QString profileParameter(const QString& category, const QString& name) const;
    QStringList chapterNames() const { return chapterNames_; }
    QStringList receivedRequestTypes() const { return receivedRequestTypes_; }
    int identifiedSessionCount() const;
    int lastEventSubscriptions() const { return lastEventSubscriptions_; }
    QStringList sceneItemSources(const QString& sceneName) const;
    // Empty when the scene has no item for that source.
    QJsonObject sceneItemTransform(const QString& sceneName, const QString& sourceName) const;
    QString lastRecordingPath() const { return lastRecordingPath_; }

private:
    struct Session {
        bool identified = false;
        int eventSubscriptions = 0;
    };

    struct SceneItem {
        int sceneItemId = 0;
        QString sourceName;
        QJsonObject transform;
    };

    struct Failure {
        int code = 0;
        QString comment;
        int successesLeft = 0;
    };

    void acceptConnection();
    void handleMessage(QWebSocket* socket, const QString& text);
    void handleIdentify(QWebSocket* socket, const QJsonObject& data);
    void handleRequest(QWebSocket* socket, const QJsonObject& data);
    ObsWebSocket::RequestResponse carryOut(const ObsWebSocket::Request& request,
                                           QList<ObsWebSocket::Event>& events);
    void send(QWebSocket* socket, ObsWebSocket::OpCode opCode, const QJsonObject& data);
    void broadcast(const ObsWebSocket::Event& event);
    void closeWith(QWebSocket* socket, int closeCode, const QString& reason);
    SceneItem* findSceneItem(const QString& sceneName, int sceneItemId);

    QWebSocketServer server_;
    QString password_;
    QString challenge_ = QStringLiteral("fake-challenge");
    QString salt_ = QStringLiteral("fake-salt");
    QHash<QWebSocket*, Session> sessions_;

    QStringList scenes_;
    QMap<QString, QString> inputs_;  // name -> kind
    QHash<QString, QPair<double, double>> inputSizes_;  // name -> settings width, height
    QHash<QString, QList<SceneItem>> sceneItems_;
    QString programScene_;
    QStringList inputKinds_;
    QHash<QString, QString> profileParameters_;  // "Category/Name" -> value
    bool streaming_ = false;
    bool recording_ = false;
    QString recordingFormat_;
    QElapsedTimer recordClock_;
    QStringList chapterNames_;
    QString lastRecordingPath_;
    int nextSceneItemId_ = 1;
    int recordingCount_ = 0;

    QHash<QString, Failure> failures_;
    QSet<QString> ignoredRequestTypes_;
    bool eventsBeforeResponses_ = false;
    QStringList receivedRequestTypes_;
    int lastEventSubscriptions_ = 0;
};
