#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>

#include <optional>

// The obs-websocket 5 wire protocol as plain functions: building and reading
// each message, and the authentication string. Nothing here owns a socket or
// needs an event loop, so every rule is testable on its own.
//
// Both directions are here. The client half is what the probe (and later the
// creator app's ObsClient) sends and reads; the server half is what
// FakeObsServer uses to stand in for OBS in tests.
//
// Reference: docs/generated/protocol.md in github.com/obsproject/obs-websocket.
namespace ObsWebSocket {

// The only RPC version obs-websocket 5 has ever shipped.
inline constexpr int kRpcVersion = 1;

enum class OpCode {
    Hello = 0,
    Identify = 1,
    Identified = 2,
    Reidentify = 3,
    Event = 5,
    Request = 6,
    RequestResponse = 7,
    RequestBatch = 8,
    RequestBatchResponse = 9,
};

// Bit flags for Identify's eventSubscriptions. kAll leaves out the high-volume
// categories (volume meters fire many times a second), which a client has to
// ask for one by one.
namespace EventSubscription {
inline constexpr int kGeneral = 1 << 0;
inline constexpr int kConfig = 1 << 1;
inline constexpr int kScenes = 1 << 2;
inline constexpr int kInputs = 1 << 3;
inline constexpr int kTransitions = 1 << 4;
inline constexpr int kFilters = 1 << 5;
inline constexpr int kOutputs = 1 << 6;
inline constexpr int kSceneItems = 1 << 7;
inline constexpr int kMediaInputs = 1 << 8;
inline constexpr int kVendors = 1 << 9;
inline constexpr int kUi = 1 << 10;
inline constexpr int kAll = kGeneral | kConfig | kScenes | kInputs | kTransitions | kFilters |
                            kOutputs | kSceneItems | kMediaInputs | kVendors | kUi;
inline constexpr int kInputVolumeMeters = 1 << 16;
inline constexpr int kInputActiveStateChanged = 1 << 17;
inline constexpr int kInputShowStateChanged = 1 << 18;
inline constexpr int kSceneItemTransformChanged = 1 << 19;
}  // namespace EventSubscription

// The WebSocket close codes obs-websocket uses when it ends a session.
namespace CloseCode {
inline constexpr int kUnknownReason = 4000;
inline constexpr int kMessageDecodeError = 4002;
inline constexpr int kMissingDataField = 4003;
inline constexpr int kInvalidDataFieldType = 4004;
inline constexpr int kInvalidDataFieldValue = 4005;
inline constexpr int kUnknownOpCode = 4006;
inline constexpr int kNotIdentified = 4007;
inline constexpr int kAlreadyIdentified = 4008;
inline constexpr int kAuthenticationFailed = 4009;
inline constexpr int kUnsupportedRpcVersion = 4010;
inline constexpr int kSessionInvalidated = 4011;
inline constexpr int kUnsupportedFeature = 4012;
}  // namespace CloseCode

// The request status codes this code uses by name. Every failure also carries
// a comment from OBS, which is what gets shown.
namespace RequestStatus {
inline constexpr int kSuccess = 100;
inline constexpr int kUnknownRequestType = 204;
inline constexpr int kMissingRequestField = 300;
inline constexpr int kOutputRunning = 500;
inline constexpr int kOutputNotRunning = 501;
inline constexpr int kResourceNotFound = 600;
inline constexpr int kResourceAlreadyExists = 601;
inline constexpr int kRequestProcessingFailed = 702;
}  // namespace RequestStatus

struct Message {
    OpCode opCode = OpCode::Hello;
    QJsonObject data;
};

struct Hello {
    QString obsWebSocketVersion;
    int rpcVersion = 0;
    // Both empty when the server has authentication turned off.
    QString challenge;
    QString salt;

    bool authenticationRequired() const { return !challenge.isEmpty(); }
};

struct Identify {
    int rpcVersion = 0;
    // Empty when the client sent none.
    QString authentication;
    int eventSubscriptions = EventSubscription::kAll;
};

struct Request {
    QString requestType;
    QString requestId;
    QJsonObject requestData;
};

struct RequestResponse {
    QString requestType;
    QString requestId;
    bool succeeded = false;
    int code = 0;
    // OBS only sends a comment with a failure.
    QString comment;
    QJsonObject responseData;
};

struct Event {
    QString eventType;
    int eventIntent = 0;
    QJsonObject eventData;
};

// base64(sha256(base64(sha256(password + salt)) + challenge)), with the
// password taken as UTF-8. This is the string Identify carries when Hello
// asked for authentication.
QString computeAuthentication(const QString& password, const QString& salt, const QString& challenge);

// One message as compact JSON text: {"op": <code>, "d": {...}}.
QByteArray serializeMessage(OpCode opCode, const QJsonObject& data);

// Nullopt, with the reason, for anything that is not {"op": <known code>, "d": {...}}.
std::optional<Message> parseMessage(const QByteArray& text, QString* errorMessage = nullptr);

// --- Client to server ---------------------------------------------------------

// An empty authentication leaves the field out, which is what a server with
// authentication turned off expects.
QJsonObject makeIdentifyData(const QString& authentication, int eventSubscriptions);

// Empty requestData is left out, as the protocol allows.
QJsonObject makeRequestData(const QString& requestType, const QString& requestId,
                            const QJsonObject& requestData);

std::optional<Hello> parseHello(const QJsonObject& data, QString* errorMessage = nullptr);
std::optional<RequestResponse> parseRequestResponse(const QJsonObject& data,
                                                    QString* errorMessage = nullptr);
std::optional<Event> parseEvent(const QJsonObject& data, QString* errorMessage = nullptr);

// --- Server to client ---------------------------------------------------------

// Empty challenge and salt mean "authentication off" and leave the object out.
QJsonObject makeHelloData(const QString& obsWebSocketVersion, const QString& challenge,
                          const QString& salt);
QJsonObject makeIdentifiedData(int negotiatedRpcVersion);
QJsonObject makeRequestResponseData(const RequestResponse& response);
QJsonObject makeEventData(const Event& event);

std::optional<Identify> parseIdentify(const QJsonObject& data, QString* errorMessage = nullptr);
std::optional<Request> parseRequest(const QJsonObject& data, QString* errorMessage = nullptr);

// --- Text for people ----------------------------------------------------------

// "4009 (authentication failed: wrong password)" and the like.
QString describeCloseCode(int closeCode);

// "code 600: No source was found by the name of `x`."
QString describeFailure(const RequestResponse& response);

}  // namespace ObsWebSocket
