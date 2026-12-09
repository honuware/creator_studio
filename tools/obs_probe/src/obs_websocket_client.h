#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QWebSocket>

#include <functional>

#include "obs_websocket_protocol.h"

// One obs-websocket 5 session over QWebSocket: connect, answer Hello with
// Identify (including the authentication challenge), then send requests and
// receive events.
//
// Every request gets exactly one answer through its handler (unless the client
// is destroyed first): the response, or a failed response with code 0 if the
// session ends or no answer arrives in time. Handlers always run from the event
// loop, never from inside sendRequest(), so a caller's own state is settled
// before its handler runs.
class ObsWebSocketClient : public QObject {
    Q_OBJECT

public:
    using ResponseHandler = std::function<void(const ObsWebSocket::RequestResponse&)>;

    explicit ObsWebSocketClient(QObject* parent = nullptr);
    ~ObsWebSocketClient() override;

    // Connects to url. The password is only used if OBS's Hello asks for one.
    void open(const QUrl& url, const QString& password, int eventSubscriptions);
    void close();

    bool isIdentified() const { return identified_; }
    const ObsWebSocket::Hello& hello() const { return hello_; }
    int negotiatedRpcVersion() const { return negotiatedRpcVersion_; }

    // Returns the request id. A request sent before identification, or after
    // the session ended, fails (asynchronously) without being sent.
    QString sendRequest(const QString& requestType, const QJsonObject& requestData = QJsonObject(),
                        ResponseHandler handler = ResponseHandler());

    // How long a request may wait for its response. Default 10 seconds.
    void setRequestTimeoutMilliseconds(int milliseconds) { requestTimeoutMilliseconds_ = milliseconds; }

signals:
    void identified();
    void eventReceived(const ObsWebSocket::Event& event);
    // Emitted once, whether the session ended normally, failed to start, or
    // was dropped. The reason is written for people.
    void sessionEnded(const QString& reason);

private:
    struct PendingRequest {
        QString requestType;
        ResponseHandler handler;
        qint64 deadlineMilliseconds = 0;
    };

    void handleTextMessage(const QString& text);
    void handleHello(const QJsonObject& data);
    void handleRequestResponse(const QJsonObject& data);
    void handleDisconnected();
    void handleSocketError(QAbstractSocket::SocketError error);
    void expireRequests();

    // Fails every pending request, emits sessionEnded once, and closes.
    void endSession(const QString& reason);
    void failLater(const QString& requestType, const QString& requestId, ResponseHandler handler,
                   const QString& comment);
    QString connectionFailureText() const;
    QString closeReasonText() const;

    QWebSocket socket_;
    QUrl url_;
    QString password_;
    int eventSubscriptions_ = ObsWebSocket::EventSubscription::kAll;
    ObsWebSocket::Hello hello_;
    bool connected_ = false;
    bool identified_ = false;
    bool ended_ = false;
    bool closeRequested_ = false;
    int negotiatedRpcVersion_ = 0;
    int requestTimeoutMilliseconds_ = 10000;
    quint64 nextRequestNumber_ = 0;
    QHash<QString, PendingRequest> pending_;
    QElapsedTimer clock_;
    QTimer expiryTimer_;
};
