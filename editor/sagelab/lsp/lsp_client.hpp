// SPDX-License-Identifier: MPL-2.0
// Keeps open files in step with a language server and asks it questions. Qt Core only, and nothing here
// knows C# or SAGE2: which server runs, and how, comes from a server.json file (docs/LANGUAGE_SERVER.md).
#pragma once
#include "json_rpc.hpp"
#include <QList>
#include <QMap>
#include <QSet>
#include <functional>
#include <optional>
#include <utility>

namespace lab {
struct LanguageServer {
    struct Places { QString dotnet, project, solution, logs; };
    QString name, version, languageId;
    JsonRpcStdioTransport::Command command;
    QJsonObject configuration;      // answers to workspace/configuration, by section
    QString openMethod, readyMethod; // both optional: how it is told about the solution, and says that it has read it
    QJsonValue openParameters;
    // A server runs the project's build files and analyzers. Start one only for a project the user trusts,
    // and never take this file from a project.
    static std::optional<LanguageServer> read(const QString& file, const Places& places, QString& error);
};

struct LspPosition { int line{}, character{}; bool operator==(const LspPosition&) const = default; }; // UTF-16 units, as in QString
struct LspRange { LspPosition start, end; bool operator==(const LspRange&) const = default; };
struct LspLocation { QString uri; LspRange range; };
struct LspTextEdit { LspRange range; QString text; };
struct LspChange { // apply in order
    enum class Kind { Edit, Create, Rename, Delete } kind{Kind::Edit};
    QString uri, newUri;
    QList<LspTextEdit> edits;
};
struct LspDiagnostic {
    LspRange range;
    int severity{1}; // 1 error, 2 warning, 3 information, 4 hint
    QString code, message, source;
    QJsonObject raw;
};
struct LspCompletion {
    QString label, detail, documentation, filterText, sortText;
    int kind{};
    bool preselect{};
    std::optional<LspTextEdit> edit; // otherwise insert `text` over the word being typed
    QString text;
    QList<LspTextEdit> additional;   // a using directive, for example
    QJsonObject raw;
};
struct LspCompletions { QList<LspCompletion> items; bool incomplete{}; };
struct LspSignature { QString label, documentation; QList<std::pair<int, int>> parameters; }; // start and end within label
struct LspSignatures { QList<LspSignature> items; int active{}, parameter{}; };
struct LspAction { QString title, kind; bool preferred{}; QJsonObject raw; };

class LspClient final : public QObject {
public:
    enum class State { Off, Starting, Loading, Ready, Waiting, Stopping, Failed }; // Waiting: it ended and restarts soon
    template <class T> using Reply = std::function<void(const T& value, const QString& error)>; // error is empty on success

    explicit LspClient(LanguageServer server, QObject* parent = nullptr);
    ~LspClient() override; // leaves no process behind

    void start();
    void stop();
    void restart();
    State state() const noexcept { return state_; }
    qint64 processId() const { return rpc_.processId(); }
    void setPolicy(const JsonRpcStdioTransport::Policy& policy) { rpc_.setPolicy(policy); }
    void setDiagnosticDelay(int milliseconds) { delay_ = milliseconds; }

    // Files may be opened in any state. They reach the server when it is ready, and again after a restart.
    void open(const QString& uri, const QString& text);
    void change(const QString& uri, const QString& text); // the whole text; only the difference is sent
    void saved(const QString& uri);
    void close(const QString& uri);

    // Each answers exactly once, never inside the call, unless it is cancelled. An answer for text that has
    // changed since then is an error, not a wrong position.
    qint64 completion(const QString& uri, LspPosition at, Reply<LspCompletions> reply);
    qint64 resolve(const LspCompletion& item, Reply<LspCompletion> reply);
    qint64 hover(const QString& uri, LspPosition at, Reply<QString> reply); // Markdown
    qint64 signatures(const QString& uri, LspPosition at, Reply<LspSignatures> reply);
    qint64 definition(const QString& uri, LspPosition at, Reply<QList<LspLocation>> reply);
    qint64 references(const QString& uri, LspPosition at, Reply<QList<LspLocation>> reply);
    qint64 rename(const QString& uri, LspPosition at, const QString& name, Reply<QList<LspChange>> reply);
    qint64 actions(const QString& uri, LspRange range, const QList<LspDiagnostic>& diagnostics, Reply<QList<LspAction>> reply);
    qint64 edits(const LspAction& action, Reply<QList<LspChange>> reply); // what the action would change
    qint64 text(const QString& uri, Reply<QString> reply); // of generated code, which is in no file
    void cancel(qint64 id) { rpc_.cancel(id); }

    std::function<void(State state, const QString& reason)> stateChanged;
    std::function<void(const QString& uri, const QList<LspDiagnostic>& diagnostics)> diagnostics;
    std::function<void(const QString& text)> log;

    static QString uriOf(const QString& path);
    static QString pathOf(const QString& uri); // empty if it is not a file
    static LspPosition positionAt(const QString& text, qsizetype offset);
    static qsizetype offsetAt(const QString& text, LspPosition position); // -1 if there is no such place
    static std::optional<QString> apply(const QString& text, const QList<LspTextEdit>& edits); // nothing if they do not fit

private:
    struct Document {
        QString text;
        int version{};
        bool sent{};
        QList<LspDiagnostic> pushed;
        QMap<QString, std::pair<QString, QList<LspDiagnostic>>> pulled; // by the provider's identifier: result id and items
        QList<qint64> asking;
        int remaining{}, failures{};
    };
    using Raw = std::function<void(const QJsonValue& value, const QString& error)>;
    void initialize();
    void loaded();
    void sendOpen(const QString& uri, Document& document);
    qint64 ask(const QString& method, const QJsonObject& parameters, Raw reply, const QString& uri = {}, int timeout = 20000);
    bool answer(const QString& method, const QJsonValue& parameters, QJsonValue& result);
    void notified(const QString& method, const QJsonValue& parameters);
    void pullAll();
    void pull(const QString& uri);
    void publish(const QString& uri);
    void change(State state, const QString& reason = {});
    static QString key(const QString& uri);

    const LanguageServer server_;
    JsonRpcStdioTransport rpc_;
    State state_{State::Off};
    bool again_{};
    int delay_{250};
    QJsonObject capabilities_;
    QMap<QString, std::pair<QString, QJsonObject>> registrations_; // by id: method and options
    QMap<QString, Document> documents_;
    QTimer pullTimer_, loadTimer_;
};
} // namespace lab
