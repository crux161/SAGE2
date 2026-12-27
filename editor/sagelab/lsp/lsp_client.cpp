// SPDX-License-Identifier: MPL-2.0
#include "lsp_client.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <algorithm>

namespace lab {
namespace {
QJsonObject json(LspPosition p) { return {{"line", p.line}, {"character", p.character}}; }
QJsonObject json(const LspRange& r) { return {{"start", json(r.start)}, {"end", json(r.end)}}; }
LspPosition position(const QJsonValue& v) { return {v["line"].toInt(), v["character"].toInt()}; }
LspRange range(const QJsonValue& v) { return {position(v["start"]), position(v["end"])}; }
QJsonObject place(const QString& uri, LspPosition at) { return {{"textDocument", QJsonObject{{"uri", uri}}}, {"position", json(at)}}; }
QString words(const QJsonValue& v) { // a string, MarkupContent, MarkedString, or a list of those
    if (v.isString()) return v.toString();
    if (v.isArray()) {
        QStringList parts;
        for (const QJsonValue part : v.toArray()) parts << words(part);
        return parts.join("\n\n");
    }
    return v["language"].isString() ? "```" + v["language"].toString() + '\n' + v["value"].toString() + "\n```" : v["value"].toString();
}
QList<LspTextEdit> edits(const QJsonValue& v) {
    QList<LspTextEdit> out;
    for (const QJsonValue e : v.toArray()) out.append({range(e["range"]), e["newText"].toString()});
    return out;
}
QList<LspDiagnostic> problems(const QJsonValue& v) {
    QList<LspDiagnostic> out;
    for (const QJsonValue d : v.toArray()) {
        const auto code = d["code"];
        out.append({range(d["range"]), d["severity"].toInt(1), code.isDouble() ? QString::number(code.toInteger()) : code.toString(), d["message"].toString(), d["source"].toString(), d.toObject()});
    }
    return out;
}
QList<LspLocation> locations(const QJsonValue& v) {
    QList<LspLocation> out;
    for (const QJsonValue l : v.isArray() ? v.toArray() : v.isObject() ? QJsonArray{v} : QJsonArray{}) {
        if (l["targetUri"].isString()) out.append({l["targetUri"].toString(), range(l["targetSelectionRange"])});
        else out.append({l["uri"].toString(), range(l["range"])});
    }
    return out;
}
QList<LspChange> changes(const QJsonValue& v) {
    QList<LspChange> out;
    for (const QJsonValue c : v["documentChanges"].toArray()) {
        const auto kind = c["kind"].toString();
        if (kind == "create") out.append({LspChange::Kind::Create, c["uri"].toString(), {}, {}});
        else if (kind == "rename") out.append({LspChange::Kind::Rename, c["oldUri"].toString(), c["newUri"].toString(), {}});
        else if (kind == "delete") out.append({LspChange::Kind::Delete, c["uri"].toString(), {}, {}});
        else out.append({LspChange::Kind::Edit, c["textDocument"]["uri"].toString(), {}, edits(c["edits"])});
    }
    if (!v["documentChanges"].isArray()) {
        const auto map = v["changes"].toObject();
        for (auto i = map.begin(); i != map.end(); ++i) out.append({LspChange::Kind::Edit, i.key(), {}, edits(i.value())});
    }
    return out;
}
LspCompletion completionItem(const QJsonObject& o) {
    LspCompletion c;
    c.label = o["label"].toString();
    c.detail = o["detail"].toString();
    c.documentation = words(o["documentation"]);
    c.filterText = o["filterText"].toString(c.label);
    c.sortText = o["sortText"].toString(c.label);
    c.kind = o["kind"].toInt();
    c.preselect = o["preselect"].toBool();
    c.text = o["insertText"].toString(c.label);
    if (const auto e = o["textEdit"]; e.isObject()) c.edit = LspTextEdit{range(e["range"].isObject() ? e["range"] : e["replace"]), e["newText"].toString()};
    c.additional = edits(o["additionalTextEdits"]);
    c.raw = o;
    return c;
}
QJsonValue fill(const QJsonValue& v, const QList<std::pair<QString, QString>>& names) {
    if (v.isString()) {
        auto s = v.toString();
        for (const auto& [name, value] : names) s.replace(name, value);
        return s;
    }
    if (v.isArray()) {
        QJsonArray out;
        for (const QJsonValue i : v.toArray()) out.append(fill(i, names));
        return out;
    }
    if (v.isObject()) {
        QJsonObject out;
        const auto o = v.toObject();
        for (auto i = o.begin(); i != o.end(); ++i) out[i.key()] = fill(i.value(), names);
        return out;
    }
    return v;
}
// The one range in which two texts differ. Never cuts a surrogate pair or a CR LF in half.
std::pair<qsizetype, qsizetype> common(const QString& a, const QString& b) {
    const auto shorter = std::min(a.size(), b.size());
    qsizetype front = 0, back = 0;
    while (front < shorter && a[front] == b[front]) ++front;
    if (front && (a[front - 1].isHighSurrogate() || a[front - 1] == '\r')) --front;
    while (back < shorter - front && a[a.size() - back - 1] == b[b.size() - back - 1]) ++back;
    if (back && (a[a.size() - back].isLowSurrogate() || a[a.size() - back] == '\n')) --back;
    return {front, back};
}
} // namespace

std::optional<LanguageServer> LanguageServer::read(const QString& path, const Places& places, QString& error) {
    const auto fail = [&](const QString& why) { error = path + ": " + why; return std::nullopt; };
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return fail(file.errorString());
    if (file.size() > 1024 * 1024) return fail("is too large");
    QJsonParseError parse{};
    const auto document = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError) return fail(parse.errorString());
    const auto root = fill(document.object(), {{"{here}", QFileInfo(path).absolutePath()}, {"{dotnet}", places.dotnet}, {"{project}", places.project}, {"{logs}", places.logs},
                                               {"{solutionUri}", LspClient::uriOf(places.solution)}, {"{solution}", places.solution}});
    LanguageServer s;
    s.name = root["name"].toString();
    s.version = root["version"].toString();
    s.languageId = root["language"].toString();
    for (const QJsonValue part : root["command"].toArray()) s.command.arguments << part.toString();
    if (s.name.isEmpty() || s.languageId.isEmpty() || s.command.arguments.isEmpty() || s.command.arguments.first().isEmpty()) return fail("needs a name, a language and a command");
    s.command.program = s.command.arguments.takeFirst();
    s.command.directory = places.project;
    s.command.environment = QProcessEnvironment::systemEnvironment();
    auto& env = s.command.environment;
    if (QFileInfo dotnet(places.dotnet); dotnet.isAbsolute()) {
        // The server finds the SDK, and with it the compiler of the build, through these.
        env.insert("DOTNET_ROOT", dotnet.absolutePath());
        env.insert("PATH", QDir::toNativeSeparators(dotnet.absolutePath()) + QDir::listSeparator() + env.value("PATH"));
    }
    env.insert("DOTNET_CLI_TELEMETRY_OPTOUT", "1");
    env.insert("DOTNET_NOLOGO", "1");
    env.insert("MSBUILDDISABLENODEREUSE", "1");
    const auto more = root["environment"].toObject();
    for (auto i = more.begin(); i != more.end(); ++i) env.insert(i.key(), i.value().toString());
    s.configuration = root["configuration"].toObject();
    s.openMethod = root["open"]["method"].toString();
    s.openParameters = root["open"]["params"];
    s.readyMethod = root["ready"].toString();
    return s;
}

QString LspClient::uriOf(const QString& path) { return path.isEmpty() ? QString() : QString::fromLatin1(QUrl::fromLocalFile(path).toEncoded()); }
QString LspClient::pathOf(const QString& uri) {
    const QUrl url(uri);
    return url.isLocalFile() ? url.toLocalFile() : QString();
}
QString LspClient::key(const QString& uri) { // servers escape other characters than Qt does
    const auto path = pathOf(uri);
    return path.isEmpty() ? uri : uriOf(path);
}
LspPosition LspClient::positionAt(const QString& text, qsizetype offset) {
    int line = 0;
    qsizetype start = 0;
    for (qsizetype i = 0; i < offset && i < text.size(); ++i)
        if (text[i] == '\n' || (text[i] == '\r' && (i + 1 == text.size() || text[i + 1] != '\n'))) { ++line; start = i + 1; }
    return {line, static_cast<int>(offset - start)};
}
qsizetype LspClient::offsetAt(const QString& text, LspPosition at) {
    if (at.line < 0 || at.character < 0) return -1;
    qsizetype i = 0;
    for (int line = 0; line < at.line; ++i) {
        if (i >= text.size()) return -1;
        if (text[i] == '\n' || (text[i] == '\r' && (i + 1 == text.size() || text[i + 1] != '\n'))) ++line;
    }
    auto end = i;
    while (end < text.size() && text[end] != '\n' && text[end] != '\r') ++end;
    return std::min(i + at.character, end); // past the end of a line means its end
}
std::optional<QString> LspClient::apply(const QString& text, const QList<LspTextEdit>& edits) {
    struct Piece { qsizetype from, to; QString text; };
    QList<Piece> pieces;
    for (const auto& e : edits) {
        pieces.append({offsetAt(text, e.range.start), offsetAt(text, e.range.end), e.text});
        if (pieces.last().from < 0 || pieces.last().to < pieces.last().from) return {};
    }
    std::stable_sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.from < b.from; });
    QString out;
    qsizetype done = 0;
    for (const auto& p : pieces) {
        if (p.from < done) return {}; // they overlap
        out += QStringView(text).sliced(done, p.from - done);
        out += p.text;
        done = p.to;
    }
    return out + QStringView(text).sliced(done);
}

LspClient::LspClient(LanguageServer server, QObject* parent) : QObject(parent), server_{std::move(server)} {
    rpc_.started = [this] { initialize(); };
    rpc_.notification = [this](const QString& m, const QJsonValue& p) { notified(m, p); };
    rpc_.serverRequest = [this](const QString& m, const QJsonValue& p, QJsonValue& r) { return answer(m, p, r); };
    rpc_.diagnostic = [this](const QString& text) { if (log) log(text); };
    rpc_.stateChanged = [this](JsonRpcStdioTransport::State state, const QString& reason) {
        using S = JsonRpcStdioTransport::State;
        if (state == S::Running || state == S::Starting) return;
        pullTimer_.stop();
        loadTimer_.stop();
        for (auto& d : documents_) { d.sent = false; d.asking.clear(); d.pulled.clear(); d.pushed.clear(); }
        if (state == S::Waiting && state_ == State::Stopping) { rpc_.stop(); return; }
        if (state == S::Waiting) change(State::Waiting, reason);
        if (state == S::Failed) change(State::Failed, reason);
        if (state == S::Stopped && state_ != State::Failed) change(State::Off, reason);
        if (state == S::Stopped && std::exchange(again_, false)) start();
    };
    pullTimer_.setSingleShot(true);
    connect(&pullTimer_, &QTimer::timeout, this, &LspClient::pullAll);
    loadTimer_.setSingleShot(true);
    connect(&loadTimer_, &QTimer::timeout, this, [this] {
        if (log) log("The language server has not said that it has read the project. Going on without.\n");
        loaded();
    });
}
LspClient::~LspClient() {
    if (state_ == State::Off || state_ == State::Failed) return;
    rpc_.stateChanged = {};
    rpc_.request("shutdown", {}, {});
    rpc_.notify("exit", {});
}
void LspClient::change(State state, const QString& reason) {
    if (state_ == state) return;
    state_ = state;
    if (stateChanged) stateChanged(state, reason);
}
void LspClient::start() {
    // The last process may still be on its way out, also after a failure.
    if (state_ == State::Stopping || rpc_.state() == JsonRpcStdioTransport::State::Stopping) { again_ = true; return; }
    if (state_ != State::Off && state_ != State::Failed) return;
    change(State::Starting);
    rpc_.start(server_.command);
}
void LspClient::restart() {
    if (state_ == State::Off || state_ == State::Failed) { start(); return; }
    stop();
    if (state_ == State::Off) start();
    else again_ = true;
}
void LspClient::stop() {
    again_ = false;
    if (state_ == State::Off || state_ == State::Stopping || state_ == State::Failed) return;
    change(State::Stopping);
    if (rpc_.state() != JsonRpcStdioTransport::State::Running) { rpc_.stop(); return; }
    rpc_.request("shutdown", {}, [this](const auto&, const auto&) { rpc_.notify("exit", {}); rpc_.stop(); }, 3000);
}

void LspClient::initialize() {
    if (state_ == State::Stopping) return;
    change(State::Starting);
    capabilities_ = {};
    registrations_.clear();
    const auto folder = uriOf(server_.command.directory);
    const auto dynamic = QJsonObject{{"dynamicRegistration", true}};
    const auto markdown = QJsonArray{"markdown", "plaintext"};
    // No didChangeWatchedFiles: the server then watches the project's files itself.
    const QJsonObject capabilities{
        {"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}},
        {"window", QJsonObject{{"workDoneProgress", true}}},
        {"workspace", QJsonObject{{"configuration", true}, {"workspaceFolders", true}, {"diagnostics", QJsonObject{{"refreshSupport", true}}}, {"textDocumentContent", dynamic},
                                  {"workspaceEdit", QJsonObject{{"documentChanges", true}, {"resourceOperations", QJsonArray{"create", "rename", "delete"}}}}}},
        {"textDocument", QJsonObject{
            {"synchronization", QJsonObject{{"didSave", true}}}, {"publishDiagnostics", QJsonObject{{"versionSupport", true}}}, {"diagnostic", dynamic},
            {"completion", QJsonObject{{"completionItem", QJsonObject{{"documentationFormat", markdown}, {"preselectSupport", true},
                {"resolveSupport", QJsonObject{{"properties", QJsonArray{"documentation", "detail", "additionalTextEdits"}}}}}}}},
            {"hover", QJsonObject{{"contentFormat", markdown}}},
            {"signatureHelp", QJsonObject{{"signatureInformation", QJsonObject{{"documentationFormat", markdown}, {"activeParameterSupport", true},
                {"parameterInformation", QJsonObject{{"labelOffsetSupport", true}}}}}}},
            {"definition", QJsonObject{{"linkSupport", true}}}, {"references", QJsonObject{}}, {"rename", QJsonObject{}},
            {"codeAction", QJsonObject{{"dataSupport", true}, {"isPreferredSupport", true}, {"resolveSupport", QJsonObject{{"properties", QJsonArray{"edit"}}}},
                {"codeActionLiteralSupport", QJsonObject{{"codeActionKind", QJsonObject{{"valueSet", QJsonArray{"quickfix", "refactor", "source"}}}}}}}}}}};
    const QJsonObject parameters{{"processId", QCoreApplication::applicationPid()}, {"clientInfo", QJsonObject{{"name", "SAGE Lab"}}}, {"rootUri", folder},
        {"workspaceFolders", QJsonArray{QJsonObject{{"uri", folder}, {"name", QDir(server_.command.directory).dirName()}}}}, {"capabilities", capabilities}};
    rpc_.request("initialize", parameters, [this](const QJsonValue& result, const std::optional<JsonRpcStdioTransport::Error>& error) {
        if (state_ != State::Starting) return;
        if (error) {
            if (error->code == JsonRpcStdioTransport::kLost) return; // it ended, and the transport sees to that
            change(State::Failed, "the language server does not start: " + error->message);
            rpc_.stop();
            return;
        }
        capabilities_ = result["capabilities"].toObject();
        rpc_.notify("initialized", QJsonObject{});
        if (!server_.openMethod.isEmpty()) rpc_.notify(server_.openMethod, server_.openParameters);
        change(State::Loading);
        if (server_.readyMethod.isEmpty()) loaded();
        else loadTimer_.start(120000);
    }, 60000);
}
void LspClient::loaded() {
    if (state_ != State::Loading) return;
    loadTimer_.stop();
    // Only now: a file that arrives before its project is treated as a loose one, without the SDK.
    for (auto i = documents_.begin(); i != documents_.end(); ++i) sendOpen(i.key(), i.value());
    pullTimer_.start(0);
    change(State::Ready);
}

void LspClient::sendOpen(const QString& uri, Document& d) {
    d.sent = true;
    d.failures = 0;
    rpc_.notify("textDocument/didOpen", QJsonObject{{"textDocument", QJsonObject{{"uri", uri}, {"languageId", server_.languageId}, {"version", ++d.version}, {"text", d.text}}}});
}
void LspClient::open(const QString& name, const QString& text) {
    const auto uri = key(name);
    if (documents_.contains(uri)) { change(uri, text); return; }
    auto& d = documents_[uri];
    d.text = text;
    if (state_ != State::Ready) return;
    sendOpen(uri, d);
    pullTimer_.start(0);
}
void LspClient::change(const QString& name, const QString& text) {
    const auto uri = key(name);
    const auto it = documents_.find(uri);
    if (it == documents_.end() || it->text == text) return;
    const auto [front, back] = common(it->text, text);
    const LspRange replaced{positionAt(it->text, front), positionAt(it->text, it->text.size() - back)};
    it->text = text;
    ++it->version;
    it->failures = 0;
    if (!it->sent) return;
    const QJsonValue sync = capabilities_["textDocumentSync"];
    const bool pieces = (sync.isObject() ? sync["change"] : sync).toInt() == 2;
    const QJsonObject piece = pieces ? QJsonObject{{"range", json(replaced)}, {"text", text.sliced(front, text.size() - back - front)}} : QJsonObject{{"text", text}};
    rpc_.notify("textDocument/didChange", QJsonObject{{"textDocument", QJsonObject{{"uri", uri}, {"version", it->version}}}, {"contentChanges", QJsonArray{piece}}});
    pullTimer_.start(delay_);
}
void LspClient::saved(const QString& name) {
    const auto it = documents_.constFind(key(name));
    if (it != documents_.cend() && it->sent) rpc_.notify("textDocument/didSave", QJsonObject{{"textDocument", QJsonObject{{"uri", it.key()}}}});
}
void LspClient::close(const QString& name) {
    const auto uri = key(name);
    const auto it = documents_.find(uri);
    if (it == documents_.end()) return;
    for (const auto id : it->asking) rpc_.cancel(id);
    if (it->sent) rpc_.notify("textDocument/didClose", QJsonObject{{"textDocument", QJsonObject{{"uri", uri}}}});
    documents_.erase(it);
}

qint64 LspClient::ask(const QString& method, const QJsonObject& parameters, Raw reply, const QString& uri, int timeout) {
    if (state_ != State::Ready) {
        QTimer::singleShot(0, this, [reply = std::move(reply)] { reply({}, "the language server is not ready"); });
        return 0;
    }
    const auto document = documents_.constFind(uri);
    const int version = document == documents_.cend() ? -1 : document->version;
    return rpc_.request(method, parameters, [this, uri, version, reply = std::move(reply)](const QJsonValue& value, const std::optional<JsonRpcStdioTransport::Error>& error) {
        const auto now = documents_.constFind(uri);
        if (error) reply({}, error->message.isEmpty() ? QString("the language server failed") : error->message);
        else if (version >= 0 && (now == documents_.cend() || now->version != version)) reply({}, "the text has changed");
        else reply(value, {});
    }, timeout);
}
qint64 LspClient::completion(const QString& name, LspPosition at, Reply<LspCompletions> reply) {
    const auto uri = key(name);
    return ask("textDocument/completion", place(uri, at), [reply = std::move(reply)](const QJsonValue& v, const QString& error) {
        LspCompletions out;
        out.incomplete = v["isIncomplete"].toBool();
        for (const QJsonValue i : (v.isArray() ? v : v["items"]).toArray()) out.items.append(completionItem(i.toObject()));
        reply(out, error);
    }, uri);
}
qint64 LspClient::resolve(const LspCompletion& item, Reply<LspCompletion> reply) {
    return ask("completionItem/resolve", item.raw, [reply = std::move(reply)](const QJsonValue& v, const QString& error) { reply(completionItem(v.toObject()), error); });
}
qint64 LspClient::hover(const QString& name, LspPosition at, Reply<QString> reply) {
    const auto uri = key(name);
    return ask("textDocument/hover", place(uri, at), [reply = std::move(reply)](const QJsonValue& v, const QString& error) { reply(words(v["contents"]), error); }, uri);
}
qint64 LspClient::signatures(const QString& name, LspPosition at, Reply<LspSignatures> reply) {
    const auto uri = key(name);
    return ask("textDocument/signatureHelp", place(uri, at), [reply = std::move(reply)](const QJsonValue& v, const QString& error) {
        LspSignatures out;
        for (const QJsonValue s : v["signatures"].toArray()) {
            LspSignature one{s["label"].toString(), words(s["documentation"]), {}};
            qsizetype from = 0;
            for (const QJsonValue p : s["parameters"].toArray()) {
                const auto label = p["label"];
                std::pair<int, int> span{label[0].toInt(), label[1].toInt()};
                if (label.isString()) {
                    const auto found = one.label.indexOf(label.toString(), from);
                    span = found < 0 ? std::pair{0, 0} : std::pair{static_cast<int>(found), static_cast<int>(found + label.toString().size())};
                }
                from = span.second;
                one.parameters.append(span);
            }
            out.items.append(one);
        }
        out.active = v["activeSignature"].toInt();
        out.parameter = v["activeParameter"].toInt();
        if (const auto own = v["signatures"][out.active]["activeParameter"]; own.isDouble()) out.parameter = own.toInt();
        reply(out, error);
    }, uri);
}
qint64 LspClient::definition(const QString& name, LspPosition at, Reply<QList<LspLocation>> reply) {
    const auto uri = key(name);
    return ask("textDocument/definition", place(uri, at), [reply = std::move(reply)](const QJsonValue& v, const QString& error) { reply(locations(v), error); }, uri);
}
qint64 LspClient::references(const QString& name, LspPosition at, Reply<QList<LspLocation>> reply) {
    const auto uri = key(name);
    auto parameters = place(uri, at);
    parameters["context"] = QJsonObject{{"includeDeclaration", true}};
    return ask("textDocument/references", parameters, [reply = std::move(reply)](const QJsonValue& v, const QString& error) { reply(locations(v), error); }, uri);
}
qint64 LspClient::rename(const QString& name, LspPosition at, const QString& to, Reply<QList<LspChange>> reply) {
    const auto uri = key(name);
    auto parameters = place(uri, at);
    parameters["newName"] = to;
    return ask("textDocument/rename", parameters, [reply = std::move(reply)](const QJsonValue& v, const QString& error) {
        reply(changes(v), error.isEmpty() && v.isNull() ? QString("this cannot be renamed") : error);
    }, uri);
}
qint64 LspClient::actions(const QString& name, LspRange where, const QList<LspDiagnostic>& problems, Reply<QList<LspAction>> reply) {
    const auto uri = key(name);
    QJsonArray raw;
    for (const auto& p : problems) raw.append(p.raw);
    return ask("textDocument/codeAction", {{"textDocument", QJsonObject{{"uri", uri}}}, {"range", json(where)}, {"context", QJsonObject{{"diagnostics", raw}}}},
        [reply = std::move(reply)](const QJsonValue& v, const QString& error) {
            QList<LspAction> out;
            // Those with a command need more than an edit, such as a second menu that only the server's own editor has.
            for (const QJsonValue a : v.toArray())
                if (a["command"].isUndefined() && !a["disabled"].isObject()) out.append({a["title"].toString(), a["kind"].toString(), a["isPreferred"].toBool(), a.toObject()});
            reply(out, error);
        }, uri);
}
qint64 LspClient::edits(const LspAction& action, Reply<QList<LspChange>> reply) {
    const auto done = [reply = std::move(reply)](const QJsonValue& v, const QString& error) {
        const auto out = changes(v["edit"]);
        reply(out, error.isEmpty() && out.isEmpty() ? QString("the action changes nothing") : error);
    };
    if (!action.raw["edit"].isObject()) return ask("codeAction/resolve", action.raw, done);
    QTimer::singleShot(0, this, [done, raw = action.raw] { done(raw, {}); });
    return 0;
}
qint64 LspClient::text(const QString& uri, Reply<QString> reply) {
    return ask("workspace/textDocumentContent", {{"uri", uri}}, [reply = std::move(reply)](const QJsonValue& v, const QString& error) { reply(v["text"].toString(), error); });
}

bool LspClient::answer(const QString& method, const QJsonValue& p, QJsonValue& result) {
    if (method == "workspace/configuration") {
        QJsonArray out;
        for (const QJsonValue i : p["items"].toArray()) {
            const auto value = server_.configuration[i["section"].toString()];
            out.append(value.isUndefined() ? QJsonValue() : value);
        }
        result = out;
    } else if (method == "client/registerCapability") {
        for (const QJsonValue r : p["registrations"].toArray()) registrations_[r["id"].toString()] = {r["method"].toString(), r["registerOptions"].toObject()};
        if (state_ == State::Ready) pullTimer_.start(delay_);
    } else if (method == "client/unregisterCapability") {
        for (const QJsonValue r : p["unregisterations"].toArray()) registrations_.remove(r["id"].toString()); // spelled like this in the protocol
    } else if (method == "workspace/workspaceFolders") {
        result = QJsonArray{QJsonObject{{"uri", uriOf(server_.command.directory)}, {"name", QDir(server_.command.directory).dirName()}}};
    } else if (method == "workspace/applyEdit") {
        result = QJsonObject{{"applied", false}, {"failureReason", "only changes that the user asked for are made"}};
    } else if (method == "workspace/diagnostic/refresh") {
        if (state_ == State::Ready) pullTimer_.start(delay_);
    } else if (method != "window/workDoneProgress/create" && method != "window/showMessageRequest" && !(method.startsWith("workspace/") && method.endsWith("/refresh"))) return false;
    return true;
}
void LspClient::notified(const QString& method, const QJsonValue& p) {
    if (!server_.readyMethod.isEmpty() && method == server_.readyMethod) loaded();
    else if (method == "textDocument/publishDiagnostics") {
        const auto uri = key(p["uri"].toString());
        const auto it = documents_.find(uri);
        if (it == documents_.end() || !it->sent || (p["version"].isDouble() && p["version"].toInt() != it->version)) return;
        it->pushed = problems(p["diagnostics"]);
        publish(uri);
    } else if ((method == "window/logMessage" || method == "window/showMessage") && log) log(p["message"].toString() + '\n');
}
void LspClient::pullAll() {
    for (const auto& uri : documents_.keys()) pull(uri); // a change in one file can break another
}
void LspClient::pull(const QString& uri) {
    const auto it = documents_.find(uri);
    if (state_ != State::Ready || it == documents_.end()) return;
    for (const auto id : std::exchange(it->asking, {})) rpc_.cancel(id);
    QSet<QString> providers;
    if (const QJsonValue own = capabilities_["diagnosticProvider"]; own.isObject()) providers.insert(own["identifier"].toString());
    for (const auto& [method, options] : registrations_) if (method == "textDocument/diagnostic") providers.insert(options["identifier"].toString());
    for (const auto& gone : it->pulled.keys()) if (!providers.contains(gone)) it->pulled.remove(gone);
    it->remaining = static_cast<int>(providers.size());
    for (const auto& provider : providers) {
        QJsonObject parameters{{"textDocument", QJsonObject{{"uri", uri}}}};
        if (!provider.isEmpty()) parameters["identifier"] = provider;
        if (const auto& last = it->pulled[provider].first; !last.isEmpty()) parameters["previousResultId"] = last;
        it->asking << ask("textDocument/diagnostic", parameters, [this, uri, provider](const QJsonValue& v, const QString& error) {
            const auto d = documents_.find(uri);
            if (d == documents_.end() || state_ != State::Ready) return;
            if (!error.isEmpty() && ++d->failures <= 5) {
                // Usually "try again": something else changed under it. What was known stays until then.
                if (!pullTimer_.isActive()) pullTimer_.start(std::max(delay_, 500));
                return;
            }
            auto& [id, items] = d->pulled[provider];
            if (!error.isEmpty()) {
                items.clear(); // they are about text that is gone
                id.clear();
                if (log) log("No diagnostics from " + provider + ": " + error + '\n');
            } else {
                if (v["kind"].toString() != "unchanged") items = problems(v["items"]);
                id = v["resultId"].toString();
            }
            if (--d->remaining == 0) { d->asking.clear(); publish(uri); }
        }, uri, 60000);
    }
}
void LspClient::publish(const QString& uri) {
    const auto& d = documents_[uri];
    QList<LspDiagnostic> all;
    const auto add = [&](const QList<LspDiagnostic>& more) {
        for (const auto& m : more)
            if (std::none_of(all.cbegin(), all.cend(), [&](const LspDiagnostic& a) { return a.range == m.range && a.code == m.code && a.message == m.message; })) all.append(m);
    };
    add(d.pushed);
    for (const auto& [id, items] : d.pulled) add(items);
    std::stable_sort(all.begin(), all.end(), [](const LspDiagnostic& a, const LspDiagnostic& b) {
        return std::pair{a.range.start.line, a.range.start.character} < std::pair{b.range.start.line, b.range.start.character};
    });
    if (diagnostics) diagnostics(uri, all);
}
} // namespace lab
