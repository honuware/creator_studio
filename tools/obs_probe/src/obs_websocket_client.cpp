#include "obs_websocket_client.h"

#include <QList>

#include <utility>

using namespace ObsWebSocket;

ObsWebSocketClient::ObsWebSocketClient(QObject* parent) : QObject(parent) {
    clock_.start();
    expiryTimer_.setInterval(100);
    connect(&expiryTimer_, &QTimer::timeout, this, &ObsWebSocketClient::expireRequests);
    connect(&socket_, &QWebSocket::connected, this, [this]() { connected_ = true; });
    connect(&socket_, &QWebSocket::textMessageReceived, this, &ObsWebSocketClient::handleTextMessage);
    connect(&socket_, &QWebSocket::disconnected, this, &ObsWebSocketClient::handleDisconnected);
    connect(&socket_, &QWebSocket::errorOccurred, this, &ObsWebSocketClient::handleSocketError);
}

ObsWebSocketClient::~ObsWebSocketClient() {
    // No signals or handlers out of an object that is going away.
    socket_.disconnect(this);
    socket_.abort();
}

void ObsWebSocketClient::open(const QUrl& url, const QString& password, int eventSubscriptions) {
    url_ = url;
    password_ = password;
    eventSubscriptions_ = eventSubscriptions;
    socket_.open(url);
}

void ObsWebSocketClient::close() {
    closeRequested_ = true;
    if (socket_.state() == QAbstractSocket::UnconnectedState) {
        QTimer::singleShot(0, this, [this]() { endSession(QStringLiteral("closed")); });
        return;
    }
    socket_.close();
}

QString ObsWebSocketClient::sendRequest(const QString& requestType, const QJsonObject& requestData,
                                        ResponseHandler handler) {
    const QString requestId = QString::number(++nextRequestNumber_);
    if (ended_) {
        failLater(requestType, requestId, std::move(handler), QStringLiteral("the session with OBS has ended"));
        return requestId;
    }
    if (!identified_) {
        failLater(requestType, requestId, std::move(handler), QStringLiteral("not identified with OBS yet"));
        return requestId;
    }

    pending_.insert(requestId,
                    PendingRequest{requestType, std::move(handler), clock_.elapsed() + requestTimeoutMilliseconds_});
    if (!expiryTimer_.isActive()) {
        expiryTimer_.start();
    }
    socket_.sendTextMessage(
        QString::fromUtf8(serializeMessage(OpCode::Request, makeRequestData(requestType, requestId, requestData))));
    return requestId;
}

void ObsWebSocketClient::handleTextMessage(const QString& text) {
    QString parseError;
    const std::optional<Message> message = parseMessage(text.toUtf8(), &parseError);
    if (!message) {
        endSession(QStringLiteral("OBS sent a message the probe cannot read: %1").arg(parseError));
        return;
    }

    switch (message->opCode) {
    case OpCode::Hello:
        handleHello(message->data);
        break;
    case OpCode::Identified:
        identified_ = true;
        negotiatedRpcVersion_ = message->data.value(QStringLiteral("negotiatedRpcVersion")).toInt();
        emit identified();
        break;
    case OpCode::Event:
        if (const std::optional<Event> event = parseEvent(message->data)) {
            emit eventReceived(*event);
        }
        break;
    case OpCode::RequestResponse:
        handleRequestResponse(message->data);
        break;
    case OpCode::Identify:
    case OpCode::Reidentify:
    case OpCode::Request:
    case OpCode::RequestBatch:
    case OpCode::RequestBatchResponse:
        // Client-to-server messages, and batches, which this client never sends.
        break;
    }
}

void ObsWebSocketClient::handleHello(const QJsonObject& data) {
    QString parseError;
    const std::optional<Hello> hello = parseHello(data, &parseError);
    if (!hello) {
        endSession(QStringLiteral("OBS's Hello was unreadable: %1").arg(parseError));
        return;
    }
    hello_ = *hello;

    QString authentication;
    if (hello_.authenticationRequired()) {
        if (password_.isEmpty()) {
            endSession(QStringLiteral(
                "OBS asks for a password and none was found. Set OBS_WEBSOCKET_PASSWORD, or check Tools > "
                "WebSocket Server Settings in OBS."));
            return;
        }
        authentication = computeAuthentication(password_, hello_.salt, hello_.challenge);
    }
    socket_.sendTextMessage(
        QString::fromUtf8(serializeMessage(OpCode::Identify, makeIdentifyData(authentication, eventSubscriptions_))));
}

void ObsWebSocketClient::handleRequestResponse(const QJsonObject& data) {
    const std::optional<RequestResponse> response = parseRequestResponse(data);
    if (!response) {
        return;  // Without a readable id there is no request to hand it to.
    }
    // Absent when the request already timed out.
    const auto found = pending_.find(response->requestId);
    if (found == pending_.end()) {
        return;
    }
    const ResponseHandler handler = found->handler;
    pending_.erase(found);
    if (pending_.isEmpty()) {
        expiryTimer_.stop();
    }
    if (handler) {
        handler(*response);
    }
}

void ObsWebSocketClient::handleDisconnected() {
    if (closeRequested_) {
        endSession(QStringLiteral("closed"));
    } else if (!connected_) {
        // A connection that never opened. On Windows Qt reports disconnected()
        // before errorOccurred() for a refused connection, so let the error
        // land before describing it.
        QTimer::singleShot(0, this, [this]() { endSession(connectionFailureText()); });
    } else {
        endSession(closeReasonText());
    }
}

void ObsWebSocketClient::handleSocketError(QAbstractSocket::SocketError error) {
    if (connected_ && error == QAbstractSocket::RemoteHostClosedError) {
        // disconnected() follows, and only it knows OBS's close code.
        return;
    }
    endSession(connected_ ? QStringLiteral("lost the connection to OBS: %1").arg(socket_.errorString())
                          : connectionFailureText());
}

void ObsWebSocketClient::expireRequests() {
    const qint64 now = clock_.elapsed();
    QList<QString> expired;
    for (auto it = pending_.cbegin(); it != pending_.cend(); ++it) {
        if (it->deadlineMilliseconds <= now) {
            expired.append(it.key());
        }
    }

    for (const QString& requestId : expired) {
        // A handler that ran before this one may have ended the session and
        // failed this request already.
        if (!pending_.contains(requestId)) {
            continue;
        }
        const PendingRequest request = pending_.take(requestId);
        if (request.handler) {
            RequestResponse response;
            response.requestType = request.requestType;
            response.requestId = requestId;
            response.comment =
                QStringLiteral("no response from OBS within %1 ms").arg(requestTimeoutMilliseconds_);
            request.handler(response);
        }
    }
    if (pending_.isEmpty()) {
        expiryTimer_.stop();
    }
}

void ObsWebSocketClient::endSession(const QString& reason) {
    if (ended_) {
        return;
    }
    ended_ = true;
    identified_ = false;
    expiryTimer_.stop();

    const QHash<QString, PendingRequest> pending = std::exchange(pending_, {});
    for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
        failLater(it->requestType, it.key(), it->handler, QStringLiteral("the session with OBS ended (%1)").arg(reason));
    }

    if (socket_.state() != QAbstractSocket::UnconnectedState) {
        socket_.close();
    }
    emit sessionEnded(reason);
}

void ObsWebSocketClient::failLater(const QString& requestType, const QString& requestId, ResponseHandler handler,
                                   const QString& comment) {
    if (!handler) {
        return;
    }
    QTimer::singleShot(0, this, [requestType, requestId, handler = std::move(handler), comment]() {
        RequestResponse response;
        response.requestType = requestType;
        response.requestId = requestId;
        response.comment = comment;
        handler(response);
    });
}

QString ObsWebSocketClient::connectionFailureText() const {
    return QStringLiteral(
               "cannot talk to OBS at %1: %2. Is OBS running, with Tools > WebSocket Server Settings > Enable "
               "WebSocket server turned on?")
        .arg(url_.toString(), socket_.errorString());
}

QString ObsWebSocketClient::closeReasonText() const {
    const int closeCode = static_cast<int>(socket_.closeCode());
    QString reason = closeCode >= CloseCode::kUnknownReason
                         ? QStringLiteral("OBS closed the session: %1").arg(describeCloseCode(closeCode))
                         : QStringLiteral("the connection to OBS closed: %1").arg(describeCloseCode(closeCode));
    if (!socket_.closeReason().isEmpty()) {
        reason += QStringLiteral(". OBS said: %1").arg(socket_.closeReason());
    }
    return reason;
}
