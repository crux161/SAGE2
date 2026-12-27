// SPDX-License-Identifier: MPL-2.0
// The LAB.3 exit check inside one program: language_server_test PROJECT SERVER.json DOTNET LOGS.
// tools/check_language_server.py makes the project and looks for processes that were left behind.
#include "lsp_client.hpp"
#include "check.h"
#include "project.hpp"
#include "qt_wait.hpp"
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <cstdio>
#if defined(Q_OS_UNIX)
#include <cerrno>
#include <csignal>
#endif
using namespace lab;
using State = LspClient::State;

namespace {
template <class T, class F> T ask(F&& call) {
    std::optional<T> value;
    QString problem;
    call([&](const T& v, const QString& error) { value = v; problem = error; });
    CHECK(wait([&] { return value.has_value(); }, 30000));
    if (!problem.isEmpty()) std::fprintf(stderr, "the server says: %s\n", qPrintable(problem));
    CHECK(problem.isEmpty());
    return *value;
}
QString read(const QString& path) {
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    return QString::fromUtf8(file.readAll());
}
void write(const QString& path, const QString& text) { // as editors do: a new file takes the place of the old one
    QSaveFile file(path);
    CHECK(file.open(QIODevice::WriteOnly) && file.write(text.toUtf8()) >= 0 && file.commit());
}
QString cut(const QString& text, const LspRange& r) {
    const auto from = LspClient::offsetAt(text, r.start), to = LspClient::offsetAt(text, r.end);
    CHECK(from >= 0 && to >= from);
    return text.sliced(from, to - from);
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const auto arguments = app.arguments();
    CHECK(arguments.size() == 5);
    sage2::project::Diagnostics found;
    const auto project = sage2::project::load_project(arguments[1].toStdString(), found);
    CHECK(project);
    const auto root = QString::fromStdString(project->root.string());
    const auto solutions = QDir(root).entryList({"*.sln"});
    CHECK(solutions.size() == 1);
    QString error;
    const auto server = LanguageServer::read(arguments[2], {arguments[3], root, root + '/' + solutions.first(), arguments[4]}, error);
    if (!server) std::fprintf(stderr, "%s\n", qPrintable(error));
    CHECK(server);

    const QString good = "using Sage2.Bindings;\nnamespace Orbit;\n\n[Sage2Script(\"Planter\")]\npublic sealed partial class Planter\n{\n"
                         "    public ulong Leaf = Sage2Assets.Tree_Mesh_Leaves;\n    public int Tick(Sage2InputState input) => (int)(input.buttons & Sage2Inputs.Jump);\n}\n";
    const QString bad = QString(good).replace("sealed partial", "sealed");
    const auto path = root + "/Scripts/Uses.cs", uri = LspClient::uriOf(path);
    write(path, good);
    const auto after = [&](const QString& text, const char* what, int more = 0) { const auto i = text.indexOf(QLatin1String(what)); CHECK(i >= 0); return LspClient::positionAt(text, i + static_cast<qsizetype>(qstrlen(what)) + more); };

    QElapsedTimer clock;
    clock.start();
    const auto step = [&](const char* what) { std::printf("%6.2f s  %s\n", static_cast<double>(clock.elapsed()) / 1000, what); std::fflush(stdout); };
    qint64 last = 0;
    {
        LspClient client(*server);
        client.setPolicy({100, 1000, 3, 60000});
        QStringList codes;
        QList<LspDiagnostic> list;
        int published = 0, ready = 0;
        client.log = [](const QString& text) { std::fprintf(stderr, "%s", qPrintable(text)); };
        client.stateChanged = [&](State state, const QString&) { ready += state == State::Ready; };
        client.diagnostics = [&](const QString& where, const QList<LspDiagnostic>& now) {
            CHECK(where == uri);
            ++published;
            list.clear();
            codes.clear();
            for (const auto& d : now) if (d.severity <= 2) { list << d; codes << d.code; }
        };
        const auto shows = [&](const QStringList& wanted) { const bool ok = wait([&] { return published && codes == wanted; }, 30000); if (!ok) std::fprintf(stderr, "shown: %s\n", qPrintable(codes.join(' '))); return ok; };
        client.open(uri, good);
        client.start();
        CHECK(wait([&] { return client.state() == State::Ready; }, 60000));
        step("the project is loaded");
        CHECK(shows({}));

        client.change(uri, bad);
        CHECK(shows({"SAGE2001"}));
        CHECK(cut(bad, list.first().range) == "Planter");
        step("SAGE2001 appears");
        const auto actions = ask<QList<LspAction>>([&](auto r) { client.actions(uri, list.first().range, list, r); });
        const auto fix = std::find_if(actions.begin(), actions.end(), [](const LspAction& a) { return a.title == "Make the class public and partial"; });
        CHECK(fix != actions.end());
        const auto changes = ask<QList<LspChange>>([&](auto r) { client.edits(*fix, r); });
        CHECK(changes.size() == 1 && LspClient::pathOf(changes.first().uri) == path);
        const auto fixed = LspClient::apply(bad, changes.first().edits);
        CHECK(fixed == good);
        client.change(uri, *fixed);
        CHECK(shows({}));
        step("its quick fix clears it");

        const auto labels = [&](LspPosition at) { QStringList out; for (const auto& i : ask<LspCompletions>([&](auto r) { client.completion(uri, at, r); }).items) out << i.label; return out; };
        const auto generated = labels(after(good, "Sage2Assets.")), sdk = labels(after(good, "(input."));
        CHECK(generated.contains("Tree_Mesh_Leaves") && generated.contains("Tree_Material_Bark") && sdk.contains("buttons") && sdk.contains("move_x"));
        step("generated and SDK names complete");

        const auto inside = ask<QList<LspLocation>>([&](auto r) { client.definition(uri, after(good, "Sage2Assets.", 3), r); });
        CHECK(inside.size() == 1 && LspClient::pathOf(inside.first().uri).isEmpty());
        const auto source = ask<QString>([&](auto r) { client.text(inside.first().uri, r); });
        CHECK(cut(source, inside.first().range) == "Tree_Mesh_Leaves");
        const auto type = ask<QList<LspLocation>>([&](auto r) { client.definition(uri, after(good, "Tick(", 4), r); });
        CHECK(type.size() == 1 && cut(read(LspClient::pathOf(type.first().uri)), type.first().range) == "Sage2InputState");
        step("jumps into generated code and the SDK");

        CHECK(ask<QString>([&](auto r) { client.hover(uri, after(good, "Sage2Assets.", 3), r); }).contains("Tree/Mesh/Leaves"));
        const auto call = QString(good).replace("Sage2Inputs.Jump);", "Sage2Inputs.Jump) + Tick(input);");
        client.change(uri, call);
        const auto help = ask<LspSignatures>([&](auto r) { client.signatures(uri, after(call, "+ Tick("), r); });
        CHECK(help.items.size() == 1 && help.items[0].parameters.size() == 1);
        const auto span = help.items[0].parameters[0];
        CHECK(help.items[0].label.sliced(span.first, span.second - span.first).endsWith("input"));
        CHECK(ask<QList<LspLocation>>([&](auto r) { client.references(uri, after(call, "public int Ti"), r); }).size() == 2);
        const auto renamed = ask<QList<LspChange>>([&](auto r) { client.rename(uri, after(call, "public int Ti"), "Step", r); });
        CHECK(renamed.size() == 1 && LspClient::apply(call, renamed.first().edits) == QString(call).replace("Tick(", "Step("));
        client.change(uri, good);
        CHECK(shows({}));
        step("hover, signature, references and rename");

        const auto metadata = root + "/.sage2/project.meta.json", names = read(metadata);
        write(metadata, QString(names).replace("Tree/Mesh/Leaves", "Tree/Mesh/Needles"));
        CHECK(shows({"CS0117"}));
        write(metadata, names);
        CHECK(shows({}));
        step("a renamed asset is noticed, and its return");

        client.change(uri, bad); // not saved
        CHECK(shows({"SAGE2001"}));
        last = client.processId();
        CHECK(last > 0);
#if defined(Q_OS_UNIX)
        ready = published = 0;
        codes.clear();
        CHECK(::kill(static_cast<pid_t>(last), SIGKILL) == 0);
        CHECK(wait([&] { return ready == 1; }, 60000) && client.processId() != last);
        CHECK(shows({"SAGE2001"}));
        step("killed, it is back with the unsaved text");
#endif
        last = client.processId();
        client.stop();
        CHECK(wait([&] { return client.state() == State::Off; }));
#if defined(Q_OS_UNIX)
        CHECK(::kill(static_cast<pid_t>(last), 0) != 0 && errno == ESRCH);
#endif
        step("stopped");
        ready = 0;
        client.start(); // and once more, to be destroyed while it runs
        CHECK(wait([&] { return ready == 1; }, 60000));
        last = client.processId();
    }
#if defined(Q_OS_UNIX)
    CHECK(::kill(static_cast<pid_t>(last), 0) != 0 && errno == ESRCH);
#endif
    step("closed while running");
    std::puts("PASS language server with a real project");
}
