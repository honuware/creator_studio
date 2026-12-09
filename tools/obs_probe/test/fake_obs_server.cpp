#include "fake_obs_server.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QWebSocket>

#include "record_clock.h"

using namespace ObsWebSocket;

namespace {

QString parameterKey(const QString& category, const QString& name) {
    return category + QLatin1Char('/') + name;
}

Event makeEvent(const QString& eventType, int category, const QJsonObject& eventData = QJsonObject()) {
    Event event;
    event.eventType = eventType;
    event.eventIntent = category;
    event.eventData = eventData;
    return event;
}

QJsonObject outputStateData(bool active, const QString& state, const QString& outputPath = QString()) {
    QJsonObject data;
    data.insert(QStringLiteral("outputActive"), active);
    data.insert(QStringLiteral("outputState"), state);
    data.insert(QStringLiteral("outputPath"), outputPath.isEmpty() ? QJsonValue() : QJsonValue(outputPath));
    return data;
}

QJsonObject sceneNameData(const QString& sceneName) {
    QJsonObject data;
    data.insert(QStringLiteral("sceneName"), sceneName);
    data.insert(QStringLiteral("sceneUuid"), QStringLiteral("uuid-") + sceneName);
    return data;
}

}  // namespace

FakeObsServer::FakeObsServer(QObject* parent)
    : QObject(parent),
      server_(QStringLiteral("FakeObsServer"), QWebSocketServer::NonSecureMode),
      inputKinds_({QStringLiteral("color_source"), QStringLiteral("color_source_v3"),
                   QStringLiteral("image_source"), QStringLiteral("ffmpeg_source")}) {
    profileParameters_.insert(parameterKey(QStringLiteral("Output"), QStringLiteral("Mode")), QStringLiteral("Simple"));
    profileParameters_.insert(parameterKey(QStringLiteral("SimpleOutput"), QStringLiteral("RecFormat2")),
                              QStringLiteral("mkv"));
    connect(&server_, &QWebSocketServer::newConnection, this, &FakeObsServer::acceptConnection);
}

FakeObsServer::~FakeObsServer() {
    for (auto it = sessions_.cbegin(); it != sessions_.cend(); ++it) {
        it.key()->disconnect(this);
        it.key()->abort();
        delete it.key();
    }
    server_.close();
}

bool FakeObsServer::start(const QString& password) {
    password_ = password;
    return server_.listen(QHostAddress::LocalHost, 0);
}

QUrl FakeObsServer::url() const {
    QUrl url;
    url.setScheme(QStringLiteral("ws"));
    url.setHost(QStringLiteral("127.0.0.1"));
    url.setPort(server_.serverPort());
    return url;
}

void FakeObsServer::addScene(const QString& sceneName) {
    scenes_.append(sceneName);
    if (programScene_.isEmpty()) {
        programScene_ = sceneName;
    }
}

void FakeObsServer::addInput(const QString& inputName, const QString& inputKind, const QString& sceneName) {
    inputs_.insert(inputName, inputKind);
    if (!sceneName.isEmpty()) {
        sceneItems_[sceneName].append(SceneItem{nextSceneItemId_++, inputName, QJsonObject()});
    }
}

void FakeObsServer::setProgramScene(const QString& sceneName) {
    programScene_ = sceneName;
}

void FakeObsServer::setRecording(bool recording) {
    recording_ = recording;
    if (recording) {
        recordClock_.start();
    }
}

void FakeObsServer::setProfileParameter(const QString& category, const QString& name, const QString& value) {
    profileParameters_.insert(parameterKey(category, name), value);
}

void FakeObsServer::failRequests(const QString& requestType, int code, const QString& comment, int succeedFirst) {
    failures_.insert(requestType, Failure{code, comment, succeedFirst});
}

void FakeObsServer::ignoreRequests(const QString& requestType) {
    ignoredRequestTypes_.insert(requestType);
}

void FakeObsServer::sendEvent(const QString& eventType, int category, const QJsonObject& eventData) {
    broadcast(makeEvent(eventType, category, eventData));
}

void FakeObsServer::closeSessions(int closeCode, const QString& reason) {
    const QList<QWebSocket*> sockets = sessions_.keys();
    for (QWebSocket* socket : sockets) {
        closeWith(socket, closeCode, reason);
    }
}

QString FakeObsServer::profileParameter(const QString& category, const QString& name) const {
    return profileParameters_.value(parameterKey(category, name));
}

int FakeObsServer::identifiedSessionCount() const {
    int count = 0;
    for (const Session& session : sessions_) {
        if (session.identified) {
            ++count;
        }
    }
    return count;
}

QStringList FakeObsServer::sceneItemSources(const QString& sceneName) const {
    QStringList sources;
    for (const SceneItem& item : sceneItems_.value(sceneName)) {
        sources.append(item.sourceName);
    }
    return sources;
}

QJsonObject FakeObsServer::sceneItemTransform(const QString& sceneName, const QString& sourceName) const {
    for (const SceneItem& item : sceneItems_.value(sceneName)) {
        if (item.sourceName == sourceName) {
            return item.transform;
        }
    }
    return QJsonObject();
}

void FakeObsServer::acceptConnection() {
    while (QWebSocket* socket = server_.nextPendingConnection()) {
        sessions_.insert(socket, Session());
        connect(socket, &QWebSocket::textMessageReceived, this,
                [this, socket](const QString& text) { handleMessage(socket, text); });
        connect(socket, &QWebSocket::disconnected, this, [this, socket]() {
            sessions_.remove(socket);
            socket->deleteLater();
        });
        send(socket, OpCode::Hello,
             makeHelloData(QStringLiteral("5.7.0"), password_.isEmpty() ? QString() : challenge_,
                           password_.isEmpty() ? QString() : salt_));
    }
}

void FakeObsServer::handleMessage(QWebSocket* socket, const QString& text) {
    const std::optional<Message> message = parseMessage(text.toUtf8());
    if (!message) {
        closeWith(socket, CloseCode::kMessageDecodeError, QStringLiteral("Unable to decode the message."));
        return;
    }
    switch (message->opCode) {
    case OpCode::Identify:
        handleIdentify(socket, message->data);
        break;
    case OpCode::Request:
        handleRequest(socket, message->data);
        break;
    default:
        break;
    }
}

void FakeObsServer::handleIdentify(QWebSocket* socket, const QJsonObject& data) {
    Session& session = sessions_[socket];
    if (session.identified) {
        closeWith(socket, CloseCode::kAlreadyIdentified, QStringLiteral("Already identified."));
        return;
    }
    const std::optional<Identify> identify = parseIdentify(data);
    if (!identify) {
        closeWith(socket, CloseCode::kMissingDataField, QStringLiteral("Identify is incomplete."));
        return;
    }
    if (identify->rpcVersion != kRpcVersion) {
        closeWith(socket, CloseCode::kUnsupportedRpcVersion, QStringLiteral("Unsupported RPC version."));
        return;
    }
    if (!password_.isEmpty() &&
        identify->authentication != computeAuthentication(password_, salt_, challenge_)) {
        closeWith(socket, CloseCode::kAuthenticationFailed, QStringLiteral("Authentication failed."));
        return;
    }
    session.identified = true;
    session.eventSubscriptions = identify->eventSubscriptions;
    lastEventSubscriptions_ = identify->eventSubscriptions;
    send(socket, OpCode::Identified, makeIdentifiedData(kRpcVersion));
}

void FakeObsServer::handleRequest(QWebSocket* socket, const QJsonObject& data) {
    if (!sessions_.value(socket).identified) {
        closeWith(socket, CloseCode::kNotIdentified, QStringLiteral("Not identified."));
        return;
    }
    const std::optional<Request> request = parseRequest(data);
    if (!request) {
        closeWith(socket, CloseCode::kMissingDataField, QStringLiteral("Request is incomplete."));
        return;
    }
    receivedRequestTypes_.append(request->requestType);
    if (ignoredRequestTypes_.contains(request->requestType)) {
        return;
    }

    QList<Event> events;
    const RequestResponse response = carryOut(*request, events);
    if (!eventsBeforeResponses_) {
        send(socket, OpCode::RequestResponse, makeRequestResponseData(response));
    }
    for (const Event& event : events) {
        broadcast(event);
    }
    if (eventsBeforeResponses_) {
        send(socket, OpCode::RequestResponse, makeRequestResponseData(response));
    }
}

RequestResponse FakeObsServer::carryOut(const Request& request, QList<Event>& events) {
    RequestResponse response;
    response.requestType = request.requestType;
    response.requestId = request.requestId;
    response.succeeded = true;
    response.code = RequestStatus::kSuccess;

    const auto fail = [&response](int code, const QString& comment) {
        response.succeeded = false;
        response.code = code;
        response.comment = comment;
        return response;
    };
    const QJsonObject& data = request.requestData;
    const auto field = [&data](const char* name) { return data.value(QLatin1String(name)).toString(); };
    const QString& type = request.requestType;

    if (failures_.contains(type)) {
        Failure& failure = failures_[type];
        if (failure.successesLeft > 0) {
            --failure.successesLeft;
        } else {
            return fail(failure.code, failure.comment);
        }
    }

    if (type == QLatin1String("GetVersion")) {
        QJsonArray availableRequests;
        for (const char* name : {"GetVersion", "GetVideoSettings", "GetSceneList", "GetInputList", "GetInputKindList",
                                 "GetCurrentSceneTransition", "GetStreamStatus", "GetRecordStatus",
                                 "GetProfileParameter", "SetProfileParameter", "CreateScene", "RemoveScene",
                                 "CreateInput", "RemoveInput", "CreateSceneItem", "SetSceneItemTransform",
                                 "GetSceneItemTransform", "SetCurrentProgramScene", "StartRecord", "StopRecord",
                                 "CreateRecordChapter"}) {
            availableRequests.append(QString::fromLatin1(name));
        }
        response.responseData.insert(QStringLiteral("obsVersion"), QStringLiteral("33.0.0"));
        response.responseData.insert(QStringLiteral("obsWebSocketVersion"), QStringLiteral("5.7.0"));
        response.responseData.insert(QStringLiteral("rpcVersion"), kRpcVersion);
        response.responseData.insert(QStringLiteral("availableRequests"), availableRequests);
        response.responseData.insert(QStringLiteral("platform"), QStringLiteral("fake"));
        response.responseData.insert(QStringLiteral("platformDescription"), QStringLiteral("FakeObsServer"));
    } else if (type == QLatin1String("GetVideoSettings")) {
        response.responseData.insert(QStringLiteral("baseWidth"), 1920);
        response.responseData.insert(QStringLiteral("baseHeight"), 1080);
        response.responseData.insert(QStringLiteral("outputWidth"), 1280);
        response.responseData.insert(QStringLiteral("outputHeight"), 720);
        response.responseData.insert(QStringLiteral("fpsNumerator"), 30);
        response.responseData.insert(QStringLiteral("fpsDenominator"), 1);
    } else if (type == QLatin1String("GetSceneList")) {
        // OBS lists scenes bottom-up, so this does too.
        QJsonArray scenes;
        for (qsizetype index = scenes_.size() - 1; index >= 0; --index) {
            QJsonObject scene = sceneNameData(scenes_.at(index));
            scene.insert(QStringLiteral("sceneIndex"), static_cast<int>(index));
            scenes.append(scene);
        }
        response.responseData.insert(QStringLiteral("currentProgramSceneName"), programScene_);
        response.responseData.insert(QStringLiteral("currentPreviewSceneName"), QJsonValue());
        response.responseData.insert(QStringLiteral("scenes"), scenes);
    } else if (type == QLatin1String("GetInputList")) {
        QJsonArray inputs;
        for (auto it = inputs_.cbegin(); it != inputs_.cend(); ++it) {
            QJsonObject input;
            input.insert(QStringLiteral("inputName"), it.key());
            input.insert(QStringLiteral("inputKind"), it.value());
            inputs.append(input);
        }
        response.responseData.insert(QStringLiteral("inputs"), inputs);
    } else if (type == QLatin1String("GetInputKindList")) {
        response.responseData.insert(QStringLiteral("inputKinds"), QJsonArray::fromStringList(inputKinds_));
    } else if (type == QLatin1String("GetCurrentSceneTransition")) {
        response.responseData.insert(QStringLiteral("transitionName"), QStringLiteral("Fade"));
        response.responseData.insert(QStringLiteral("transitionKind"), QStringLiteral("fade_transition"));
        response.responseData.insert(QStringLiteral("transitionDuration"), 300);
        response.responseData.insert(QStringLiteral("transitionFixed"), false);
    } else if (type == QLatin1String("GetStreamStatus")) {
        response.responseData.insert(QStringLiteral("outputActive"), streaming_);
    } else if (type == QLatin1String("GetRecordStatus")) {
        const qint64 duration = recording_ ? recordClock_.elapsed() : 0;
        response.responseData.insert(QStringLiteral("outputActive"), recording_);
        response.responseData.insert(QStringLiteral("outputPaused"), false);
        response.responseData.insert(QStringLiteral("outputDuration"), static_cast<double>(duration));
        response.responseData.insert(QStringLiteral("outputTimecode"), formatRecordTimecode(duration));
        response.responseData.insert(QStringLiteral("outputBytes"), static_cast<double>(duration * 1000));
    } else if (type == QLatin1String("GetProfileParameter")) {
        const QString key = parameterKey(field("parameterCategory"), field("parameterName"));
        response.responseData.insert(QStringLiteral("parameterValue"),
                                     profileParameters_.contains(key) ? QJsonValue(profileParameters_.value(key))
                                                                      : QJsonValue());
        response.responseData.insert(QStringLiteral("defaultParameterValue"), QJsonValue());
    } else if (type == QLatin1String("SetProfileParameter")) {
        if (field("parameterCategory").isEmpty() || field("parameterName").isEmpty()) {
            return fail(RequestStatus::kMissingRequestField, QStringLiteral("Your request is missing a field."));
        }
        profileParameters_.insert(parameterKey(field("parameterCategory"), field("parameterName")),
                                  field("parameterValue"));
    } else if (type == QLatin1String("CreateScene")) {
        const QString sceneName = field("sceneName");
        if (sceneName.isEmpty()) {
            return fail(RequestStatus::kMissingRequestField, QStringLiteral("Your request is missing sceneName."));
        }
        if (scenes_.contains(sceneName)) {
            return fail(RequestStatus::kResourceAlreadyExists, QStringLiteral("A source already exists by that scene name."));
        }
        scenes_.append(sceneName);
        response.responseData.insert(QStringLiteral("sceneUuid"), QStringLiteral("uuid-") + sceneName);
        events.append(makeEvent(QStringLiteral("SceneCreated"), EventSubscription::kScenes, sceneNameData(sceneName)));
    } else if (type == QLatin1String("RemoveScene")) {
        const QString sceneName = field("sceneName");
        if (!scenes_.contains(sceneName)) {
            return fail(RequestStatus::kResourceNotFound, QStringLiteral("No source was found by the name of `%1`.").arg(sceneName));
        }
        scenes_.removeAll(sceneName);
        sceneItems_.remove(sceneName);
        events.append(makeEvent(QStringLiteral("SceneRemoved"), EventSubscription::kScenes, sceneNameData(sceneName)));
        if (programScene_ == sceneName) {
            programScene_ = scenes_.isEmpty() ? QString() : scenes_.first();
            events.append(makeEvent(QStringLiteral("CurrentProgramSceneChanged"), EventSubscription::kScenes,
                                    sceneNameData(programScene_)));
        }
    } else if (type == QLatin1String("CreateInput")) {
        const QString sceneName = field("sceneName");
        const QString inputName = field("inputName");
        const QString inputKind = field("inputKind");
        if (sceneName.isEmpty() || inputName.isEmpty() || inputKind.isEmpty()) {
            return fail(RequestStatus::kMissingRequestField, QStringLiteral("Your request is missing a field."));
        }
        if (!scenes_.contains(sceneName)) {
            return fail(RequestStatus::kResourceNotFound, QStringLiteral("No scene was found by the name of `%1`.").arg(sceneName));
        }
        if (inputs_.contains(inputName)) {
            return fail(RequestStatus::kResourceAlreadyExists, QStringLiteral("A source already exists by that input name."));
        }
        if (!inputKinds_.contains(inputKind)) {
            return fail(605, QStringLiteral("Your specified input kind is not supported by OBS."));
        }
        inputs_.insert(inputName, inputKind);
        const QJsonObject settings = data.value(QStringLiteral("inputSettings")).toObject();
        inputSizes_.insert(inputName, {settings.value(QStringLiteral("width")).toDouble(1920.0),
                                       settings.value(QStringLiteral("height")).toDouble(1080.0)});
        const int sceneItemId = nextSceneItemId_++;
        sceneItems_[sceneName].append(SceneItem{sceneItemId, inputName, QJsonObject()});
        response.responseData.insert(QStringLiteral("inputUuid"), QStringLiteral("uuid-") + inputName);
        response.responseData.insert(QStringLiteral("sceneItemId"), sceneItemId);
        QJsonObject eventData;
        eventData.insert(QStringLiteral("inputName"), inputName);
        eventData.insert(QStringLiteral("inputKind"), inputKind);
        events.append(makeEvent(QStringLiteral("InputCreated"), EventSubscription::kInputs, eventData));
    } else if (type == QLatin1String("RemoveInput")) {
        const QString inputName = field("inputName");
        if (!inputs_.contains(inputName)) {
            return fail(RequestStatus::kResourceNotFound, QStringLiteral("No source was found by the name of `%1`.").arg(inputName));
        }
        inputs_.remove(inputName);
        for (QList<SceneItem>& items : sceneItems_) {
            items.removeIf([&inputName](const SceneItem& item) { return item.sourceName == inputName; });
        }
        QJsonObject eventData;
        eventData.insert(QStringLiteral("inputName"), inputName);
        events.append(makeEvent(QStringLiteral("InputRemoved"), EventSubscription::kInputs, eventData));
    } else if (type == QLatin1String("CreateSceneItem")) {
        const QString sceneName = field("sceneName");
        const QString sourceName = field("sourceName");
        if (!scenes_.contains(sceneName) || (!inputs_.contains(sourceName) && !scenes_.contains(sourceName))) {
            return fail(RequestStatus::kResourceNotFound, QStringLiteral("No scene or source was found."));
        }
        const int sceneItemId = nextSceneItemId_++;
        sceneItems_[sceneName].append(SceneItem{sceneItemId, sourceName, QJsonObject()});
        response.responseData.insert(QStringLiteral("sceneItemId"), sceneItemId);
        QJsonObject eventData = sceneNameData(sceneName);
        eventData.insert(QStringLiteral("sourceName"), sourceName);
        eventData.insert(QStringLiteral("sceneItemId"), sceneItemId);
        events.append(makeEvent(QStringLiteral("SceneItemCreated"), EventSubscription::kSceneItems, eventData));
    } else if (type == QLatin1String("SetSceneItemTransform")) {
        SceneItem* item = findSceneItem(field("sceneName"), data.value(QStringLiteral("sceneItemId")).toInt());
        if (!item) {
            return fail(RequestStatus::kResourceNotFound, QStringLiteral("No scene items were found."));
        }
        const QJsonObject changes = data.value(QStringLiteral("sceneItemTransform")).toObject();
        for (auto it = changes.constBegin(); it != changes.constEnd(); ++it) {
            item->transform.insert(it.key(), it.value());
        }
    } else if (type == QLatin1String("GetSceneItemTransform")) {
        const SceneItem* item = findSceneItem(field("sceneName"), data.value(QStringLiteral("sceneItemId")).toInt());
        if (!item) {
            return fail(RequestStatus::kResourceNotFound, QStringLiteral("No scene items were found."));
        }
        QJsonObject transform = item->transform;
        // As OBS 33 does: width and height are source size times scale, and
        // ignore the bounds (a 480x270 bounded PIP reads back as 1920x1080).
        const QPair<double, double> size = inputSizes_.value(item->sourceName, {1920.0, 1080.0});
        transform.insert(QStringLiteral("width"), size.first);
        transform.insert(QStringLiteral("height"), size.second);
        response.responseData.insert(QStringLiteral("sceneItemTransform"), transform);
    } else if (type == QLatin1String("SetCurrentProgramScene")) {
        const QString sceneName = field("sceneName");
        if (!scenes_.contains(sceneName)) {
            return fail(RequestStatus::kResourceNotFound, QStringLiteral("No source was found by the name of `%1`.").arg(sceneName));
        }
        if (programScene_ != sceneName) {
            programScene_ = sceneName;
            // Real OBS sends the second one when the transition ends.
            QJsonObject transition;
            transition.insert(QStringLiteral("transitionName"), QStringLiteral("Fade"));
            events.append(makeEvent(QStringLiteral("SceneTransitionStarted"), EventSubscription::kTransitions, transition));
            events.append(makeEvent(QStringLiteral("CurrentProgramSceneChanged"), EventSubscription::kScenes,
                                    sceneNameData(sceneName)));
        }
    } else if (type == QLatin1String("StartRecord")) {
        if (recording_) {
            return fail(RequestStatus::kOutputRunning, QStringLiteral("The record output is already running."));
        }
        recording_ = true;
        recordClock_.start();
        recordingFormat_ = profileParameter(
            profileParameter(QStringLiteral("Output"), QStringLiteral("Mode")) == QLatin1String("Advanced")
                ? QStringLiteral("AdvOut")
                : QStringLiteral("SimpleOutput"),
            QStringLiteral("RecFormat2"));
        events.append(makeEvent(QStringLiteral("RecordStateChanged"), EventSubscription::kOutputs,
                                outputStateData(false, QStringLiteral("OBS_WEBSOCKET_OUTPUT_STARTING"))));
        events.append(makeEvent(QStringLiteral("RecordStateChanged"), EventSubscription::kOutputs,
                                outputStateData(true, QStringLiteral("OBS_WEBSOCKET_OUTPUT_STARTED"))));
    } else if (type == QLatin1String("StopRecord")) {
        if (!recording_) {
            return fail(RequestStatus::kOutputNotRunning, QStringLiteral("The record output is not running."));
        }
        recording_ = false;
        ++recordingCount_;
        const QString extension = recordingFormat_.contains(QLatin1String("mp4")) ? QStringLiteral("mp4")
                                                                                   : QStringLiteral("mkv");
        lastRecordingPath_ = QStringLiteral("C:/fake/recording %1.%2").arg(recordingCount_).arg(extension);
        response.responseData.insert(QStringLiteral("outputPath"), lastRecordingPath_);
        events.append(makeEvent(QStringLiteral("RecordStateChanged"), EventSubscription::kOutputs,
                                outputStateData(false, QStringLiteral("OBS_WEBSOCKET_OUTPUT_STOPPING"))));
        events.append(makeEvent(QStringLiteral("RecordStateChanged"), EventSubscription::kOutputs,
                                outputStateData(false, QStringLiteral("OBS_WEBSOCKET_OUTPUT_STOPPED"), lastRecordingPath_)));
    } else if (type == QLatin1String("CreateRecordChapter")) {
        if (!recording_) {
            return fail(RequestStatus::kOutputNotRunning, QStringLiteral("The record output is not running."));
        }
        if (recordingFormat_ != QLatin1String("hybrid_mp4")) {
            return fail(RequestStatus::kRequestProcessingFailed,
                        QStringLiteral("The current recording output does not support chapter markers."));
        }
        chapterNames_.append(field("chapterName"));
    } else {
        return fail(RequestStatus::kUnknownRequestType, QStringLiteral("Your request type is not valid."));
    }
    return response;
}

void FakeObsServer::send(QWebSocket* socket, OpCode opCode, const QJsonObject& data) {
    socket->sendTextMessage(QString::fromUtf8(serializeMessage(opCode, data)));
}

void FakeObsServer::broadcast(const Event& event) {
    for (auto it = sessions_.cbegin(); it != sessions_.cend(); ++it) {
        if (it->identified && (it->eventSubscriptions & event.eventIntent) != 0) {
            send(it.key(), OpCode::Event, makeEventData(event));
        }
    }
}

void FakeObsServer::closeWith(QWebSocket* socket, int closeCode, const QString& reason) {
    socket->close(static_cast<QWebSocketProtocol::CloseCode>(closeCode), reason);
}

FakeObsServer::SceneItem* FakeObsServer::findSceneItem(const QString& sceneName, int sceneItemId) {
    const auto scene = sceneItems_.find(sceneName);
    if (scene == sceneItems_.end()) {
        return nullptr;
    }
    for (SceneItem& item : *scene) {
        if (item.sceneItemId == sceneItemId) {
            return &item;
        }
    }
    return nullptr;
}
