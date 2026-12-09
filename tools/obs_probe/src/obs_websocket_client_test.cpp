#include "obs_websocket_client.h"

#include <QHostAddress>
#include <QTcpServer>
#include <gtest/gtest.h>

#include <optional>

#include "fake_obs_server.h"
#include "test_wait.h"

using namespace ObsWebSocket;

namespace {

struct SessionRecord {
    bool identified = false;
    std::optional<QString> endReason;
    QList<Event> events;
};

void watch(ObsWebSocketClient& client, SessionRecord& record) {
    QObject::connect(&client, &ObsWebSocketClient::identified, [&record]() { record.identified = true; });
    QObject::connect(&client, &ObsWebSocketClient::sessionEnded,
                     [&record](const QString& reason) { record.endReason = reason; });
    QObject::connect(&client, &ObsWebSocketClient::eventReceived,
                     [&record](const Event& event) { record.events.append(event); });
}

// A port with nothing listening on it: bind one, then let it go.
quint16 closedPort() {
    QTcpServer probe;
    probe.listen(QHostAddress::LocalHost, 0);
    const quint16 port = probe.serverPort();
    probe.close();
    return port;
}

}  // namespace

TEST(ObsWebSocketClientTest, IdentifiesWithThePassword) {
    FakeObsServer server;
    ASSERT_TRUE(server.start(QStringLiteral("let-me-in")));
    ObsWebSocketClient client;
    SessionRecord record;
    watch(client, record);

    client.open(server.url(), QStringLiteral("let-me-in"), EventSubscription::kScenes | EventSubscription::kOutputs);

    ASSERT_TRUE(waitForCondition([&]() { return record.identified; }));
    EXPECT_TRUE(client.isIdentified());
    EXPECT_EQ(client.negotiatedRpcVersion(), kRpcVersion);
    EXPECT_EQ(client.hello().obsWebSocketVersion.toStdString(), "5.7.0");
    EXPECT_EQ(server.identifiedSessionCount(), 1);
    EXPECT_EQ(server.lastEventSubscriptions(), EventSubscription::kScenes | EventSubscription::kOutputs);
}

TEST(ObsWebSocketClientTest, IdentifiesWithoutAPasswordWhenNoneIsAsked) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    ObsWebSocketClient client;
    SessionRecord record;
    watch(client, record);

    client.open(server.url(), QString(), EventSubscription::kAll);

    ASSERT_TRUE(waitForCondition([&]() { return record.identified; }));
    EXPECT_FALSE(client.hello().authenticationRequired());
}

TEST(ObsWebSocketClientTest, WrongPasswordEndsTheSessionWithOBSsReason) {
    FakeObsServer server;
    ASSERT_TRUE(server.start(QStringLiteral("right")));
    ObsWebSocketClient client;
    SessionRecord record;
    watch(client, record);

    client.open(server.url(), QStringLiteral("wrong"), EventSubscription::kAll);

    ASSERT_TRUE(waitForCondition([&]() { return record.endReason.has_value(); }));
    EXPECT_FALSE(record.identified);
    EXPECT_TRUE(record.endReason->contains(QStringLiteral("4009"))) << record.endReason->toStdString();
    EXPECT_TRUE(record.endReason->contains(QStringLiteral("wrong password"))) << record.endReason->toStdString();
}

TEST(ObsWebSocketClientTest, MissingPasswordIsExplained) {
    FakeObsServer server;
    ASSERT_TRUE(server.start(QStringLiteral("right")));
    ObsWebSocketClient client;
    SessionRecord record;
    watch(client, record);

    client.open(server.url(), QString(), EventSubscription::kAll);

    ASSERT_TRUE(waitForCondition([&]() { return record.endReason.has_value(); }));
    EXPECT_TRUE(record.endReason->contains(QStringLiteral("OBS_WEBSOCKET_PASSWORD"))) << record.endReason->toStdString();
}

TEST(ObsWebSocketClientTest, RefusedConnectionIsExplained) {
    ObsWebSocketClient client;
    SessionRecord record;
    watch(client, record);

    QUrl url;
    url.setScheme(QStringLiteral("ws"));
    url.setHost(QStringLiteral("127.0.0.1"));
    url.setPort(closedPort());
    client.open(url, QString(), EventSubscription::kAll);

    ASSERT_TRUE(waitForCondition([&]() { return record.endReason.has_value(); }, 10000));
    EXPECT_FALSE(record.identified);
    // Windows reports the socket closing before the error; the reason must
    // still be the refusal, not "closed: 1000 (normal close)".
    EXPECT_TRUE(record.endReason->contains(QStringLiteral("cannot talk to OBS"))) << record.endReason->toStdString();
    EXPECT_TRUE(record.endReason->contains(QStringLiteral("Enable WebSocket server"))) << record.endReason->toStdString();
    EXPECT_FALSE(record.endReason->contains(QStringLiteral("normal close"))) << record.endReason->toStdString();
}

TEST(ObsWebSocketClientTest, RequestReturnsTheResponseData) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    ObsWebSocketClient client;
    SessionRecord record;
    watch(client, record);
    client.open(server.url(), QString(), EventSubscription::kAll);
    ASSERT_TRUE(waitForCondition([&]() { return record.identified; }));

    std::optional<RequestResponse> answer;
    const QString requestId = client.sendRequest(QStringLiteral("GetVersion"), QJsonObject(),
                                                 [&answer](const RequestResponse& response) { answer = response; });

    ASSERT_TRUE(waitForCondition([&]() { return answer.has_value(); }));
    EXPECT_TRUE(answer->succeeded);
    EXPECT_EQ(answer->requestId.toStdString(), requestId.toStdString());
    EXPECT_EQ(answer->requestType.toStdString(), "GetVersion");
    EXPECT_EQ(answer->responseData.value(QStringLiteral("obsVersion")).toString().toStdString(), "33.0.0");
}

TEST(ObsWebSocketClientTest, FailedRequestCarriesCodeAndComment) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    ObsWebSocketClient client;
    SessionRecord record;
    watch(client, record);
    client.open(server.url(), QString(), EventSubscription::kAll);
    ASSERT_TRUE(waitForCondition([&]() { return record.identified; }));

    std::optional<RequestResponse> answer;
    QJsonObject data;
    data.insert(QStringLiteral("sceneName"), QStringLiteral("No Such Scene"));
    client.sendRequest(QStringLiteral("RemoveScene"), data, [&answer](const RequestResponse& response) { answer = response; });

    ASSERT_TRUE(waitForCondition([&]() { return answer.has_value(); }));
    EXPECT_FALSE(answer->succeeded);
    EXPECT_EQ(answer->code, RequestStatus::kResourceNotFound);
    EXPECT_TRUE(answer->comment.contains(QStringLiteral("No Such Scene")));
}

TEST(ObsWebSocketClientTest, EventsArrive) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    ObsWebSocketClient client;
    SessionRecord record;
    watch(client, record);
    client.open(server.url(), QString(), EventSubscription::kScenes);
    ASSERT_TRUE(waitForCondition([&]() { return record.identified; }));

    QJsonObject data;
    data.insert(QStringLiteral("sceneName"), QStringLiteral("Scene 2"));
    server.sendEvent(QStringLiteral("CurrentProgramSceneChanged"), EventSubscription::kScenes, data);
    // Not subscribed, so never delivered.
    server.sendEvent(QStringLiteral("RecordStateChanged"), EventSubscription::kOutputs);

    ASSERT_TRUE(waitForCondition([&]() { return !record.events.isEmpty(); }));
    pumpEventLoop(100);
    ASSERT_EQ(record.events.size(), 1);
    EXPECT_EQ(record.events.first().eventType.toStdString(), "CurrentProgramSceneChanged");
    EXPECT_EQ(record.events.first().eventData.value(QStringLiteral("sceneName")).toString().toStdString(), "Scene 2");
}

TEST(ObsWebSocketClientTest, RequestWithoutAnAnswerTimesOut) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    server.ignoreRequests(QStringLiteral("GetVersion"));
    ObsWebSocketClient client;
    client.setRequestTimeoutMilliseconds(200);
    SessionRecord record;
    watch(client, record);
    client.open(server.url(), QString(), EventSubscription::kAll);
    ASSERT_TRUE(waitForCondition([&]() { return record.identified; }));

    std::optional<RequestResponse> answer;
    client.sendRequest(QStringLiteral("GetVersion"), QJsonObject(), [&answer](const RequestResponse& response) { answer = response; });

    ASSERT_TRUE(waitForCondition([&]() { return answer.has_value(); }));
    EXPECT_FALSE(answer->succeeded);
    EXPECT_EQ(answer->code, 0);
    EXPECT_TRUE(answer->comment.contains(QStringLiteral("within 200 ms"))) << answer->comment.toStdString();
    EXPECT_FALSE(record.endReason.has_value()) << "a slow request does not end the session";
}

TEST(ObsWebSocketClientTest, PendingRequestsFailWhenOBSCloses) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    server.ignoreRequests(QStringLiteral("GetVersion"));
    ObsWebSocketClient client;
    SessionRecord record;
    watch(client, record);
    client.open(server.url(), QString(), EventSubscription::kAll);
    ASSERT_TRUE(waitForCondition([&]() { return record.identified; }));

    std::optional<RequestResponse> answer;
    client.sendRequest(QStringLiteral("GetVersion"), QJsonObject(), [&answer](const RequestResponse& response) { answer = response; });
    ASSERT_TRUE(waitForCondition([&]() { return server.receivedRequestTypes().contains(QStringLiteral("GetVersion")); }));
    server.closeSessions(1001, QStringLiteral("OBS is shutting down."));

    ASSERT_TRUE(waitForCondition([&]() { return answer.has_value() && record.endReason.has_value(); }));
    EXPECT_FALSE(answer->succeeded);
    EXPECT_TRUE(answer->comment.contains(QStringLiteral("session with OBS ended"))) << answer->comment.toStdString();
    EXPECT_TRUE(record.endReason->contains(QStringLiteral("1001"))) << record.endReason->toStdString();
}

TEST(ObsWebSocketClientTest, RequestsBeforeIdentifyingFailWithoutBeingSent) {
    ObsWebSocketClient client;
    std::optional<RequestResponse> answer;
    client.sendRequest(QStringLiteral("GetVersion"), QJsonObject(), [&answer](const RequestResponse& response) { answer = response; });

    EXPECT_FALSE(answer.has_value()) << "the handler never runs inside sendRequest";
    ASSERT_TRUE(waitForCondition([&]() { return answer.has_value(); }));
    EXPECT_FALSE(answer->succeeded);
    EXPECT_EQ(answer->comment.toStdString(), "not identified with OBS yet");
}

TEST(ObsWebSocketClientTest, CloseEndsTheSessionOnce) {
    FakeObsServer server;
    ASSERT_TRUE(server.start());
    ObsWebSocketClient client;
    int endCount = 0;
    std::optional<QString> endReason;
    bool identified = false;
    QObject::connect(&client, &ObsWebSocketClient::identified, [&identified]() { identified = true; });
    QObject::connect(&client, &ObsWebSocketClient::sessionEnded, [&](const QString& reason) {
        ++endCount;
        endReason = reason;
    });
    client.open(server.url(), QString(), EventSubscription::kAll);
    ASSERT_TRUE(waitForCondition([&]() { return identified; }));

    client.close();

    ASSERT_TRUE(waitForCondition([&]() { return endCount > 0; }));
    pumpEventLoop(100);
    EXPECT_EQ(endCount, 1);
    EXPECT_EQ(endReason->toStdString(), "closed");
    EXPECT_FALSE(client.isIdentified());

    std::optional<RequestResponse> answer;
    client.sendRequest(QStringLiteral("GetVersion"), QJsonObject(), [&answer](const RequestResponse& response) { answer = response; });
    ASSERT_TRUE(waitForCondition([&]() { return answer.has_value(); }));
    EXPECT_EQ(answer->comment.toStdString(), "the session with OBS has ended");
}
