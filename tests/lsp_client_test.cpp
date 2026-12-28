// SPDX-License-Identifier: MPL-2.0
// The client against a small server that really keeps the text it is sent, and that can fail.
#include "lsp_client.hpp"
#include "check.h"
#include "qt_wait.hpp"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <cstdio>
#include <random>
#if defined(Q_OS_UNIX)
#include <csignal>
#endif
using namespace lab;
using State = LspClient::State;

namespace {
constexpr const char* kServer = R"PY(
import json, os, re, sys
mode = sys.argv[1]
def send(m):
    b = json.dumps({'jsonrpc': '2.0', **m}).encode(); sys.stdout.buffer.write(b'Content-Length: %d\r\n\r\n' % len(b) + b); sys.stdout.buffer.flush()
def read():
    n = None
    while (line := sys.stdin.buffer.readline().strip()): n = int(line.split(b':')[1])
    if n is None: sys.exit(1)
    return json.loads(sys.stdin.buffer.read(n))
docs, answers, seen, refused, asked = {}, {}, [], False, 0
def offset(units, p):  # in UTF-16 code units
    i = 0
    for _ in range(p['line']):
        while units[i] not in (10, 13): i += 1
        i += 2 if units[i:i + 2] == [13, 10] else 1
    return i + p['character']
units = lambda s: [int.from_bytes(s.encode('utf-16-le', 'surrogatepass')[i:i + 2], 'little') for i in range(0, 2 * len(s.encode('utf-16-le', 'surrogatepass')) // 2, 2)]
text = lambda u: b''.join(x.to_bytes(2, 'little') for x in u).decode('utf-16-le', 'surrogatepass')
def items(uri, word): return [{'range': {'start': {'line': n, 'character': m.start()}, 'end': {'line': n, 'character': m.end()}}, 'severity': 1, 'code': word if word != 'SEVEN' else 7, 'message': word}
                              for n, l in enumerate(docs[uri][1].split('\n')) for m in re.finditer(word, l)]
while True:
    m = read(); name, i, p = m.get('method'), m.get('id'), m.get('params') or {}
    ok = lambda r: send({'id': i, 'result': r})
    if name is None: answers[m['id']] = m; continue
    if 'textDocument' in p and i is None: seen.append(name.split('/')[1])
    if name == 'initialize':
        if mode == 'refuses': send({'id': i, 'error': {'code': 1, 'message': 'no such luck'}}); continue
        ok({'capabilities': {'textDocumentSync': {'openClose': True, 'change': 1 if mode == 'whole' else 2}, 'diagnosticProvider': {'identifier': 'a', 'interFileDependencies': True}}})
    elif name == 'my/open':
        assert p == {'solution': 'file:///x/My%20Game.sln', 'all': [True]}, p
        send({'id': 'c', 'method': 'workspace/configuration', 'params': {'items': [{'section': 'one'}, {'section': 'two'}]}})
        send({'id': 'r', 'method': 'client/registerCapability', 'params': {'registrations': [{'id': '1', 'method': 'textDocument/diagnostic', 'registerOptions': {'identifier': 'b'}}]}})
        send({'id': 'e', 'method': 'workspace/applyEdit', 'params': {}}); send({'id': 'x', 'method': 'strange/request'})
        assert not docs; send({'method': 'my/ready'})
    elif name == 'textDocument/didOpen':
        d = p['textDocument']; assert d['uri'] not in docs; docs[d['uri']] = [d['version'], d['text']]
        if 'CRASH' in d['text']: os._exit(3)
        for v in (d['version'], d['version'] - 1): send({'method': 'textDocument/publishDiagnostics', 'params': {'uri': d['uri'], 'version': v, 'diagnostics': items(d['uri'], 'PUSHED') if v == d['version'] else [{'range': {}, 'message': 'old'}]}})
    elif name == 'textDocument/didChange':
        d = docs[p['textDocument']['uri']]; assert p['textDocument']['version'] > d[0]; d[0] = p['textDocument']['version']
        for c in p['contentChanges']:
            assert ('range' in c) == (mode != 'whole')
            c['text'].encode() # half of a surrogate pair cannot be encoded
            if 'range' in c: u = units(d[1]); d[1] = text(u[:offset(u, c['range']['start'])] + units(c['text']) + u[offset(u, c['range']['end']):])
            else: d[1] = c['text']
        if 'CRASH' in d[1]: os._exit(3)
    elif name == 'textDocument/didClose': del docs[p['textDocument']['uri']]
    elif name == 'textDocument/diagnostic':
        uri, who = p['textDocument']['uri'], p['identifier']; asked += 1
        if who == 'b' and (not refused or 'ALWAYS' in docs[uri][1]): refused = True; send({'id': i, 'error': {'code': -32802, 'message': 'try again'}}); continue
        found = items(uri, 'BAD' if who == 'a' else 'SEVEN') + (items(uri, 'BAD') if who == 'b' else [])
        rid = who + str(hash(json.dumps(found)))
        ok({'kind': 'unchanged', 'resultId': rid} if p.get('previousResultId') == rid else {'kind': 'full', 'resultId': rid, 'items': found})
    elif name == 'textDocument/hover':
        if 'SLOW' in docs[p['textDocument']['uri']][1]: later = i; continue
        ok({'contents': [{'language': 'x', 'value': docs[p['textDocument']['uri']][1]}, 'and', {'kind': 'markdown', 'value': 'more'}]} if p['position']['line'] else {'contents': {'kind': 'markdown', 'value': docs[p['textDocument']['uri']][1]}})
    elif name == 'textDocument/completion': ok({'isIncomplete': True, 'items': [{'label': 'a', 'textEdit': {'range': {'start': {'line': 0, 'character': 1}, 'end': {'line': 0, 'character': 2}}, 'newText': 'abc'}}, {'label': 'b', 'kind': 5, 'preselect': True, 'insertText': 'b()', 'data': 9}]})
    elif name == 'completionItem/resolve': assert p['data'] == 9; ok({**p, 'documentation': {'kind': 'markdown', 'value': 'help'}, 'additionalTextEdits': [{'range': {'start': {'line': 0, 'character': 0}, 'end': {'line': 0, 'character': 0}}, 'newText': 'using X;\n'}]})
    elif name == 'textDocument/signatureHelp': ok({'signatures': [{'label': 'f()'}, {'label': 'f(int a, int a)', 'parameters': [{'label': 'int a'}, {'label': 'int a'}], 'activeParameter': 1}, {'label': 'g(x)', 'parameters': [{'label': [2, 3]}]}], 'activeSignature': 1, 'activeParameter': 0})
    elif name == 'textDocument/definition': ok([{'targetUri': 'gen://a', 'targetRange': {}, 'targetSelectionRange': {'start': {'line': 3, 'character': 4}, 'end': {'line': 3, 'character': 5}}}] if p['position']['line'] else {'uri': 'file:///b', 'range': {'start': {'line': 1, 'character': 2}, 'end': {'line': 1, 'character': 3}}})
    elif name == 'textDocument/references': ok(None)
    elif name == 'textDocument/rename':
        e = [{'range': {'start': {'line': 0, 'character': 0}, 'end': {'line': 0, 'character': 1}}, 'newText': p['newName']}]
        ok(None if p['newName'] == '' else {'changes': {'file:///a': e}} if p['newName'] == 'old' else {'documentChanges': [{'kind': 'rename', 'oldUri': 'file:///a', 'newUri': 'file:///c'}, {'textDocument': {'uri': 'file:///c'}, 'edits': e}, {'kind': 'create', 'uri': 'file:///n'}, {'kind': 'delete', 'uri': 'file:///o'}]})
    elif name == 'textDocument/codeAction': ok([{'title': 'menu', 'command': {'command': 'x'}}, {'title': 'no', 'disabled': {'reason': 'r'}}, {'title': 'fix', 'kind': 'quickfix', 'isPreferred': True, 'data': len(p['context']['diagnostics'])}, {'title': 'nothing', 'edit': {}}])
    elif name == 'codeAction/resolve': ok({**p, 'edit': {'documentChanges': [{'textDocument': {'uri': 'file:///a'}, 'edits': [{'range': {}, 'newText': str(p['data'])}]}]}})
    elif name == 'workspace/textDocumentContent': ok({'text': 'generated ' + p['uri']} if p['uri'] == 'gen://a' else {'text': json.dumps({'answers': answers, 'seen': seen, 'asked': asked})})
    elif name == 'shutdown': ok(None)
    elif name == 'exit': sys.exit(0)
)PY";

template <class T> struct Got { std::optional<T> value; QString error; };
template <class T> LspClient::Reply<T> into(Got<T>& got) {
    return [&got](const T& value, const QString& error) { CHECK(!got.value); got.value = value; got.error = error; };
}
template <class T, class F> Got<T> ask(F&& call) {
    Got<T> got;
    call(into(got));
    CHECK(!got.value); // never inside the call
    CHECK(wait([&] { return got.value.has_value(); }));
    return got;
}
void positions() {
    const QString text = QString::fromUtf8("ab\r\nc😀d\n\re");
    for (const auto& [offset, at] : {std::pair<qsizetype, LspPosition>{0, {0, 0}}, {2, {0, 2}}, {4, {1, 0}}, {7, {1, 3}}, {9, {2, 0}}, {10, {3, 0}}, {11, {3, 1}}})
        CHECK(LspClient::positionAt(text, offset) == at && LspClient::offsetAt(text, at) == offset);
    CHECK(LspClient::offsetAt(text, {0, 99}) == 2 && LspClient::offsetAt(text, {4, 0}) == -1 && LspClient::offsetAt(text, {-1, 0}) == -1);
    const auto apply = [](const QList<LspTextEdit>& edits) { return LspClient::apply("one\ntwo\n", edits); };
    CHECK(apply({{{{1, 0}, {1, 3}}, "2"}, {{{0, 0}, {0, 3}}, "1"}}) == QString("1\n2\n"));
    CHECK(apply({{{{0, 0}, {0, 0}}, "a"}, {{{0, 0}, {0, 0}}, "b"}, {{{2, 0}, {2, 0}}, "end"}}) == QString("abone\ntwo\nend"));
    CHECK(!apply({{{{0, 0}, {0, 2}}, "a"}, {{{0, 1}, {0, 3}}, "b"}}) && !apply({{{{0, 2}, {0, 1}}, ""}}) && !apply({{{{9, 0}, {9, 0}}, ""}}));
    CHECK(LspClient::uriOf("/a b/ü#.cs") == "file:///a%20b/%C3%BC%23.cs" && LspClient::pathOf("file:///a%20b/%C3%BC%23.cs") == "/a b/ü#.cs" && LspClient::pathOf("gen://a").isEmpty());
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    positions();
    QTemporaryDir folder;
    CHECK(folder.isValid());
    const auto write = [&](const QString& name, const QByteArray& bytes) {
        QFile file(folder.filePath(name));
        CHECK(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
        return file.fileName();
    };
    write("server.py", kServer);
    QString error;
    const auto server = [&](const QByteArray& mode) {
        const auto file = write("server.json", R"({"name": "Fake", "version": "1", "language": "fake", "command": ["{dotnet}", "{here}/server.py", ")" + mode + R"("],
            "environment": {"PYTHONUTF8": "1"}, "configuration": {"two": {"x": 2}}, "open": {"method": "my/open", "params": {"solution": "{solutionUri}", "all": [true]}}, "ready": "my/ready"})");
        const auto read = LanguageServer::read(file, {QStringLiteral(SAGE2_TEST_PYTHON), folder.path(), "/x/My Game.sln", folder.path()}, error);
        CHECK(read && read->name == "Fake" && read->command.environment.value("PYTHONUTF8") == "1");
        return *read;
    };
    for (const QByteArray bad : {"", "[]", "{", R"({"name": "a", "language": "b", "command": []})", R"({"name": "a", "language": "b", "command": [""]})", R"({"name": "a", "command": ["x"]})"})
        CHECK(!LanguageServer::read(write("bad.json", bad), {}, error) && error.contains("bad.json"));
    CHECK(!LanguageServer::read(folder.filePath("none.json"), {}, error));

    const QString a = "file:///a", b = "file:///b%20c";
    for (const char* mode : {"pieces", "whole"}) {
        LspClient client(server(mode));
        client.setDiagnosticDelay(5);
        client.setPolicy({10, 50, 2, 60000});
        QMap<QString, QStringList> shown;
        QMap<QString, int> published;
        int ready = 0;
        client.diagnostics = [&](const QString& uri, const QList<LspDiagnostic>& list) {
            ++published[uri];
            shown[uri].clear();
            for (const auto& d : list) shown[uri] << QString("%1:%2 %3").arg(d.range.start.line).arg(d.range.start.character).arg(d.code);
        };
        const auto shows = [&](const QString& uri, const QStringList& wanted) {
            const bool ok = wait([&] { return shown.contains(uri) && shown[uri] == wanted; });
            if (!ok) std::fprintf(stderr, "%s: shown for %s: %s\n", mode, qPrintable(uri), qPrintable(shown[uri].join(", ")));
            return ok;
        };
        QString reason;
        client.stateChanged = [&](State state, const QString& why) { ready += state == State::Ready; if (state == State::Loading) client.open("file:///early", "BAD"); if (!why.isEmpty()) reason = why; };
        client.open(a, "first"); // before it runs
        client.change(a, "a PUSHED\nBAD SEVEN");
        CHECK(!ask<QString>([&](auto r) { client.hover(a, {}, r); }).error.isEmpty());
        client.start();
        CHECK(wait([&] { return client.state() == State::Ready; }));
        CHECK(shows(a, (QStringList{"0:2 PUSHED", "1:0 BAD", "1:4 7"}))); // merged, and BAD only once
        CHECK(shows("file:///early", QStringList{"0:0 BAD"})); // opened while the project was loading
        client.open(b, "x");
        client.open("file:///b c", "BAD"); // the same file, written differently
        CHECK(shows(b, QStringList{"0:0 BAD"}));
        client.change(b, "good");
        CHECK(shows(b, {}));

        for (const char* face : {"-😀-", "-😁-", "-\U0001FA01-", "-\r\n-", "-\n-", "-\r-"}) { // these share halves
            client.change(b, QString::fromUtf8(face));
            CHECK(ask<QString>([&](auto r) { client.hover(b, {}, r); }).value == QString::fromUtf8(face));
        }
        // Whatever is typed, the server has the same text.
        std::mt19937 random{7};
        const QStringList bits{"a", "\n", "\r\n", "\r", QString::fromUtf8("😀"), QString::fromUtf8("😁"), QString::fromUtf8("é"), "BAD", "  "};
        QString text = "start";
        for (int i = 0; i < 400; ++i) {
            QList<uint> points = text.toUcs4();
            const auto from = static_cast<qsizetype>(random() % (points.size() + 1)), count = std::min<qsizetype>(static_cast<qsizetype>(random() % 6), points.size() - from);
            points.remove(from, count);
            text = QString::fromUcs4(reinterpret_cast<const char32_t*>(points.constData()), from) + bits[static_cast<int>(random() % bits.size())] +
                   QString::fromUcs4(reinterpret_cast<const char32_t*>(points.constData()) + from, points.size() - from);
            client.change(b, text);
            if (i % 10 == 0) CHECK(ask<QString>([&](auto r) { client.hover(b, {}, r); }).value == text);
        }

        const auto list = ask<LspCompletions>([&](auto r) { client.completion(b, {}, r); });
        CHECK(list.error.isEmpty() && list.value->incomplete && list.value->items.size() == 2 && list.value->items[0].edit->text == "abc" && list.value->items[1].text == "b()" && list.value->items[1].preselect);
        const auto full = ask<LspCompletion>([&](auto r) { client.resolve(list.value->items[1], r); });
        CHECK(full.value->documentation == "help" && full.value->additional.size() == 1 && full.value->additional[0].text == "using X;\n");
        CHECK(ask<QString>([&](auto r) { client.hover(a, {1, 0}, r); }).value == QString("```x\na PUSHED\nBAD SEVEN\n```\n\nand\n\nmore"));
        const auto help = ask<LspSignatures>([&](auto r) { client.signatures(a, {}, r); });
        CHECK(help.value->active == 1 && help.value->parameter == 1 && help.value->items[1].parameters == (QList<std::pair<int, int>>{{2, 7}, {9, 14}}) && help.value->items[2].parameters.first() == std::pair(2, 3));
        const auto link = ask<QList<LspLocation>>([&](auto r) { client.definition(a, {1, 0}, r); }), plain = ask<QList<LspLocation>>([&](auto r) { client.definition(a, {}, r); });
        CHECK(link.value->size() == 1 && link.value->first().uri == "gen://a" && link.value->first().range.start == (LspPosition{3, 4}) && plain.value->first().uri == "file:///b");
        CHECK(ask<QString>([&](auto r) { client.text("gen://a", r); }).value == QString("generated gen://a"));
        const auto none = ask<QList<LspLocation>>([&](auto r) { client.references(a, {}, r); });
        CHECK(none.error.isEmpty() && none.value->isEmpty());
        const auto renamed = ask<QList<LspChange>>([&](auto r) { client.rename(a, {}, "new", r); }), old = ask<QList<LspChange>>([&](auto r) { client.rename(a, {}, "old", r); });
        using Kind = LspChange::Kind;
        CHECK(renamed.value->size() == 4 && (*renamed.value)[0].kind == Kind::Rename && (*renamed.value)[0].newUri == "file:///c" && (*renamed.value)[1].edits[0].text == "new" && (*renamed.value)[2].kind == Kind::Create && (*renamed.value)[3].kind == Kind::Delete);
        CHECK(old.value->size() == 1 && old.value->first().uri == a && !ask<QList<LspChange>>([&](auto r) { client.rename(a, {}, "", r); }).error.isEmpty());
        const auto fixes = ask<QList<LspAction>>([&](auto r) { client.actions(a, {}, {LspDiagnostic{}, LspDiagnostic{}}, r); });
        CHECK(fixes.value->size() == 2 && fixes.value->first().title == "fix" && fixes.value->first().preferred);
        CHECK(ask<QList<LspChange>>([&](auto r) { client.edits(fixes.value->first(), r); }).value->first().edits[0].text == "2");
        CHECK(!ask<QList<LspChange>>([&](auto r) { client.edits((*fixes.value)[1], r); }).error.isEmpty());

        // An answer about text that is gone is not an answer.
        Got<QString> stale;
        client.hover(a, {}, into(stale));
        client.change(a, "ALWAYS BAD");
        CHECK(wait([&] { return stale.value.has_value(); }) && stale.error.contains("changed"));
        CHECK(shows(a, (QStringList{"0:2 PUSHED", "0:7 BAD"}))); // one provider never answers; the other still counts
        const auto quiet = published; // the last round may still be coming in for the other files
        QElapsedTimer clock;
        clock.start();
        CHECK(wait([&] { return clock.elapsed() > 1200; }) && published[a] == quiet[a]); // and it is not asked for ever
        for (const auto& uri : published.keys()) CHECK(published[uri] <= quiet[uri] + 1);

        client.saved(a);
        client.close(b);
        client.open(b, "again");
        const auto record = QJsonDocument::fromJson(ask<QString>([&](auto r) { client.text("record:", r); }).value->toUtf8()).object();
        CHECK(record["answers"]["c"]["result"] == (QJsonArray{QJsonValue::Null, QJsonObject{{"x", 2}}}) && record["answers"]["r"]["result"].isNull());
        CHECK(!record["answers"]["e"]["result"]["applied"].toBool(true) && record["answers"]["x"]["error"]["code"] == -32601);
        const auto seen = record["seen"].toArray();
        CHECK(seen.contains("didSave") && seen.contains("didClose") && seen.first() == "didOpen");

        CHECK(ready == 1 && reason.isEmpty()); // the server has had nothing to complain about and never restarted
        client.change(a, "unsaved BAD");
#if defined(Q_OS_UNIX)
        const auto pid = client.processId();
        ready = 0;
        Got<QString> lost;
        client.hover(a, {}, into(lost));
        ::kill(static_cast<pid_t>(pid), SIGSTOP); // so that it cannot answer before it dies
        ::kill(static_cast<pid_t>(pid), SIGKILL);
        CHECK(wait([&] { return ready == 1; }) && client.processId() != pid && lost.value);
        CHECK(ask<QString>([&](auto r) { client.hover(a, {}, r); }).value == QString("unsaved BAD") && ask<QString>([&](auto r) { client.hover(b, {}, r); }).value == QString("again"));
        CHECK(shows(a, QStringList{"0:8 BAD"}));
#endif
        ready = 0;
        client.restart();
        CHECK(wait([&] { return ready == 1; }) && ask<QString>([&](auto r) { client.hover(a, {}, r); }).value == QString("unsaved BAD"));
        client.change(a, "CRASH"); // each time that it is sent
        CHECK(wait([&] { return client.state() == State::Failed; }) && reason.contains("code 3"));
        client.change(a, "fine");
        client.start(); // the user tries again
        CHECK(wait([&] { return client.state() == State::Ready; }) && ask<QString>([&](auto r) { client.hover(a, {}, r); }).value == QString("fine"));
        client.stop();
        CHECK(wait([&] { return client.state() == State::Off; }) && client.processId() == 0);
    }
    {
        LspClient client(server("refuses"));
        QString reason;
        int failed = 0;
        client.stateChanged = [&](State state, const QString& why) { if (state == State::Failed) { ++failed; reason = why; } };
        client.start();
        CHECK(wait([&] { return failed == 1; }) && reason.contains("no such luck"));
        client.start(); // at once, while the first process is still leaving
        CHECK(wait([&] { return failed == 2 && client.processId() == 0; }));
    }
    std::puts("PASS positions, edits, text synchronisation, diagnostics, every request, stale answers, restarts and refusals");
}
