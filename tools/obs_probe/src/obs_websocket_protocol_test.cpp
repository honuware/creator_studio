#include "obs_websocket_protocol.h"

#include <gtest/gtest.h>

using namespace ObsWebSocket;

namespace {

// The Hello in obs-websocket's protocol.md, verbatim.
constexpr char kProtocolExampleHello[] =
    R"({"op":0,"d":{"obsWebSocketVersion":"5.1.0","rpcVersion":1,"authentication":)"
    R"({"challenge":"+IxH4CnCiqpX1rM9scsNynZzbOe4KhDeYcTNS3PDaeY=",)"
    R"("salt":"lM1GncleQOaCu9lT1yeUZhFYnqhsLLP1G5lAGo3ixaI="}}})";

std::string parseFailureReason(const QByteArray& text) {
    QString errorMessage;
    const std::optional<Message> message = parseMessage(text, &errorMessage);
    EXPECT_FALSE(message.has_value());
    return errorMessage.toStdString();
}

}  // namespace

TEST(ObsWebSocketProtocolTest, AuthenticationMatchesAnIndependentImplementation) {
    // Expected value computed with Python's hashlib/base64 from the protocol
    // example's salt and challenge, not with this code.
    const QString authentication = computeAuthentication(
        QStringLiteral("supersecretpassword"),
        QStringLiteral("lM1GncleQOaCu9lT1yeUZhFYnqhsLLP1G5lAGo3ixaI="),
        QStringLiteral("+IxH4CnCiqpX1rM9scsNynZzbOe4KhDeYcTNS3PDaeY="));
    EXPECT_EQ(authentication.toStdString(), "1Ct943GAT+6YQUUX47Ia/ncufilbe6+oD6lY+5kaCu4=");
}

TEST(ObsWebSocketProtocolTest, AuthenticationHashesThePasswordAsUtf8) {
    // Also from Python, with the password encoded as UTF-8.
    const QString authentication = computeAuthentication(
        QString::fromUtf8("p@ss w\xC3\xB6rd"), QStringLiteral("salt"), QStringLiteral("challenge"));
    EXPECT_EQ(authentication.toStdString(), "xC8RmKuXVBa5XE3EYStGF7vIx366qX0K6wvtcqT5KrU=");
}

TEST(ObsWebSocketProtocolTest, ParsesTheProtocolExampleHello) {
    const std::optional<Message> message = parseMessage(QByteArray(kProtocolExampleHello));
    ASSERT_TRUE(message.has_value());
    EXPECT_EQ(message->opCode, OpCode::Hello);

    const std::optional<Hello> hello = parseHello(message->data);
    ASSERT_TRUE(hello.has_value());
    EXPECT_EQ(hello->obsWebSocketVersion.toStdString(), "5.1.0");
    EXPECT_EQ(hello->rpcVersion, 1);
    EXPECT_TRUE(hello->authenticationRequired());
    EXPECT_EQ(hello->challenge.toStdString(), "+IxH4CnCiqpX1rM9scsNynZzbOe4KhDeYcTNS3PDaeY=");
    EXPECT_EQ(hello->salt.toStdString(), "lM1GncleQOaCu9lT1yeUZhFYnqhsLLP1G5lAGo3ixaI=");
}

TEST(ObsWebSocketProtocolTest, SerializedMessagesParseBack) {
    QJsonObject data;
    data.insert(QStringLiteral("anything"), 42);
    const QByteArray text = serializeMessage(OpCode::RequestResponse, data);

    EXPECT_FALSE(text.contains('\n')) << "messages go out compact";
    const std::optional<Message> message = parseMessage(text);
    ASSERT_TRUE(message.has_value());
    EXPECT_EQ(message->opCode, OpCode::RequestResponse);
    EXPECT_EQ(message->data.value(QStringLiteral("anything")).toInt(), 42);
}

TEST(ObsWebSocketProtocolTest, ParseMessageRejectsMalformedInput) {
    EXPECT_NE(parseFailureReason("not json").find("not JSON"), std::string::npos);
    EXPECT_EQ(parseFailureReason("[1,2]"), "not a JSON object");
    EXPECT_EQ(parseFailureReason(R"({"d":{}})"), "no whole-number \"op\" field");
    EXPECT_EQ(parseFailureReason(R"({"op":"0","d":{}})"), "no whole-number \"op\" field");
    EXPECT_EQ(parseFailureReason(R"({"op":1.5,"d":{}})"), "no whole-number \"op\" field");
    EXPECT_EQ(parseFailureReason(R"({"op":4,"d":{}})"), "unknown op code 4");
    EXPECT_EQ(parseFailureReason(R"({"op":0})"), "no \"d\" object");
    EXPECT_EQ(parseFailureReason(R"({"op":0,"d":[]})"), "no \"d\" object");
}

TEST(ObsWebSocketProtocolTest, IdentifyRoundTripsWithAuthentication) {
    const QJsonObject data = makeIdentifyData(QStringLiteral("secret-hash"), EventSubscription::kOutputs);
    const std::optional<Identify> identify = parseIdentify(data);
    ASSERT_TRUE(identify.has_value());
    EXPECT_EQ(identify->rpcVersion, kRpcVersion);
    EXPECT_EQ(identify->authentication.toStdString(), "secret-hash");
    EXPECT_EQ(identify->eventSubscriptions, EventSubscription::kOutputs);
}

TEST(ObsWebSocketProtocolTest, IdentifyWithoutAuthenticationLeavesTheFieldOut) {
    const QJsonObject data = makeIdentifyData(QString(), EventSubscription::kAll);
    EXPECT_FALSE(data.contains(QStringLiteral("authentication")));

    const std::optional<Identify> identify = parseIdentify(data);
    ASSERT_TRUE(identify.has_value());
    EXPECT_TRUE(identify->authentication.isEmpty());
}

TEST(ObsWebSocketProtocolTest, IdentifyDefaultsToAllEventsWhenSubscriptionsAreMissing) {
    QJsonObject data;
    data.insert(QStringLiteral("rpcVersion"), 1);
    const std::optional<Identify> identify = parseIdentify(data);
    ASSERT_TRUE(identify.has_value());
    EXPECT_EQ(identify->eventSubscriptions, EventSubscription::kAll);
}

TEST(ObsWebSocketProtocolTest, ParseIdentifyRejectsBadFields) {
    QString errorMessage;
    EXPECT_FALSE(parseIdentify(QJsonObject(), &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "Identify has no rpcVersion");

    QJsonObject data;
    data.insert(QStringLiteral("rpcVersion"), 1);
    data.insert(QStringLiteral("eventSubscriptions"), QStringLiteral("all"));
    EXPECT_FALSE(parseIdentify(data, &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "eventSubscriptions is not a whole number");
}

TEST(ObsWebSocketProtocolTest, AllEventsIsTheDocumentedValue) {
    // protocol.md: "All: Helper to receive all non-high-volume events" = 2047.
    EXPECT_EQ(EventSubscription::kAll, 2047);
    EXPECT_EQ(EventSubscription::kAll & EventSubscription::kInputVolumeMeters, 0);
}

TEST(ObsWebSocketProtocolTest, RequestRoundTrips) {
    QJsonObject requestData;
    requestData.insert(QStringLiteral("sceneName"), QStringLiteral("Scene 2"));
    const std::optional<Request> request =
        parseRequest(makeRequestData(QStringLiteral("SetCurrentProgramScene"), QStringLiteral("7"), requestData));
    ASSERT_TRUE(request.has_value());
    EXPECT_EQ(request->requestType.toStdString(), "SetCurrentProgramScene");
    EXPECT_EQ(request->requestId.toStdString(), "7");
    EXPECT_EQ(request->requestData.value(QStringLiteral("sceneName")).toString().toStdString(), "Scene 2");
}

TEST(ObsWebSocketProtocolTest, RequestWithoutDataLeavesTheFieldOut) {
    const QJsonObject data = makeRequestData(QStringLiteral("GetVersion"), QStringLiteral("1"), QJsonObject());
    EXPECT_FALSE(data.contains(QStringLiteral("requestData")));

    QString errorMessage;
    EXPECT_FALSE(parseRequest(QJsonObject(), &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "Request needs a requestType and a requestId");
}

TEST(ObsWebSocketProtocolTest, HelloRoundTripsWithAndWithoutAuthentication) {
    const std::optional<Hello> withPassword =
        parseHello(makeHelloData(QStringLiteral("5.7.0"), QStringLiteral("c"), QStringLiteral("s")));
    ASSERT_TRUE(withPassword.has_value());
    EXPECT_TRUE(withPassword->authenticationRequired());
    EXPECT_EQ(withPassword->challenge.toStdString(), "c");
    EXPECT_EQ(withPassword->salt.toStdString(), "s");

    const std::optional<Hello> withoutPassword =
        parseHello(makeHelloData(QStringLiteral("5.7.0"), QString(), QString()));
    ASSERT_TRUE(withoutPassword.has_value());
    EXPECT_FALSE(withoutPassword->authenticationRequired());
    EXPECT_EQ(withoutPassword->obsWebSocketVersion.toStdString(), "5.7.0");
    EXPECT_EQ(withoutPassword->rpcVersion, kRpcVersion);
}

TEST(ObsWebSocketProtocolTest, ParseHelloRejectsIncompleteData) {
    QString errorMessage;
    EXPECT_FALSE(parseHello(QJsonObject(), &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "Hello has no rpcVersion");

    QJsonObject challengeOnly;
    challengeOnly.insert(QStringLiteral("challenge"), QStringLiteral("c"));
    QJsonObject data;
    data.insert(QStringLiteral("rpcVersion"), 1);
    data.insert(QStringLiteral("authentication"), challengeOnly);
    EXPECT_FALSE(parseHello(data, &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "Hello's authentication needs both a challenge and a salt");
}

TEST(ObsWebSocketProtocolTest, SuccessfulResponseRoundTrips) {
    RequestResponse original;
    original.requestType = QStringLiteral("GetVersion");
    original.requestId = QStringLiteral("3");
    original.succeeded = true;
    original.code = RequestStatus::kSuccess;
    original.responseData.insert(QStringLiteral("obsVersion"), QStringLiteral("33.0.0"));

    const std::optional<RequestResponse> response = parseRequestResponse(makeRequestResponseData(original));
    ASSERT_TRUE(response.has_value());
    EXPECT_EQ(response->requestType.toStdString(), "GetVersion");
    EXPECT_EQ(response->requestId.toStdString(), "3");
    EXPECT_TRUE(response->succeeded);
    EXPECT_EQ(response->code, RequestStatus::kSuccess);
    EXPECT_TRUE(response->comment.isEmpty());
    EXPECT_EQ(response->responseData.value(QStringLiteral("obsVersion")).toString().toStdString(), "33.0.0");
}

TEST(ObsWebSocketProtocolTest, FailedResponseKeepsCodeAndComment) {
    RequestResponse original;
    original.requestType = QStringLiteral("RemoveScene");
    original.requestId = QStringLiteral("4");
    original.code = RequestStatus::kResourceNotFound;
    original.comment = QStringLiteral("No scene was found.");

    const std::optional<RequestResponse> response = parseRequestResponse(makeRequestResponseData(original));
    ASSERT_TRUE(response.has_value());
    EXPECT_FALSE(response->succeeded);
    EXPECT_EQ(response->code, RequestStatus::kResourceNotFound);
    EXPECT_EQ(describeFailure(*response).toStdString(), "code 600: No scene was found.");
}

TEST(ObsWebSocketProtocolTest, ParseRequestResponseRejectsIncompleteData) {
    QString errorMessage;
    EXPECT_FALSE(parseRequestResponse(QJsonObject(), &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "RequestResponse has no requestId");

    QJsonObject data;
    data.insert(QStringLiteral("requestId"), QStringLiteral("1"));
    EXPECT_FALSE(parseRequestResponse(data, &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "RequestResponse has no requestStatus");

    QJsonObject status;
    status.insert(QStringLiteral("result"), QStringLiteral("yes"));
    status.insert(QStringLiteral("code"), 100);
    data.insert(QStringLiteral("requestStatus"), status);
    EXPECT_FALSE(parseRequestResponse(data, &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "requestStatus needs a boolean result and a numeric code");
}

TEST(ObsWebSocketProtocolTest, EventRoundTrips) {
    Event original;
    original.eventType = QStringLiteral("CurrentProgramSceneChanged");
    original.eventIntent = EventSubscription::kScenes;
    original.eventData.insert(QStringLiteral("sceneName"), QStringLiteral("Scene 2"));

    const std::optional<Event> event = parseEvent(makeEventData(original));
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(event->eventType.toStdString(), "CurrentProgramSceneChanged");
    EXPECT_EQ(event->eventIntent, EventSubscription::kScenes);
    EXPECT_EQ(event->eventData.value(QStringLiteral("sceneName")).toString().toStdString(), "Scene 2");

    QString errorMessage;
    EXPECT_FALSE(parseEvent(QJsonObject(), &errorMessage).has_value());
    EXPECT_EQ(errorMessage.toStdString(), "Event has no eventType");
}

TEST(ObsWebSocketProtocolTest, IdentifiedCarriesTheNegotiatedVersion) {
    const QJsonObject data = makeIdentifiedData(1);
    EXPECT_EQ(data.value(QStringLiteral("negotiatedRpcVersion")).toInt(), 1);
}

TEST(ObsWebSocketProtocolTest, CloseCodesAreDescribedForPeople) {
    EXPECT_EQ(describeCloseCode(CloseCode::kAuthenticationFailed).toStdString(),
              "4009 (authentication failed: wrong password)");
    EXPECT_EQ(describeCloseCode(1006).toStdString(), "1006 (the connection dropped)");
    EXPECT_EQ(describeCloseCode(4999).toStdString(), "4999");
}

TEST(ObsWebSocketProtocolTest, FailureWithoutCommentShowsTheCode) {
    RequestResponse response;
    response.code = RequestStatus::kUnknownRequestType;
    EXPECT_EQ(describeFailure(response).toStdString(), "code 204");
}
