#include "fake_obs_server.h"

#include <QJsonArray>
#include <QWebSocket>
#include <gtest/gtest.h>

#include <optional>

#include "test_wait.h"

using namespace ObsWebSocket;

// These drive the fake with a bare QWebSocket and the protocol functions, so
// the fake is checked independently of ObsWebSocketClient.
namespace {

struct RawSession {
    QWebSocket socket;
    QList<Message> messages;
    bool closed = false;

    explicit RawSession(const QUrl& url) {
        QObject::connect(&socket, &QWebSocket::textMessageReceived, [this](const QString& text) {
            if (const std::optional<Message> message = parseMessage(text.toUtf8())) {
                messages.append(*message);
            }
        });
        QObject::connect(&socket, &QWebSocket::disconnected, [this]() { closed = true; });
        socket.open(url);
    }

    void send(OpCode opCode, const QJsonObject& data) {
        socket.sendTextMessage(QString::fromUtf8(serializeMessage(opCode, data)));
    }

    std::optional<Message> waitFor(OpCode opCode) {
        std::optional<Message> found;
        waitForCondition([&]() {
            for (const Message& message : std::as_const(messages)) {
                if (message.opCode == opCode) {
                    found = message;
                    return true;
                }
            }
            return false;
        });
        return found;
    }

    // Identifies, answering the challenge if there is one. False if refused.
    bool identify(const QString& password, int eventSubscriptions = EventSubscription::kAll) {
        const std::optional<Message> hello = waitFor(OpCode::Hello);
        if (!hello) {
            return false;
        }
        const std::optional<Hello> helloData = parseHello(hello->data);
        const QString authentication = helloData && helloData->authenticationRequired()
                                           ? computeAuthentication(password, helloData->salt, helloData->challenge)
                                           : QString();
        send(OpCode::Identify, makeIdentifyData(authentication, eventSubscriptions));
        return waitFor(OpCode::Identified).has_value();
    }

    RequestResponse request(const QString& requestType, const QJsonObject& requestData = QJsonObject()) {
        static int nextId = 0;
        const QString requestId = QStringLiteral("raw-%1").arg(++nextId);
        send(OpCode::Request, makeRequestData(requestType, requestId, requestData));
        std::optional<RequestResponse> answer;
        waitForCondition([&]() {
            for (const Message& message : std::as_const(messages)) {
                if (message.opCode != OpCode::RequestResponse) {
                    continue;
                }
                const std::optional<RequestResponse> response = parseRequestResponse(message.data);
                if (response && response->requestId == requestId) {
                    answer = response;
                    return true;
                }
            }
            return false;
        });
        return answer.value_or(RequestResponse());
    }

    QStringList eventTypes() const {
        QStringList types;
        for (const Message& message : messages) {
            if (message.opCode == OpCode::Event) {
                types.append(message.data.value(QStringLiteral("eventType")).toString());
            }
        }
        return types;
    }
};

QJsonObject field(const char* name, const QString& value) {
    QJsonObject data;
    data.insert(QLatin1String(name), value);
    return data;
}

}  // namespace

TEST(FakeObsServerTest, HelloCarriesAChallengeOnlyWithAPassword) {
    FakeObsServer withPassword;
    ASSERT_TRUE(withPassword.start(QStringLiteral("secret")));
    RawSession first(withPassword.url());
    const std::optional<Message> hello = first.waitFor(OpCode::Hello);
    ASSERT_TRUE(hello.has_value());
    EXPECT_TRUE(parseHello(hello->data)->authenticationRequired());

    FakeObsServer withoutPassword;
    ASSERT_TRUE(withoutPassword.start());
    RawSession second(withoutPassword.url());
    const std::optional<Message> openHello = second.waitFor(OpCode::Hello);
    ASSERT_TRUE(openHello.has_value());
    EXPECT_FALSE(parseHello(openHello->data)->authenticationRequired());
}

TEST(FakeObsServerTest, AcceptsTheRightPasswordAndClosesOnTheWrongOne) {
    FakeObsServer server;
    ASSERT_TRUE(server.start(QStringLiteral("secret")));

    RawSession good(server.url());
    EXPECT_TRUE(good.identify(QStringLiteral("secret")));
    EXPECT_EQ(server.identifiedSessionCount(), 1);

    RawSession bad(server.url());
    EXPECT_FALSE(bad.identify(QStringLiteral("guess")));
    ASSERT_TRUE(waitForCondition([&]() { return bad.closed; }));
    EXPECT_EQ(static_cast<int>(bad.socket.closeCode()), CloseCode::kAuthenticationFailed);
}

TEST(FakeObsServerTest, RequestsBeforeIdentifyCloseTheSession) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    RawSession session(server.url());
    ASSERT_TRUE(session.waitFor(OpCode::Hello).has_value());

    session.send(OpCode::Request, makeRequestData(QStringLiteral("GetVersion"), QStringLiteral("1"), QJsonObject()));

    ASSERT_TRUE(waitForCondition([&]() { return session.closed; }));
    EXPECT_EQ(static_cast<int>(session.socket.closeCode()), CloseCode::kNotIdentified);
}

TEST(FakeObsServerTest, ScenesAndInputsComeAndGo) {
    FakeObsServer server;
    server.addScene(QStringLiteral("Scene"));
    ASSERT_TRUE(server.start());
    RawSession session(server.url());
    ASSERT_TRUE(session.identify(QString()));

    EXPECT_TRUE(session.request(QStringLiteral("CreateScene"), field("sceneName", QStringLiteral("Two"))).succeeded);
    EXPECT_EQ(session.request(QStringLiteral("CreateScene"), field("sceneName", QStringLiteral("Two"))).code,
              RequestStatus::kResourceAlreadyExists);

    QJsonObject input = field("sceneName", QStringLiteral("Two"));
    input.insert(QStringLiteral("inputName"), QStringLiteral("Color"));
    input.insert(QStringLiteral("inputKind"), QStringLiteral("color_source_v3"));
    const RequestResponse created = session.request(QStringLiteral("CreateInput"), input);
    ASSERT_TRUE(created.succeeded);
    EXPECT_GT(created.responseData.value(QStringLiteral("sceneItemId")).toInt(), 0);
    EXPECT_EQ(server.sceneItemSources(QStringLiteral("Two")), QStringList{QStringLiteral("Color")});

    const RequestResponse list = session.request(QStringLiteral("GetSceneList"));
    EXPECT_EQ(list.responseData.value(QStringLiteral("scenes")).toArray().size(), 2);

    EXPECT_TRUE(session.request(QStringLiteral("RemoveInput"), field("inputName", QStringLiteral("Color"))).succeeded);
    EXPECT_TRUE(server.sceneItemSources(QStringLiteral("Two")).isEmpty()) << "removing an input removes its items";
    EXPECT_TRUE(session.request(QStringLiteral("RemoveScene"), field("sceneName", QStringLiteral("Two"))).succeeded);
    EXPECT_EQ(server.sceneNames(), QStringList{QStringLiteral("Scene")});
    EXPECT_TRUE(server.inputNames().isEmpty());
}

TEST(FakeObsServerTest, TransformReadsBackLikeOBS33) {
    FakeObsServer server;
    server.addScene(QStringLiteral("Scene"));
    ASSERT_TRUE(server.start());
    RawSession session(server.url());
    ASSERT_TRUE(session.identify(QString()));

    QJsonObject settings;
    settings.insert(QStringLiteral("width"), 1920);
    settings.insert(QStringLiteral("height"), 1080);
    QJsonObject input = field("sceneName", QStringLiteral("Scene"));
    input.insert(QStringLiteral("inputName"), QStringLiteral("Color"));
    input.insert(QStringLiteral("inputKind"), QStringLiteral("color_source_v3"));
    input.insert(QStringLiteral("inputSettings"), settings);
    const int sceneItemId = session.request(QStringLiteral("CreateInput"), input)
                                .responseData.value(QStringLiteral("sceneItemId")).toInt();

    QJsonObject transform;
    transform.insert(QStringLiteral("boundsType"), QStringLiteral("OBS_BOUNDS_SCALE_INNER"));
    transform.insert(QStringLiteral("boundsWidth"), 480);
    transform.insert(QStringLiteral("boundsHeight"), 270);
    QJsonObject set = field("sceneName", QStringLiteral("Scene"));
    set.insert(QStringLiteral("sceneItemId"), sceneItemId);
    set.insert(QStringLiteral("sceneItemTransform"), transform);
    ASSERT_TRUE(session.request(QStringLiteral("SetSceneItemTransform"), set).succeeded);

    QJsonObject get = field("sceneName", QStringLiteral("Scene"));
    get.insert(QStringLiteral("sceneItemId"), sceneItemId);
    const QJsonObject reported =
        session.request(QStringLiteral("GetSceneItemTransform"), get).responseData.value(QStringLiteral("sceneItemTransform")).toObject();
    EXPECT_EQ(reported.value(QStringLiteral("boundsWidth")).toDouble(), 480.0);
    EXPECT_EQ(reported.value(QStringLiteral("boundsHeight")).toDouble(), 270.0);
    // Source size times scale, ignoring the bounds, as real OBS reports it.
    EXPECT_EQ(reported.value(QStringLiteral("width")).toDouble(), 1920.0);
    EXPECT_EQ(reported.value(QStringLiteral("height")).toDouble(), 1080.0);
}

TEST(FakeObsServerTest, SwitchingScenesAnnouncesTheTransitionFirst) {
    FakeObsServer server;
    server.addScene(QStringLiteral("Main"));
    server.addScene(QStringLiteral("Other"));
    ASSERT_TRUE(server.start());
    RawSession session(server.url());
    ASSERT_TRUE(session.identify(QString()));

    ASSERT_TRUE(session.request(QStringLiteral("SetCurrentProgramScene"), field("sceneName", QStringLiteral("Other"))).succeeded);
    ASSERT_TRUE(waitForCondition([&]() { return session.eventTypes().size() == 2; }));
    EXPECT_EQ(session.eventTypes(), (QStringList{QStringLiteral("SceneTransitionStarted"),
                                                 QStringLiteral("CurrentProgramSceneChanged")}));

    // Switching to the scene already on program changes nothing.
    ASSERT_TRUE(session.request(QStringLiteral("SetCurrentProgramScene"), field("sceneName", QStringLiteral("Other"))).succeeded);
    pumpEventLoop(100);
    EXPECT_EQ(session.eventTypes().size(), 2);
}

TEST(FakeObsServerTest, RemovingTheProgramSceneMovesTheProgram) {
    FakeObsServer server;
    server.addScene(QStringLiteral("Main"));
    server.addScene(QStringLiteral("Other"));
    server.setProgramScene(QStringLiteral("Other"));
    ASSERT_TRUE(server.start());
    RawSession session(server.url());
    ASSERT_TRUE(session.identify(QString()));

    EXPECT_TRUE(session.request(QStringLiteral("RemoveScene"), field("sceneName", QStringLiteral("Other"))).succeeded);
    EXPECT_EQ(server.programScene().toStdString(), "Main");
    ASSERT_TRUE(waitForCondition([&]() { return session.eventTypes().contains(QStringLiteral("CurrentProgramSceneChanged")); }));
}

TEST(FakeObsServerTest, ChaptersNeedAHybridMp4Recording) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    RawSession session(server.url());
    ASSERT_TRUE(session.identify(QString()));
    const QJsonObject chapter = field("chapterName", QStringLiteral("One"));

    EXPECT_EQ(session.request(QStringLiteral("CreateRecordChapter"), chapter).code, RequestStatus::kOutputNotRunning);

    ASSERT_TRUE(session.request(QStringLiteral("StartRecord")).succeeded);
    EXPECT_EQ(session.request(QStringLiteral("CreateRecordChapter"), chapter).code,
              RequestStatus::kRequestProcessingFailed);
    ASSERT_TRUE(session.request(QStringLiteral("StopRecord")).succeeded);
    EXPECT_TRUE(server.lastRecordingPath().endsWith(QStringLiteral(".mkv")));

    server.setProfileParameter(QStringLiteral("SimpleOutput"), QStringLiteral("RecFormat2"), QStringLiteral("hybrid_mp4"));
    ASSERT_TRUE(session.request(QStringLiteral("StartRecord")).succeeded);
    EXPECT_TRUE(session.request(QStringLiteral("CreateRecordChapter"), chapter).succeeded);
    const RequestResponse stopped = session.request(QStringLiteral("StopRecord"));
    ASSERT_TRUE(stopped.succeeded);
    EXPECT_TRUE(stopped.responseData.value(QStringLiteral("outputPath")).toString().endsWith(QStringLiteral(".mp4")));
    EXPECT_EQ(server.chapterNames(), QStringList{QStringLiteral("One")});
}

TEST(FakeObsServerTest, RecordingEmitsStateChangesAndReportsATimecode) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    RawSession session(server.url());
    ASSERT_TRUE(session.identify(QString(), EventSubscription::kOutputs));

    ASSERT_TRUE(session.request(QStringLiteral("StartRecord")).succeeded);
    EXPECT_EQ(session.request(QStringLiteral("StartRecord")).code, RequestStatus::kOutputRunning);
    pumpEventLoop(60);
    const RequestResponse status = session.request(QStringLiteral("GetRecordStatus"));
    EXPECT_TRUE(status.responseData.value(QStringLiteral("outputActive")).toBool());
    EXPECT_GE(status.responseData.value(QStringLiteral("outputDuration")).toDouble(), 50.0);
    EXPECT_TRUE(status.responseData.value(QStringLiteral("outputTimecode")).toString().startsWith(QStringLiteral("00:00:00.")));

    ASSERT_TRUE(session.request(QStringLiteral("StopRecord")).succeeded);
    EXPECT_EQ(session.request(QStringLiteral("StopRecord")).code, RequestStatus::kOutputNotRunning);
    ASSERT_TRUE(waitForCondition([&]() { return session.eventTypes().count(QStringLiteral("RecordStateChanged")) == 4; }));
}

TEST(FakeObsServerTest, ScriptedFailuresAndSilence) {
    FakeObsServer server;
    server.failRequests(QStringLiteral("GetVersion"), 702, QStringLiteral("Scripted."));
    server.ignoreRequests(QStringLiteral("GetStats"));
    ASSERT_TRUE(server.start());
    RawSession session(server.url());
    ASSERT_TRUE(session.identify(QString()));

    const RequestResponse failed = session.request(QStringLiteral("GetVersion"));
    EXPECT_FALSE(failed.succeeded);
    EXPECT_EQ(failed.code, 702);
    EXPECT_EQ(failed.comment.toStdString(), "Scripted.");

    EXPECT_EQ(session.request(QStringLiteral("NoSuchRequest")).code, RequestStatus::kUnknownRequestType);

    session.send(OpCode::Request, makeRequestData(QStringLiteral("GetStats"), QStringLiteral("silent"), QJsonObject()));
    ASSERT_TRUE(waitForCondition([&]() { return server.receivedRequestTypes().contains(QStringLiteral("GetStats")); }));
    pumpEventLoop(100);
    for (const Message& message : std::as_const(session.messages)) {
        EXPECT_NE(message.data.value(QStringLiteral("requestId")).toString().toStdString(), "silent");
    }
}

TEST(FakeObsServerTest, ScriptedFailureCanLetTheFirstRequestsThrough) {
    FakeObsServer server;
    server.failRequests(QStringLiteral("GetStreamStatus"), 702, QStringLiteral("Later."), 2);
    ASSERT_TRUE(server.start());
    RawSession session(server.url());
    ASSERT_TRUE(session.identify(QString()));

    EXPECT_TRUE(session.request(QStringLiteral("GetStreamStatus")).succeeded);
    EXPECT_TRUE(session.request(QStringLiteral("GetStreamStatus")).succeeded);
    EXPECT_EQ(session.request(QStringLiteral("GetStreamStatus")).code, 702);
    EXPECT_EQ(session.request(QStringLiteral("GetStreamStatus")).code, 702);
}

TEST(FakeObsServerTest, ProfileParametersReadBackAndUnsetOnesAreNull) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    RawSession session(server.url());
    ASSERT_TRUE(session.identify(QString()));

    QJsonObject set;
    set.insert(QStringLiteral("parameterCategory"), QStringLiteral("SimpleOutput"));
    set.insert(QStringLiteral("parameterName"), QStringLiteral("RecFormat2"));
    set.insert(QStringLiteral("parameterValue"), QStringLiteral("hybrid_mp4"));
    ASSERT_TRUE(session.request(QStringLiteral("SetProfileParameter"), set).succeeded);
    EXPECT_EQ(server.profileParameter(QStringLiteral("SimpleOutput"), QStringLiteral("RecFormat2")).toStdString(), "hybrid_mp4");

    QJsonObject get;
    get.insert(QStringLiteral("parameterCategory"), QStringLiteral("Nope"));
    get.insert(QStringLiteral("parameterName"), QStringLiteral("Missing"));
    const RequestResponse missing = session.request(QStringLiteral("GetProfileParameter"), get);
    ASSERT_TRUE(missing.succeeded);
    EXPECT_TRUE(missing.responseData.value(QStringLiteral("parameterValue")).isNull());
}
