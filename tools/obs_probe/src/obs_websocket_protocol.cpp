#include "obs_websocket_protocol.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>

namespace ObsWebSocket {

namespace {

QByteArray sha256Base64(const QByteArray& input) {
    return QCryptographicHash::hash(input, QCryptographicHash::Sha256).toBase64();
}

void setError(QString* errorMessage, const QString& message) {
    if (errorMessage) {
        *errorMessage = message;
    }
}

bool isKnownOpCode(int value) {
    switch (static_cast<OpCode>(value)) {
    case OpCode::Hello:
    case OpCode::Identify:
    case OpCode::Identified:
    case OpCode::Reidentify:
    case OpCode::Event:
    case OpCode::Request:
    case OpCode::RequestResponse:
    case OpCode::RequestBatch:
    case OpCode::RequestBatchResponse:
        return true;
    }
    return false;
}

// A JSON number that holds a whole value; QJsonValue::toInt returns the
// fallback for 1.5, which is exactly the rejection wanted here.
std::optional<int> wholeNumber(const QJsonValue& value) {
    if (!value.isDouble()) {
        return std::nullopt;
    }
    constexpr int kNotWhole = -2147483647;
    const int number = value.toInt(kNotWhole);
    if (number == kNotWhole) {
        return std::nullopt;
    }
    return number;
}

}  // namespace

QString computeAuthentication(const QString& password, const QString& salt, const QString& challenge) {
    const QByteArray secret = sha256Base64(password.toUtf8() + salt.toUtf8());
    return QString::fromLatin1(sha256Base64(secret + challenge.toUtf8()));
}

QByteArray serializeMessage(OpCode opCode, const QJsonObject& data) {
    QJsonObject message;
    message.insert(QStringLiteral("op"), static_cast<int>(opCode));
    message.insert(QStringLiteral("d"), data);
    return QJsonDocument(message).toJson(QJsonDocument::Compact);
}

std::optional<Message> parseMessage(const QByteArray& text, QString* errorMessage) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(text, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        setError(errorMessage, QStringLiteral("not JSON (%1)").arg(parseError.errorString()));
        return std::nullopt;
    }
    if (!document.isObject()) {
        setError(errorMessage, QStringLiteral("not a JSON object"));
        return std::nullopt;
    }

    const QJsonObject root = document.object();
    const std::optional<int> opCode = wholeNumber(root.value(QStringLiteral("op")));
    if (!opCode) {
        setError(errorMessage, QStringLiteral("no whole-number \"op\" field"));
        return std::nullopt;
    }
    if (!isKnownOpCode(*opCode)) {
        setError(errorMessage, QStringLiteral("unknown op code %1").arg(*opCode));
        return std::nullopt;
    }
    const QJsonValue data = root.value(QStringLiteral("d"));
    if (!data.isObject()) {
        setError(errorMessage, QStringLiteral("no \"d\" object"));
        return std::nullopt;
    }
    return Message{static_cast<OpCode>(*opCode), data.toObject()};
}

QJsonObject makeIdentifyData(const QString& authentication, int eventSubscriptions) {
    QJsonObject data;
    data.insert(QStringLiteral("rpcVersion"), kRpcVersion);
    if (!authentication.isEmpty()) {
        data.insert(QStringLiteral("authentication"), authentication);
    }
    data.insert(QStringLiteral("eventSubscriptions"), eventSubscriptions);
    return data;
}

QJsonObject makeRequestData(const QString& requestType, const QString& requestId,
                            const QJsonObject& requestData) {
    QJsonObject data;
    data.insert(QStringLiteral("requestType"), requestType);
    data.insert(QStringLiteral("requestId"), requestId);
    if (!requestData.isEmpty()) {
        data.insert(QStringLiteral("requestData"), requestData);
    }
    return data;
}

std::optional<Hello> parseHello(const QJsonObject& data, QString* errorMessage) {
    const std::optional<int> rpcVersion = wholeNumber(data.value(QStringLiteral("rpcVersion")));
    if (!rpcVersion) {
        setError(errorMessage, QStringLiteral("Hello has no rpcVersion"));
        return std::nullopt;
    }

    Hello hello;
    hello.obsWebSocketVersion = data.value(QStringLiteral("obsWebSocketVersion")).toString();
    hello.rpcVersion = *rpcVersion;

    const QJsonValue authentication = data.value(QStringLiteral("authentication"));
    if (authentication.isObject()) {
        const QJsonObject challengeAndSalt = authentication.toObject();
        hello.challenge = challengeAndSalt.value(QStringLiteral("challenge")).toString();
        hello.salt = challengeAndSalt.value(QStringLiteral("salt")).toString();
        if (hello.challenge.isEmpty() || hello.salt.isEmpty()) {
            setError(errorMessage, QStringLiteral("Hello's authentication needs both a challenge and a salt"));
            return std::nullopt;
        }
    }
    return hello;
}

std::optional<RequestResponse> parseRequestResponse(const QJsonObject& data, QString* errorMessage) {
    RequestResponse response;
    response.requestType = data.value(QStringLiteral("requestType")).toString();
    response.requestId = data.value(QStringLiteral("requestId")).toString();
    if (response.requestId.isEmpty()) {
        setError(errorMessage, QStringLiteral("RequestResponse has no requestId"));
        return std::nullopt;
    }

    const QJsonValue status = data.value(QStringLiteral("requestStatus"));
    if (!status.isObject()) {
        setError(errorMessage, QStringLiteral("RequestResponse has no requestStatus"));
        return std::nullopt;
    }
    const QJsonObject statusObject = status.toObject();
    const QJsonValue result = statusObject.value(QStringLiteral("result"));
    const std::optional<int> code = wholeNumber(statusObject.value(QStringLiteral("code")));
    if (!result.isBool() || !code) {
        setError(errorMessage, QStringLiteral("requestStatus needs a boolean result and a numeric code"));
        return std::nullopt;
    }
    response.succeeded = result.toBool();
    response.code = *code;
    response.comment = statusObject.value(QStringLiteral("comment")).toString();
    response.responseData = data.value(QStringLiteral("responseData")).toObject();
    return response;
}

std::optional<Event> parseEvent(const QJsonObject& data, QString* errorMessage) {
    Event event;
    event.eventType = data.value(QStringLiteral("eventType")).toString();
    if (event.eventType.isEmpty()) {
        setError(errorMessage, QStringLiteral("Event has no eventType"));
        return std::nullopt;
    }
    event.eventIntent = data.value(QStringLiteral("eventIntent")).toInt();
    event.eventData = data.value(QStringLiteral("eventData")).toObject();
    return event;
}

QJsonObject makeHelloData(const QString& obsWebSocketVersion, const QString& challenge,
                          const QString& salt) {
    QJsonObject data;
    data.insert(QStringLiteral("obsWebSocketVersion"), obsWebSocketVersion);
    data.insert(QStringLiteral("rpcVersion"), kRpcVersion);
    if (!challenge.isEmpty() || !salt.isEmpty()) {
        QJsonObject authentication;
        authentication.insert(QStringLiteral("challenge"), challenge);
        authentication.insert(QStringLiteral("salt"), salt);
        data.insert(QStringLiteral("authentication"), authentication);
    }
    return data;
}

QJsonObject makeIdentifiedData(int negotiatedRpcVersion) {
    QJsonObject data;
    data.insert(QStringLiteral("negotiatedRpcVersion"), negotiatedRpcVersion);
    return data;
}

QJsonObject makeRequestResponseData(const RequestResponse& response) {
    QJsonObject status;
    status.insert(QStringLiteral("result"), response.succeeded);
    status.insert(QStringLiteral("code"), response.code);
    if (!response.comment.isEmpty()) {
        status.insert(QStringLiteral("comment"), response.comment);
    }

    QJsonObject data;
    data.insert(QStringLiteral("requestType"), response.requestType);
    data.insert(QStringLiteral("requestId"), response.requestId);
    data.insert(QStringLiteral("requestStatus"), status);
    if (!response.responseData.isEmpty()) {
        data.insert(QStringLiteral("responseData"), response.responseData);
    }
    return data;
}

QJsonObject makeEventData(const Event& event) {
    QJsonObject data;
    data.insert(QStringLiteral("eventType"), event.eventType);
    data.insert(QStringLiteral("eventIntent"), event.eventIntent);
    if (!event.eventData.isEmpty()) {
        data.insert(QStringLiteral("eventData"), event.eventData);
    }
    return data;
}

std::optional<Identify> parseIdentify(const QJsonObject& data, QString* errorMessage) {
    const std::optional<int> rpcVersion = wholeNumber(data.value(QStringLiteral("rpcVersion")));
    if (!rpcVersion) {
        setError(errorMessage, QStringLiteral("Identify has no rpcVersion"));
        return std::nullopt;
    }

    Identify identify;
    identify.rpcVersion = *rpcVersion;
    identify.authentication = data.value(QStringLiteral("authentication")).toString();
    const QJsonValue subscriptions = data.value(QStringLiteral("eventSubscriptions"));
    if (!subscriptions.isUndefined()) {
        const std::optional<int> subscriptionBits = wholeNumber(subscriptions);
        if (!subscriptionBits) {
            setError(errorMessage, QStringLiteral("eventSubscriptions is not a whole number"));
            return std::nullopt;
        }
        identify.eventSubscriptions = *subscriptionBits;
    }
    return identify;
}

std::optional<Request> parseRequest(const QJsonObject& data, QString* errorMessage) {
    Request request;
    request.requestType = data.value(QStringLiteral("requestType")).toString();
    request.requestId = data.value(QStringLiteral("requestId")).toString();
    if (request.requestType.isEmpty() || request.requestId.isEmpty()) {
        setError(errorMessage, QStringLiteral("Request needs a requestType and a requestId"));
        return std::nullopt;
    }
    request.requestData = data.value(QStringLiteral("requestData")).toObject();
    return request;
}

QString describeCloseCode(int closeCode) {
    QString meaning;
    switch (closeCode) {
    case 1000: meaning = QStringLiteral("normal close"); break;
    case 1001: meaning = QStringLiteral("OBS is shutting down"); break;
    case 1006: meaning = QStringLiteral("the connection dropped"); break;
    case CloseCode::kUnknownReason: meaning = QStringLiteral("unknown reason"); break;
    case CloseCode::kMessageDecodeError: meaning = QStringLiteral("OBS could not decode a message"); break;
    case CloseCode::kMissingDataField: meaning = QStringLiteral("a message was missing a field"); break;
    case CloseCode::kInvalidDataFieldType: meaning = QStringLiteral("a message field had the wrong type"); break;
    case CloseCode::kInvalidDataFieldValue: meaning = QStringLiteral("a message field had a bad value"); break;
    case CloseCode::kUnknownOpCode: meaning = QStringLiteral("unknown op code"); break;
    case CloseCode::kNotIdentified: meaning = QStringLiteral("sent a message before identifying"); break;
    case CloseCode::kAlreadyIdentified: meaning = QStringLiteral("identified twice"); break;
    case CloseCode::kAuthenticationFailed: meaning = QStringLiteral("authentication failed: wrong password"); break;
    case CloseCode::kUnsupportedRpcVersion: meaning = QStringLiteral("unsupported RPC version"); break;
    case CloseCode::kSessionInvalidated: meaning = QStringLiteral("the session was invalidated"); break;
    case CloseCode::kUnsupportedFeature: meaning = QStringLiteral("unsupported feature"); break;
    default: return QString::number(closeCode);
    }
    return QStringLiteral("%1 (%2)").arg(closeCode).arg(meaning);
}

QString describeFailure(const RequestResponse& response) {
    if (response.comment.isEmpty()) {
        return QStringLiteral("code %1").arg(response.code);
    }
    return QStringLiteral("code %1: %2").arg(response.code).arg(response.comment);
}

}  // namespace ObsWebSocket
