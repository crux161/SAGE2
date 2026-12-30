// SPDX-License-Identifier: MPL-2.0
// Talks to a tool in a process of its own: language servers now, debuggers in LAB.9. Qt Core only.
#pragma once
#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <memory>
#include <optional>

namespace lab {
// Cuts "Content-Length: N", an empty line and N bytes out of a stream that arrives in pieces of any size.
class FrameReader {
public:
    static constexpr qsizetype kMaxHeader = 8 * 1024, kMaxBody = 64 * 1024 * 1024;
    void append(const QByteArray& bytes) { if (error_.isEmpty()) buffer_ += bytes; }
    // The next complete message. Nothing after an error: the stream cannot be trusted any more.
    std::optional<QByteArray> next();
    const QString& error() const noexcept { return error_; }
    static QByteArray frame(const QByteArray& body);

private:
    std::optional<QByteArray> fail(const char* reason);
    QByteArray buffer_;
    qsizetype start_{}, body_{-1};
    QString error_;
};

class JsonRpcStdioTransport final : public QObject {
public:
    // Language servers speak JSON-RPC 2.0. The debug adapter protocol has the same frames around other fields.
    enum class Dialect { JsonRpc, DebugAdapter };
    enum class State { Stopped, Starting, Running, Waiting, Stopping, Failed }; // Waiting: restarts soon
    struct Command {
        QString program;
        QStringList arguments;
        QString directory;
        QProcessEnvironment environment;
    };
    struct Error {
        int code{};
        QString message;
    };
    static constexpr int kTimeout = -1, kLost = -2; // besides the codes that the tool itself sends
    using Reply = std::function<void(const QJsonValue& result, const std::optional<Error>& error)>;
    struct Policy {
        int firstDelay = 500, longestDelay = 8000; // milliseconds before a restart; doubles each time
        int restarts = 5;                          // in a row
        int healthy = 60000;                       // running this long starts the count again
    };

    explicit JsonRpcStdioTransport(Dialect dialect = Dialect::JsonRpc, QObject* parent = nullptr);
    ~JsonRpcStdioTransport() override; // waits up to about two seconds and leaves no process behind

    void setPolicy(const Policy& policy) { policy_ = policy; }
    void start(const Command& command);
    // Closes the tool's input and gives it this long to leave before it is killed.
    void stop(int milliseconds = 3000);
    State state() const noexcept { return state_; }
    qint64 processId() const { return process_.processId(); }

    // Every request gets exactly one reply, unless it is cancelled: then none.
    qint64 request(const QString& method, const QJsonValue& parameters, Reply reply, int timeout = 30000);
    void cancel(qint64 id);
    void notify(const QString& method, const QJsonValue& parameters);

    // Do not destroy the transport inside any of these.
    std::function<void()> started; // also after every restart
    std::function<void(State state, const QString& reason)> stateChanged;
    std::function<void(const QString& method, const QJsonValue& parameters)> notification;
    std::function<bool(const QString& method, const QJsonValue& parameters, QJsonValue& result)> serverRequest; // false: unknown
    std::function<void(const QString& text)> diagnostic; // what the tool writes to its error output

private:
    struct Pending { Reply reply; };
    void launch();
    void read();
    void receive(const QJsonObject& message);
    void answer(qint64 id, const QJsonValue& result, const std::optional<Error>& error);
    void ended(QString reason);
    void loseAll(const QString& reason);
    void killAll();
    void write(const QJsonObject& message);
    void change(State state, const QString& reason = {});

    const Dialect dialect_;
    Policy policy_;
    Command command_;
    State state_{State::Stopped};
#if defined(Q_OS_WIN)
    struct ProcessJob;
    std::unique_ptr<ProcessJob> job_;
#endif
    QProcess process_;
    qint64 group_{};
    FrameReader frames_;
    QString failure_;
    QTimer restart_, deadline_;
    QElapsedTimer uptime_;
    int attempts_{};
    qint64 lastId_{};
    quint64 generation_{};
    QHash<qint64, Pending> pending_;
};
} // namespace lab
