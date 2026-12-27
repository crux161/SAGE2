// SPDX-License-Identifier: MPL-2.0
// The transport against a small Python program that can misbehave in every way that matters.
#include "json_rpc.hpp"
#include "check.h"
#include "qt_wait.hpp"
#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QFile>
#include <cstdio>
#include <random>
#if defined(Q_OS_UNIX)
#include <cerrno>
#include <csignal>
#endif
using namespace lab;
using Transport = JsonRpcStdioTransport;
using State = Transport::State;

namespace {
constexpr const char* kTool = R"PY(
import json, os, subprocess, sys, time
mode = sys.argv[1]
out = sys.stdout.buffer
def send(m, piece=0):
    b = json.dumps(m, ensure_ascii=False).encode()
    data = b'content-LENGTH: %d\r\nContent-Type: application/vscode-jsonrpc; charset=utf-8\r\n\r\n' % len(b) + b
    for i in range(0, len(data), piece or len(data)):
        out.write(data[i:i + (piece or len(data))]); out.flush()
        if piece: time.sleep(0.0005)
def read():
    n = None
    while (line := sys.stdin.buffer.readline().strip()): n = int(line.split(b':')[1]) if line.lower().startswith(b'content-length') else n
    if n is None: sys.exit(0)
    return json.loads(sys.stdin.buffer.read(n))
if mode == 'noise': print('Welcome to the tool', flush=True); time.sleep(60)
if mode == 'quits': sys.exit(4)
if mode == 'children':
    child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
if mode == 'dap':
    while True:
        m = read()
        if m['command'] == 'bad': send({'seq': 9, 'type': 'response', 'request_seq': m['seq'], 'success': False, 'command': 'bad', 'message': 'no such thing'}); continue
        if m['type'] == 'response': send({'seq': 8, 'type': 'event', 'event': 'answered', 'body': m}); continue
        send({'seq': 5, 'type': 'event', 'event': 'stopped', 'body': {'line': 3}})
        send({'seq': 6, 'type': 'request', 'command': 'runInTerminal', 'arguments': {}})
        send({'seq': 7, 'type': 'response', 'request_seq': m['seq'], 'success': True, 'command': m['command'], 'body': m.get('arguments')})
sys.stderr.write('ready\n'); sys.stderr.flush()
cancelled = []
while True:
    m = read()
    name, i = m.get('method'), m.get('id')
    if name == '$/cancelRequest': cancelled.append(m['params']['id'])
    elif name == 'echo': send({'jsonrpc': '2.0', 'id': i, 'result': m.get('params')})
    elif name == 'pieces': send({'jsonrpc': '2.0', 'id': i, 'result': 'Ünïcödé 松 ' * 20}, 1)
    elif name == 'backwards':
        later = [m, read(), read()]
        for r in reversed(later): send({'jsonrpc': '2.0', 'id': r['id'], 'result': r['params']})
    elif name == 'fail': send({'jsonrpc': '2.0', 'id': i, 'error': {'code': -32602, 'message': 'wrong'}})
    elif name == 'cancelled': send({'jsonrpc': '2.0', 'id': i, 'result': cancelled})
    elif name == 'late': send({'jsonrpc': '2.0', 'id': cancelled[-1], 'result': 'too late'}); send({'jsonrpc': '2.0', 'id': i, 'result': 1})
    elif name == 'many':
        for n in range(5000): send({'jsonrpc': '2.0', 'method': 'tick', 'params': n})
        send({'jsonrpc': '2.0', 'id': i, 'result': 5000})
    elif name == 'ask':
        send({'jsonrpc': '2.0', 'id': 'a-1', 'method': 'known', 'params': 4}); a = read()
        send({'jsonrpc': '2.0', 'id': 'a-2', 'method': 'unknown'}); b = read()
        send({'jsonrpc': '2.0', 'id': i, 'result': [a, b]})
    elif name == 'child': send({'jsonrpc': '2.0', 'id': i, 'result': child.pid})
    elif name == 'damaged': out.write(b'Content-Length: 5\r\n\r\n{"a":'); out.flush()
    elif name == 'crash': os._exit(9)
    elif name == 'exit' and mode == 'stubborn':
        while True: time.sleep(1)
)PY";

void frames() {
    const QByteArray good = FrameReader::frame("{\"a\":1}") + FrameReader::frame("") + "content-type: x\r\nCONTENT-LENGTH:  3 \r\n\r\nabc";
    for (qsizetype piece = 1; piece <= good.size(); ++piece) {
        FrameReader reader;
        QList<QByteArray> found;
        for (qsizetype i = 0; i < good.size(); i += piece) {
            reader.append(good.sliced(i, std::min(piece, good.size() - i)));
            while (const auto body = reader.next()) found << *body;
        }
        CHECK(reader.error().isEmpty() && found == (QList<QByteArray>{"{\"a\":1}", "", "abc"}));
    }
    for (const char* bad : {"Hello\r\n\r\n", "Hello", "Content-Length: -1\r\n\r\n", "Content-Length: 1x\r\n\r\n", "Content-Length:\r\n\r\n", "Content-Type: a\r\n\r\n",
                            "Content-Length: 1\r\nContent-Length: 2\r\n\r\nab", "Content-Length: 99999999999999999999\r\n\r\n", "Content-Length: 67108865\r\n\r\n", "Content-\r\n\r\n"}) {
        FrameReader reader;
        reader.append(bad);
        CHECK(!reader.next() && !reader.error().isEmpty());
        reader.append(good);
        CHECK(!reader.next());
    }
    FrameReader endless;
    endless.append("Content-Type: " + QByteArray(FrameReader::kMaxHeader, 'x'));
    CHECK(!endless.next() && !endless.error().isEmpty());
    std::mt19937 random{5};
    for (int i = 0; i < 50000; ++i) {
        auto damaged = good;
        for (int n = 0; n < 3; ++n) damaged[static_cast<qsizetype>(random() % static_cast<unsigned>(damaged.size()))] = static_cast<char>(random());
        FrameReader reader;
        reader.append(damaged);
        int count = 0;
        while (reader.next()) CHECK(++count < 100);
    }
}
bool alive(qint64 pid) {
#if defined(Q_OS_UNIX)
    return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
#else
    (void)pid;
    return false;
#endif
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    frames();
    QTemporaryDir folder;
    CHECK(folder.isValid());
    const auto script = folder.filePath("a tool.py");
    QFile file(script);
    CHECK(file.open(QIODevice::WriteOnly) && file.write(kTool) > 0);
    file.close();
    const auto tool = [&](const char* mode) { return Transport::Command{QStringLiteral(SAGE2_TEST_PYTHON), {"-u", script, mode}, folder.path(), {}}; };

    {
        Transport rpc;
        int starts = 0, ticks = 0;
        QString errors;
        rpc.started = [&] { ++starts; };
        rpc.diagnostic = [&](const QString& text) { errors += text; };
        rpc.notification = [&](const QString& method, const QJsonValue& value) { CHECK(method == "tick" && value.toInt() == ticks); ++ticks; };
        rpc.serverRequest = [](const QString& method, const QJsonValue& value, QJsonValue& result) { result = value.toInt() * 2; return method == "known"; };
        const auto ask = [&](const QString& method, const QJsonValue& value = {}, int timeout = 10000) {
            std::optional<std::pair<QJsonValue, std::optional<Transport::Error>>> got;
            rpc.request(method, value, [&](const QJsonValue& result, const auto& error) { CHECK(!got); got.emplace(result, error); }, timeout);
            CHECK(!got); // never inside the call
            CHECK(wait([&] { return got.has_value(); }));
            return *got;
        };
        CHECK(ask("echo", 1).second->code == Transport::kLost); // not started
        rpc.start(tool("normal"));
        CHECK(wait([&] { return starts == 1 && !errors.isEmpty(); }) && errors.startsWith("ready") && rpc.state() == State::Running);
        CHECK(ask("echo", QJsonObject{{"text", "a\n\"松"}}).first["text"].toString() == "a\n\"松");
        CHECK(ask("pieces").first.toString() == QString("Ünïcödé 松 ").repeated(20));
        const auto wrong = ask("fail");
        CHECK(wrong.second && wrong.second->code == -32602 && wrong.second->message == "wrong");
        CHECK(ask("many").first.toInt() == 5000 && ticks == 5000);
        const auto answers = ask("ask").first.toArray();
        CHECK(answers[0]["id"] == "a-1" && answers[0]["result"] == 8 && answers[1]["id"] == "a-2" && answers[1]["error"]["code"] == -32601);
        // Answers in another order reach the right question.
        QStringList order;
        for (const char* text : {"one", "two", "three"}) rpc.request("backwards", text, [&](const QJsonValue& v, const auto&) { order << v.toString(); });
        CHECK(wait([&] { return order.size() == 3; }) && order == (QStringList{"three", "two", "one"}));

        // Too slow: the caller hears about it, the tool is told, and a late answer is ignored.
        const auto slow = ask("silence", {}, 50);
        CHECK(slow.second && slow.second->code == Transport::kTimeout);
        CHECK(ask("late").first.toInt() == 1);
        bool called = false;
        const auto id = rpc.request("silence", {}, [&](const auto&, const auto&) { called = true; });
        rpc.cancel(id);
        rpc.cancel(id);
        const auto told = ask("cancelled").first.toArray();
        CHECK(told.size() == 2 && told[1].toInteger() == id && !called);

        // A crash: nobody waits for ever, and the tool comes back by itself.
        rpc.setPolicy({20, 100, 3, 60000});
        std::optional<Transport::Error> lost;
        int again = 0;
        rpc.request("silence", {}, [&](const auto&, const auto& error) { lost = error; rpc.request("echo", 1, [&](const auto&, const auto& e) { again = e->code; }); });
        const auto old = rpc.processId();
        rpc.notify("crash", {});
        CHECK(wait([&] { return starts == 2; }) && lost && lost->code == Transport::kLost && again == Transport::kLost);
        CHECK(rpc.processId() != old && ask("echo", 7).first == 7);
        rpc.notify("damaged", {});
        CHECK(wait([&] { return starts == 3; }) && ask("echo", 8).first == 8);
        QStringList reasons;
        rpc.stateChanged = [&](State state, const QString& reason) { if (state == State::Waiting || state == State::Failed) reasons << reason; };
#if defined(Q_OS_UNIX)
        ::kill(static_cast<pid_t>(rpc.processId()), SIGKILL);
        CHECK(wait([&] { return starts == 4; }) && reasons.first().contains("killed"));
#endif
        const auto last = rpc.processId();
        rpc.stop();
        CHECK(wait([&] { return rpc.state() == State::Stopped; }) && !alive(last));
        rpc.start(tool("normal")); // and may be started anew
        CHECK(wait([&] { return rpc.state() == State::Running; }) && ask("echo", 9).first == 9);
    }
    for (const auto& [mode, reason] : {std::pair{"quits", "code 4"}, std::pair{"noise", "not the expected protocol"}}) {
        Transport rpc;
        rpc.setPolicy({5, 20, 3, 60000});
        int starts = 0;
        QString why;
        rpc.started = [&] { ++starts; };
        rpc.stateChanged = [&](State, const QString& text) { why = text; };
        rpc.start(tool(mode));
        CHECK(wait([&] { return rpc.state() == State::Failed; }) && starts == 4 && why.contains(reason)); // gives up in the end
    }
    {
        Transport rpc;
        rpc.setPolicy({5, 20, 1, 60000});
        rpc.start({folder.filePath("missing"), {}, folder.path(), {}});
        CHECK(wait([&] { return rpc.state() == State::Failed; }));
        bool up = false; // stopped before it has started
        rpc.started = [&] { up = true; };
        rpc.start(tool("normal"));
        rpc.stop();
        CHECK(wait([&] { return rpc.state() == State::Stopped; }) && !up);
    }
#if defined(Q_OS_UNIX)
    // Helpers of the tool go with it: after a stop, a kill, and the end of the transport.
    for (const int how : {0, 1, 2}) {
        auto rpc = std::make_unique<Transport>();
        rpc->setPolicy({5, 20, 0, 60000});
        qint64 child = 0;
        rpc->started = [&] { rpc->request("child", {}, [&](const QJsonValue& v, const auto&) { child = v.toInteger(); }); };
        rpc->start(tool("children"));
        CHECK(wait([&] { return child > 0; }) && alive(child));
        const auto parent = rpc->processId();
        if (how == 0) { rpc->stop(); CHECK(wait([&] { return rpc->state() == State::Stopped; })); }
        if (how == 1) { ::kill(static_cast<pid_t>(parent), SIGKILL); CHECK(wait([&] { return rpc->state() == State::Failed; })); }
        rpc.reset();
        CHECK(wait([&] { return !alive(child) && !alive(parent); }));
    }
    {
        Transport rpc; // ignores its input being closed
        bool up = false;
        rpc.started = [&] { up = true; };
        rpc.start(tool("stubborn"));
        CHECK(wait([&] { return up; }));
        const auto pid = rpc.processId();
        rpc.notify("exit", {});
        rpc.stop(100);
        CHECK(wait([&] { return rpc.state() == State::Stopped; }) && !alive(pid));
    }
#endif
    {
        Transport dap{Transport::Dialect::DebugAdapter};
        QStringList events;
        QJsonValue answered, body;
        QString error;
        dap.notification = [&](const QString& name, const QJsonValue& value) { events << name; if (name == "answered") answered = value; };
        dap.serverRequest = [](const QString& name, const QJsonValue&, QJsonValue& result) { result = QJsonObject{{"processId", 1}}; return name == "runInTerminal"; };
        dap.started = [&] {
            dap.request("launch", QJsonObject{{"program", "x"}}, [&](const QJsonValue& v, const auto& e) { CHECK(!e); body = v; });
            dap.request("bad", {}, [&](const auto&, const auto& e) { error = e->message; });
        };
        dap.start(tool("dap"));
        CHECK(wait([&] { return !error.isEmpty() && !answered.isUndefined() && !answered.isNull(); }));
        CHECK(body["program"] == "x" && events.first() == "stopped" && error == "no such thing" && answered["request_seq"] == 6 && answered["success"].toBool());
    }
    std::puts("PASS message frames, requests, timeouts, cancellation, restarts, leftovers and the debug adapter dialect");
}
