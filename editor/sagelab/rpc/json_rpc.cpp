// SPDX-License-Identifier: MPL-2.0
#include "json_rpc.hpp"
#include <QJsonDocument>
#include <algorithm>
#include <utility>
#if defined(Q_OS_UNIX)
#include <csignal>
#endif
#if defined(Q_OS_WIN)
#include <qt_windows.h>
#include <cstdint>
#include <vector>
#endif

namespace lab {
#if defined(Q_OS_WIN)
struct JsonRpcStdioTransport::ProcessJob {
    HANDLE job{};
    std::vector<std::uintptr_t> attributeStorage;
    LPPROC_THREAD_ATTRIBUTE_LIST attributes{};
    STARTUPINFOEXW startup{};

    ~ProcessJob() {
        if (attributes) DeleteProcThreadAttributeList(attributes);
        if (job) CloseHandle(job);
    }

    bool prepare() {
        job = CreateJobObjectW(nullptr, nullptr);
        if (!job) return false;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return false;

        SIZE_T bytes{};
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        if (!bytes) return false;
        attributeStorage.resize((bytes + sizeof(std::uintptr_t) - 1) / sizeof(std::uintptr_t));
        auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
        if (!InitializeProcThreadAttributeList(list, 1, 0, &bytes)) return false;
        attributes = list;
        // Assign at creation so the server cannot spawn a helper before being put in the job.
        return UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof(job), nullptr, nullptr);
    }

    void configure(QProcess::CreateProcessArguments* args) {
        startup.StartupInfo = *args->startupInfo;
        startup.StartupInfo.cb = sizeof(startup);
        startup.lpAttributeList = attributes;
        args->startupInfo = &startup.StartupInfo;
        args->flags |= EXTENDED_STARTUPINFO_PRESENT;
    }
};
#endif

std::optional<QByteArray> FrameReader::fail(const char* reason) {
    error_ = QString::fromLatin1(reason);
    buffer_.clear();
    return {};
}
std::optional<QByteArray> FrameReader::next() {
    if (!error_.isEmpty()) return {};
    if (body_ < 0) {
        const auto end = buffer_.indexOf("\r\n\r\n", start_);
        if ((end < 0 ? buffer_.size() : end) - start_ > kMaxHeader) return fail("the message header is too long");
        if (end < 0) {
            // Something that is not the protocol, such as text printed by a build step, shows up at once.
            constexpr QByteArrayView name{"content-"};
            const auto seen = std::min(buffer_.size() - start_, name.size());
            if (seen && buffer_.sliced(start_, seen).compare(name.first(seen), Qt::CaseInsensitive) != 0) return fail("the output is not the expected protocol");
            return {};
        }
        qsizetype length = -1;
        for (const auto& line : buffer_.sliced(start_, end - start_).split('\n')) {
            const auto colon = line.indexOf(':');
            if (colon < 0) return fail("the message header is damaged");
            if (line.first(colon).trimmed().compare("content-length", Qt::CaseInsensitive) != 0) continue;
            const auto digits = line.sliced(colon + 1).trimmed();
            bool good = !digits.isEmpty() && length < 0;
            for (const char c : digits) good = good && c >= '0' && c <= '9';
            length = good ? digits.toLongLong(&good) : -1;
            if (!good) return fail("the message length is damaged");
        }
        if (length < 0) return fail("a message has no length");
        if (length > kMaxBody) return fail("a message is too long");
        body_ = length;
        start_ = end + 4;
    }
    if (buffer_.size() - start_ < body_) return {};
    auto out = buffer_.sliced(start_, body_);
    start_ += body_;
    body_ = -1;
    // Moving the rest after every message would cost much when hundreds arrive together.
    if (start_ == buffer_.size() || start_ > 1024 * 1024) { buffer_.remove(0, start_); start_ = 0; }
    return out;
}
QByteArray FrameReader::frame(const QByteArray& body) { return "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body; }

JsonRpcStdioTransport::JsonRpcStdioTransport(Dialect dialect, QObject* parent) : QObject(parent), dialect_{dialect} {
    process_.setProcessChannelMode(QProcess::SeparateChannels);
#if defined(Q_OS_WIN)
    process_.setCreateProcessArgumentsModifier([this](auto* args) { job_->configure(args); });
#endif
#if defined(Q_OS_UNIX) && QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    // A group of its own, so that whatever the tool starts can be ended with it.
    process_.setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
#endif
    connect(&process_, &QProcess::started, this, [this] {
        group_ = process_.processId();
        if (state_ != State::Starting) return; // stopped meanwhile
        uptime_.start();
        change(State::Running);
        if (state_ == State::Running && started) started();
    });
    connect(&process_, &QProcess::readyReadStandardOutput, this, &JsonRpcStdioTransport::read);
    connect(&process_, &QProcess::readyReadStandardError, this, [this] {
        const auto text = process_.readAllStandardError();
        if (diagnostic) diagnostic(QString::fromUtf8(text));
    });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) ended("it cannot be started: " + process_.errorString()); // the rest also arrives as finished
    });
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        read();
        ended(status == QProcess::CrashExit ? QStringLiteral("it crashed or was killed") : QString("it ended with code %1").arg(code));
    });
    restart_.setSingleShot(true);
    connect(&restart_, &QTimer::timeout, this, &JsonRpcStdioTransport::launch);
    deadline_.setSingleShot(true);
    connect(&deadline_, &QTimer::timeout, this, &JsonRpcStdioTransport::killAll);
}
JsonRpcStdioTransport::~JsonRpcStdioTransport() {
    process_.disconnect(this);
    if (process_.state() == QProcess::NotRunning) return;
    process_.closeWriteChannel();
    if (!process_.waitForFinished(1500)) { killAll(); process_.waitForFinished(1000); }
    killAll();
}

void JsonRpcStdioTransport::start(const Command& command) {
    if (state_ != State::Stopped && state_ != State::Failed) return;
    command_ = command;
    attempts_ = 0;
    launch();
}
void JsonRpcStdioTransport::launch() {
    frames_ = {};
    failure_.clear();
    group_ = 0;
    ++generation_;
    change(State::Starting);
    if (state_ != State::Starting) return; // the listener stopped it
#if defined(Q_OS_WIN)
    job_ = std::make_unique<ProcessJob>();
    if (!job_->prepare()) {
        ended(QString("Cannot contain the tool in a Windows job (error %1)").arg(GetLastError()));
        return;
    }
#endif
    process_.setWorkingDirectory(command_.directory);
    process_.setProcessEnvironment(command_.environment.isEmpty() ? QProcessEnvironment::systemEnvironment() : command_.environment);
    process_.start(command_.program, command_.arguments, QIODevice::ReadWrite);
}
void JsonRpcStdioTransport::stop(int milliseconds) {
    if (state_ == State::Stopped || state_ == State::Stopping) return;
    restart_.stop();
    const bool alive = process_.state() != QProcess::NotRunning;
    change(alive ? State::Stopping : State::Stopped);
    loseAll("the tool is being stopped");
    if (!alive) return;
    process_.closeWriteChannel();
    deadline_.start(milliseconds);
}
void JsonRpcStdioTransport::killAll() {
#if defined(Q_OS_WIN)
    job_.reset();
#endif
#if defined(Q_OS_UNIX) && QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    if (group_ > 0) ::kill(static_cast<pid_t>(-group_), SIGKILL);
#endif
    if (process_.state() != QProcess::NotRunning) process_.kill();
}
void JsonRpcStdioTransport::ended(QString reason) {
    deadline_.stop();
    killAll(); // helpers that outlived it
    group_ = 0;
    if (!failure_.isEmpty()) reason = std::exchange(failure_, {});
    if (state_ == State::Stopping || state_ == State::Stopped) { loseAll(reason); change(State::Stopped); return; }
    if (uptime_.isValid() && uptime_.elapsed() >= policy_.healthy) attempts_ = 0;
    uptime_.invalidate();
    const bool again = attempts_ < policy_.restarts;
    // The state first: replies that ask again at once must not find it running.
    if (again) restart_.start(std::min(policy_.longestDelay, policy_.firstDelay << std::min(attempts_++, 10)));
    change(again ? State::Waiting : State::Failed, reason);
    loseAll(reason);
}
void JsonRpcStdioTransport::loseAll(const QString& reason) {
    const auto lost = std::exchange(pending_, {});
    for (const auto& p : lost) if (p.reply) p.reply({}, Error{kLost, reason});
}
void JsonRpcStdioTransport::change(State state, const QString& reason) {
    if (state_ == state) return;
    state_ = state;
    if (stateChanged) stateChanged(state, reason);
}

void JsonRpcStdioTransport::write(const QJsonObject& message) {
    if (state_ == State::Running) process_.write(FrameReader::frame(QJsonDocument(message).toJson(QJsonDocument::Compact)));
}
qint64 JsonRpcStdioTransport::request(const QString& method, const QJsonValue& parameters, Reply reply, int timeout) {
    const auto id = ++lastId_;
    pending_.insert(id, {std::move(reply)});
    if (state_ != State::Running) {
        // Later, like every other reply, so callers need not expect it inside this call.
        QTimer::singleShot(0, this, [this, id] { answer(id, {}, Error{kLost, "the tool is not running"}); });
        return id;
    }
    QJsonObject message;
    if (dialect_ == Dialect::JsonRpc) message = {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}};
    else message = {{"seq", id}, {"type", "request"}, {"command", method}};
    if (!parameters.isUndefined() && !parameters.isNull()) message[dialect_ == Dialect::JsonRpc ? "params" : "arguments"] = parameters;
    write(message);
    QTimer::singleShot(timeout, this, [this, id, method] {
        const auto it = pending_.find(id);
        if (it == pending_.end()) return;
        const auto late = std::move(it->reply);
        cancel(id);
        if (late) late({}, Error{kTimeout, method + " took too long"});
    });
    return id;
}
void JsonRpcStdioTransport::cancel(qint64 id) {
    if (!pending_.remove(id)) return;
    if (dialect_ == Dialect::JsonRpc) notify("$/cancelRequest", QJsonObject{{"id", id}});
    else notify("cancel", QJsonObject{{"requestId", id}});
}
void JsonRpcStdioTransport::notify(const QString& method, const QJsonValue& parameters) {
    // The debug adapter protocol has no notifications: a request whose answer nobody waits for.
    QJsonObject message;
    if (dialect_ == Dialect::JsonRpc) message = {{"jsonrpc", "2.0"}, {"method", method}};
    else message = {{"seq", ++lastId_}, {"type", "request"}, {"command", method}};
    if (!parameters.isUndefined() && !parameters.isNull()) message[dialect_ == Dialect::JsonRpc ? "params" : "arguments"] = parameters;
    write(message);
}

void JsonRpcStdioTransport::read() {
    frames_.append(process_.readAllStandardOutput());
    const auto generation = generation_;
    while (generation == generation_ && failure_.isEmpty()) {
        const auto body = frames_.next();
        if (!body) break;
        QJsonParseError parse{};
        const auto document = QJsonDocument::fromJson(*body, &parse);
        if (parse.error != QJsonParseError::NoError || !document.isObject()) failure_ = "it sent a damaged message";
        else receive(document.object());
    }
    if (failure_.isEmpty() && !frames_.error().isEmpty()) failure_ = frames_.error();
    if (!failure_.isEmpty()) killAll(); // nothing after this point can be understood
}
void JsonRpcStdioTransport::receive(const QJsonObject& m) {
    const auto call = [this](const QString& method, const QJsonValue& parameters, QJsonValue& result) {
        return serverRequest && serverRequest(method, parameters, result);
    };
    if (dialect_ == Dialect::DebugAdapter) {
        const auto type = m["type"].toString();
        if (type == "event") { if (notification) notification(m["event"].toString(), m["body"]); }
        else if (type == "response") {
            std::optional<Error> error;
            if (!m["success"].toBool()) error = Error{0, m["message"].toString("the request failed")};
            answer(m["request_seq"].toInteger(), m["body"], error);
        } else if (type == "request") {
            QJsonValue result;
            const auto command = m["command"].toString();
            const bool known = call(command, m["arguments"], result);
            QJsonObject reply{{"seq", ++lastId_}, {"type", "response"}, {"request_seq", m["seq"]}, {"command", command}, {"success", known}};
            if (known) reply["body"] = result;
            else reply["message"] = "not supported";
            write(reply);
        }
        return;
    }
    if (m.contains("method")) {
        const auto method = m["method"].toString();
        if (!m.contains("id")) { if (notification) notification(method, m["params"]); return; }
        QJsonValue result; // null
        QJsonObject reply{{"jsonrpc", "2.0"}, {"id", m["id"]}};
        if (call(method, m["params"], result)) reply["result"] = result;
        else reply["error"] = QJsonObject{{"code", -32601}, {"message", "Method not found: " + method}};
        write(reply);
    } else if (m.contains("id")) {
        std::optional<Error> error;
        if (m["error"].isObject()) error = Error{m["error"].toObject()["code"].toInt(), m["error"].toObject()["message"].toString()};
        answer(m["id"].toInteger(), m["result"], error);
    }
}
void JsonRpcStdioTransport::answer(qint64 id, const QJsonValue& result, const std::optional<Error>& error) {
    const auto it = pending_.find(id);
    if (it == pending_.end()) return; // cancelled or too late
    const auto reply = std::move(it->reply);
    pending_.erase(it);
    if (reply) reply(result, error);
}
} // namespace lab
