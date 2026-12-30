// SPDX-License-Identifier: MPL-2.0
#include "code_panel.hpp"
#include "source_editor.hpp"
#include "../icons.hpp"
#include "../theme.hpp"
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSaveFile>
#include <QShortcut>
#include <QSplitter>
#include <QStringDecoder>
#include <QTabWidget>
#include <QTabBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace lab {
namespace {
constexpr auto bom = "\xef\xbb\xbf";
constexpr qint64 maxSourceSize = 16 * 1024 * 1024;

std::optional<QByteArray> readSource(const QString& path) {
    if (!QFileInfo(path).isFile()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxSourceSize) return {};
    auto bytes = file.read(maxSourceSize + 1);
    if (file.error() != QFile::NoError || bytes.size() > maxSourceSize || bytes.contains('\0')) return {};
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    [[maybe_unused]] const QString decoded = decoder.decode(bytes);
    if (decoder.hasError()) return {};
    return bytes;
}

QString serverState(LspClient::State state) {
    switch (state) {
    case LspClient::State::Off: return "Stopped";
    case LspClient::State::Starting: return "Starting";
    case LspClient::State::Loading: return "Loading project";
    case LspClient::State::Ready: return "Ready";
    case LspClient::State::Waiting: return "Restarting";
    case LspClient::State::Stopping: return "Stopping";
    case LspClient::State::Failed: return "Failed";
    }
    return {};
}
}

CodePanel::CodePanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* bar = new QHBoxLayout;
    layout->addLayout(bar);
    const auto button = [this, bar](const QString& label, auto action, const QKeySequence& shortcut = {}) {
        auto* control = new QToolButton;
        control->setText(label);
        connect(control, &QToolButton::clicked, this, action);
        bar->addWidget(control);
        if (!shortcut.isEmpty()) {
            auto* key = new QShortcut(shortcut, this);
            key->setContext(Qt::WidgetWithChildrenShortcut);
            connect(key, &QShortcut::activated, this, action);
        }
        return control;
    };
    button("Open…", [this] { openDialog(); });
    button("Save", [this] { saveCurrent(); });
    button("Open in External Editor", [this] {
        if (auto* editor = current()) {
            const auto path = documents_.value(editor).path;
            if (!path.isEmpty() && !QDesktopServices::openUrl(QUrl::fromLocalFile(path))) report("Could not open " + path);
        }
    });
    auto* navigation = new QToolButton;
    navigation->setText("Navigate");
    navigation->setPopupMode(QToolButton::InstantPopup);
    auto* navigationMenu = new QMenu(navigation);
    navigation->setMenu(navigationMenu);
    bar->addWidget(navigation);
    const auto command = [this, navigationMenu](const QString& caption, auto callback, const QKeySequence& key) {
        auto* action = navigationMenu->addAction(caption, key, this, callback);
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        addAction(action);
    };
    command("Complete", [this] { completion(); }, QKeySequence(Qt::CTRL | Qt::Key_Space));
    command("Hover", [this] { hover(); }, QKeySequence(Qt::CTRL | Qt::Key_K));
    command("Definition", [this] { definition(); }, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G));
    command("Rename", [this] { rename(); }, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
    button("Quick Fix", [this] { quickFix(); }, QKeySequence(Qt::CTRL | Qt::Key_Period));
    bar->addStretch();
    state_ = new QLabel;
    state_->setTextFormat(Qt::PlainText);
    state_->setObjectName("languageServerStatus");
    bar->addWidget(state_);
    restart_ = button("Restart Server", [this] { restartServer(); });
    restart_->setEnabled(false);
    auto* split = new QSplitter(Qt::Vertical);
    layout->addWidget(split, 1);
    tabs_ = new QTabWidget;
    tabs_->setMovable(true);
    split->addWidget(tabs_);
    auto* problemPage = new QWidget;
    auto* problemLayout = new QVBoxLayout(problemPage);
    problemLayout->setContentsMargins(0, 0, 0, 0);
    problemLayout->addWidget(new QLabel("Problems"));
    problems_ = new QTreeWidget;
    problems_->setObjectName("codeProblems");
    problems_->setHeaderLabels({"Source", "File", "Message"});
    problems_->setRootIsDecorated(false);
    problems_->setColumnWidth(0, theme::scaled(88));
    problems_->setColumnWidth(1, theme::scaled(165));
    problemLayout->addWidget(problems_);
    split->addWidget(problemPage);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    split->setSizes({theme::scaled(300), theme::scaled(100)});
    connect(problems_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const auto uri = item->data(0, Qt::UserRole).toString();
        const LspPosition at{item->data(0, Qt::UserRole + 1).toInt(), item->data(0, Qt::UserRole + 2).toInt()};
        if (!uri.isEmpty()) navigate({uri, {at, at}});
    });
    diskCheck_.setSingleShot(true);
    diskCheck_.setInterval(120);
    connect(&diskCheck_, &QTimer::timeout, this, &CodePanel::externalChanged);
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, [this] { diskCheck_.start(); });
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this] { diskCheck_.start(); });
    setProject();
}

CodePanel::~CodePanel() = default;

void CodePanel::setProject(const QString& root) {
    server_.reset();
    while (tabs_->count()) closeDocument(static_cast<SourceEditor*>(tabs_->widget(0)));
    diskCheck_.stop();
    const auto paths = watcher_.files() + watcher_.directories();
    if (!paths.isEmpty()) watcher_.removePaths(paths);
    buildProblems_.clear();
    refreshProblems();
    root_ = root;
    state_->setText(root_.isEmpty() ? "Open a project to edit code" : "Language server waits for a trusted build");
    restart_->setEnabled(false);
}

void CodePanel::startServer(const QString& manifest, const QString& dotnet, const QString& solution) {
    if (server_ || root_.isEmpty()) return;
    QString error;
    const auto logs = QDir(root_).filePath(".sage2/lsp");
    if (!QFileInfo::exists(manifest)) {
        state_->setText("Language server is unavailable");
        state_->setToolTip("Install it with python3 tools/install_lsp.py, then build this project.");
        return;
    }
    if (!QDir().mkpath(logs)) { report("Cannot create language-server log directory: " + logs); return; }
    auto config = LanguageServer::read(manifest, {dotnet, root_, solution, logs}, error);
    if (!config) { report(error); return; }
    server_ = std::make_unique<LspClient>(std::move(*config));
    server_->log = [this](const QString& text) { if (log) log(text); };
    server_->stateChanged = [this, logs](LspClient::State state, const QString& reason) {
        state_->setText("C# · " + serverState(state));
        state_->setToolTip(reason.isEmpty() ? logs : reason);
        if (!reason.isEmpty() && log) log("C# language server: " + reason);
        if (state == LspClient::State::Waiting || state == LspClient::State::Failed || state == LspClient::State::Off) {
            for (auto it = documents_.begin(); it != documents_.end(); ++it) {
                it->diagnostics.clear();
                it.key()->diagnostics({});
            }
            refreshProblems();
        }
    };
    server_->diagnostics = [this](const QString& uri, const QList<LspDiagnostic>& problems) {
        if (auto* editor = byUri(uri)) {
            documents_[editor].diagnostics = problems;
            editor->diagnostics(problems);
            refreshProblems();
        }
    };
    for (auto it = documents_.cbegin(); it != documents_.cend(); ++it)
        if (it->sync) server_->open(it->uri, it.key()->text());
    restart_->setEnabled(true);
    server_->start();
}

void CodePanel::restartServer() { if (server_) server_->restart(); }

void CodePanel::report(const QString& text) {
    if (text.isEmpty()) return;
    const auto firstLine = text.section('\n', 0, 0);
    state_->setText(firstLine.size() > 48 ? firstLine.left(45) + "…" : firstLine);
    state_->setToolTip(text);
    if (log) log(text);
}

bool CodePanel::inProject(const QString& path) const {
    if (root_.isEmpty() || path.isEmpty()) return false;
    const auto relative = QDir(root_).relativeFilePath(path);
    return relative != ".." && !relative.startsWith("../") && !QDir::isAbsolutePath(relative);
}

void CodePanel::openDialog() {
    if (root_.isEmpty()) return;
    const auto path = QFileDialog::getOpenFileName(this, "Open Source", root_,
        "Source (*.cs *.cpp *.cc *.cxx *.h *.hpp *.slang *.slangh *.json *.jsonc *.diff *.patch);;All files (*)");
    if (!path.isEmpty()) openFile(path);
}

void CodePanel::openFile(const QString& path) {
    const auto canonical = QFileInfo(path).canonicalFilePath();
    if (!inProject(canonical)) { report("Choose a source file inside the open project."); return; }
    const auto uri = LspClient::uriOf(canonical);
    if (auto* editor = byUri(uri)) { tabs_->setCurrentWidget(editor); editor->setFocus(); return; }
    const auto raw = readSource(canonical);
    if (!raw) { report("Cannot open as UTF-8 source: " + canonical); return; }
    const QFileInfo info(canonical);
    const bool hasBom = raw->startsWith(bom);
    const bool csharp = info.suffix().compare("cs", Qt::CaseInsensitive) == 0;
    addDocument({canonical, uri, info.fileName(), *raw, {}, hasBom, csharp, false}, false);
    if (!watcher_.files().contains(canonical)) watcher_.addPath(canonical);
    if (!watcher_.directories().contains(info.absolutePath())) watcher_.addPath(info.absolutePath());
}

SourceEditor* CodePanel::addDocument(Document document, bool readOnly) {
    auto* editor = new SourceEditor(document.title, readOnly);
    editor->load(document.bom ? document.saved.sliced(3) : document.saved);
    const auto uri = document.uri;
    const bool sync = document.sync;
    const auto title = document.title;
    documents_.insert(editor, std::move(document));
    const auto tab = tabs_->addTab(editor, title);
    auto* close = new QToolButton(tabs_->tabBar());
    close->setIcon(icon(Glyph::Close));
    close->setAutoRaise(true);
    close->setIconSize(QSize(theme::scaled(14), theme::scaled(14)));
    close->setAccessibleName("Close " + title);
    tabs_->tabBar()->setTabButton(tab, QTabBar::RightSide, close);
    connect(close, &QToolButton::clicked, this, [this, editor] { if (confirmClose(editor)) closeDocument(editor); });
    tabs_->setCurrentWidget(editor);
    editor->setFocus();
    if (sync && server_) server_->open(uri, editor->text());
    connect(editor, &ScintillaEditBase::notifyChange, this, [this, editor] {
        auto it = documents_.find(editor);
        if (it == documents_.end()) return;
        if (!it->diagnostics.isEmpty()) {
            it->diagnostics.clear();
            editor->diagnostics({});
            refreshProblems();
        }
        if (it->sync && server_) server_->change(it->uri, editor->text());
        updateTab(editor);
    });
    connect(editor, &ScintillaEditBase::savePointChanged, this, [this, editor] { updateTab(editor); });
    return editor;
}

SourceEditor* CodePanel::current() const { return static_cast<SourceEditor*>(tabs_->currentWidget()); }
SourceEditor* CodePanel::byUri(const QString& uri) const {
    const auto path = LspClient::pathOf(uri);
    const auto key = path.isEmpty() ? uri : LspClient::uriOf(path);
    for (auto it = documents_.cbegin(); it != documents_.cend(); ++it)
        if (it->uri == key) return it.key();
    return nullptr;
}

void CodePanel::updateTab(SourceEditor* editor) {
    const auto it = documents_.constFind(editor);
    if (it == documents_.cend()) return;
    const bool dirty = editor->send(SCI_GETMODIFY);
    const auto index = tabs_->indexOf(editor);
    tabs_->setTabText(index, it->title + (dirty ? " *" : "") + (it->changedOnDisk ? " · disk changed" : ""));
    tabs_->setTabToolTip(index, it->path);
}

bool CodePanel::save(SourceEditor* editor) {
    if (!editor || editor->readOnly()) return true;
    auto& doc = documents_[editor];
    const auto disk = readSource(doc.path);
    const auto diskPath = QFileInfo(doc.path).canonicalFilePath();
    if ((!diskPath.isEmpty() && diskPath != doc.path) || !inProject(QFileInfo(doc.path).absoluteDir().canonicalPath())) {
        report("The source path moved outside the project: " + doc.path);
        return false;
    }
    if (!disk || *disk != doc.saved) {
        const auto choice = QMessageBox::question(this, "Source Changed on Disk", doc.title + " has changed on disk. Replace it with the editor version?",
                                                   QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Cancel);
        if (choice != QMessageBox::Save) return false;
    }
    auto bytes = editor->bytes();
    if (doc.bom) bytes.prepend(bom);
    if (disk && *disk == bytes) { editor->send(SCI_SETSAVEPOINT); return true; }
    QSaveFile file(doc.path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        report("Could not save " + doc.path + " · " + file.errorString());
        return false;
    }
    doc.saved = bytes;
    doc.changedOnDisk = false;
    editor->send(SCI_SETSAVEPOINT);
    updateTab(editor);
    if (doc.sync && server_) server_->saved(doc.uri);
    if (doc.sync && scriptSaved) scriptSaved();
    return true;
}
void CodePanel::saveCurrent() { save(current()); }

bool CodePanel::confirmClose(SourceEditor* editor) {
    if (!editor || !editor->send(SCI_GETMODIFY)) return true;
    const auto name = documents_.value(editor).title;
    const auto choice = QMessageBox::question(this, "Unsaved Source", "Save changes to " + name + "?",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    return choice == QMessageBox::Discard || (choice == QMessageBox::Save && save(editor));
}
bool CodePanel::confirmClose() {
    for (int n = 0; n < tabs_->count(); ++n)
        if (!confirmClose(static_cast<SourceEditor*>(tabs_->widget(n)))) return false;
    return true;
}

void CodePanel::closeDocument(SourceEditor* editor) {
    const auto document = documents_.take(editor);
    if (server_ && document.sync) server_->close(document.uri);
    if (watcher_.files().contains(document.path)) watcher_.removePath(document.path);
    const auto directory = QFileInfo(document.path).absolutePath();
    bool keepDirectory = false;
    for (const auto& other : documents_)
        if (!other.path.isEmpty() && QFileInfo(other.path).absolutePath() == directory) keepDirectory = true;
    if (!keepDirectory && watcher_.directories().contains(directory)) watcher_.removePath(directory);
    tabs_->removeTab(tabs_->indexOf(editor));
    delete editor;
    refreshProblems();
}

void CodePanel::externalChanged() {
    for (auto it = documents_.begin(); it != documents_.end(); ++it) {
        if (it->path.isEmpty()) continue;
        const auto path = QFileInfo(it->path).canonicalFilePath();
        const auto raw = path == it->path ? readSource(it->path) : std::nullopt;
        if (raw && !watcher_.files().contains(it->path)) watcher_.addPath(it->path);
        const bool modified = !raw || *raw != it->saved;
        it->changedOnDisk = modified;
        if (modified && raw && !it.key()->send(SCI_GETMODIFY)) {
            it->bom = raw->startsWith(bom);
            it->saved = *raw;
            it->changedOnDisk = false;
            it.key()->load(it->bom ? raw->sliced(3) : *raw);
            if (it->sync && scriptSaved) scriptSaved();
        }
        updateTab(it.key());
    }
}

void CodePanel::setBuildProblems(const QStringList& lines) { buildProblems_ = lines; refreshProblems(); }

void CodePanel::refreshProblems() {
    problems_->clear();
    const auto add = [this](const QString& source, const QString& location, const QString& message, const LspLocation& where) {
        auto* row = new QTreeWidgetItem(problems_, {source, location, message});
        row->setData(0, Qt::UserRole, where.uri);
        row->setData(0, Qt::UserRole + 1, where.range.start.line);
        row->setData(0, Qt::UserRole + 2, where.range.start.character);
        row->setToolTip(2, message);
    };
    for (const auto& file : documents_)
        for (const auto& d : file.diagnostics)
            if (d.severity <= 2) add("C#", QString("%1:%2").arg(file.title).arg(d.range.start.line + 1), d.code + ' ' + d.message, {file.uri, d.range});
    static const QRegularExpression location(R"(^(.+)\((\d+),(\d+)(?:,\d+,\d+)?\):\s*(.*)$)");
    for (const auto& line : buildProblems_) {
        const auto match = location.match(line);
        if (!match.hasMatch()) { add("Build", {}, line, {}); continue; }
        const auto path = QDir(root_).absoluteFilePath(match.captured(1));
        const LspPosition at{match.captured(2).toInt() - 1, match.captured(3).toInt() - 1};
        add("Build", QString("%1:%2").arg(QFileInfo(path).fileName()).arg(at.line + 1), match.captured(4), {LspClient::uriOf(path), {at, at}});
    }
}

void CodePanel::navigate(const LspLocation& where) {
    if (where.uri.isEmpty()) return;
    if (auto* editor = byUri(where.uri)) {
        tabs_->setCurrentWidget(editor);
        editor->select(where.range);
        editor->setFocus();
        return;
    }
    const auto path = LspClient::pathOf(where.uri);
    if (!path.isEmpty()) {
        if (inProject(QFileInfo(path).canonicalFilePath())) {
            openFile(path);
            if (auto* editor = byUri(LspClient::uriOf(QFileInfo(path).canonicalFilePath()))) editor->select(where.range);
        } else if (const auto raw = readSource(path)) {
            auto* editor = addDocument({{}, where.uri, QFileInfo(path).fileName(), *raw, {}, raw->startsWith(bom)}, true);
            editor->select(where.range);
        }
        return;
    }
    if (!server_) return;
    server_->text(where.uri, [this, where](const QString& contents, const QString& error) {
        if (!error.isEmpty()) { report(error); return; }
        auto* editor = byUri(where.uri);
        if (!editor) {
            auto title = QUrl::fromEncoded(where.uri.toUtf8()).fileName();
            if (!title.endsWith(".cs")) title = "Generated.cs";
            editor = addDocument({{}, where.uri, title, contents.toUtf8(), {}}, true);
        }
        tabs_->setCurrentWidget(editor);
        editor->select(where.range);
    });
}

void CodePanel::completion() {
    auto* editor = current();
    if (!server_ || !editor || !documents_.value(editor).sync) return;
    const auto uri = documents_.value(editor).uri;
    const auto at = editor->cursor();
    const auto word = editor->currentWord();
    const auto initial = editor->text();
    const auto first = LspClient::offsetAt(initial, word.start);
    const auto cursor = LspClient::offsetAt(initial, at);
    const auto prefix = first >= 0 && cursor >= first ? initial.mid(first, cursor - first) : QString{};
    server_->completion(uri, at, [this, editor = QPointer(editor), uri, word, prefix, initial](const LspCompletions& result, const QString& error) {
        if (!error.isEmpty()) { report(error); return; }
        if (!editor || current() != editor) return;
        auto* menu = new QMenu(editor);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (const auto& item : result.items) {
            if (!(item.filterText.isEmpty() ? item.label : item.filterText).startsWith(prefix, Qt::CaseInsensitive)) continue;
            menu->addAction(item.label, this, [this, editor, uri, word, initial, item] {
                if (!editor || editor->text() != initial) return;
                const auto insert = [this, editor, uri, word, initial](const LspCompletion& resolved) {
                    if (!editor || editor->text() != initial) return;
                    auto edits = resolved.additional;
                    edits << resolved.edit.value_or(LspTextEdit{word, resolved.text});
                    applyChanges({LspChange{LspChange::Kind::Edit, uri, {}, edits}});
                };
                server_->resolve(item, [insert, item](const LspCompletion& resolved, const QString& failed) {
                    insert(failed.isEmpty() ? resolved : item);
                });
            });
            if (menu->actions().size() == 30) break;
        }
        if (menu->isEmpty()) { delete menu; report("No completions at this position"); return; }
        menu->popup(editor->mapToGlobal(QPoint(25, 26)));
    });
}

void CodePanel::hover() {
    auto* editor = current();
    if (!server_ || !editor || !documents_.value(editor).sync) return;
    server_->hover(documents_.value(editor).uri, editor->cursor(), [this, editor = QPointer(editor)](const QString& contents, const QString& error) {
        if (!error.isEmpty()) { report(error); return; }
        if (!editor || current() != editor || contents.isEmpty()) return;
        const auto tip = contents.toUtf8();
        editor->sends(SCI_CALLTIPSHOW, editor->send(SCI_GETCURRENTPOS), tip.constData());
    });
}

void CodePanel::definition() {
    auto* editor = current();
    if (!server_ || !editor || !documents_.value(editor).sync) return;
    server_->definition(documents_.value(editor).uri, editor->cursor(), [this](const QList<LspLocation>& locations, const QString& error) {
        if (!error.isEmpty()) report(error);
        else if (locations.isEmpty()) report("No definition at this position");
        else navigate(locations.first());
    });
}

void CodePanel::rename() {
    auto* editor = current();
    if (!server_ || !editor || !documents_.value(editor).sync) return;
    const auto uri = documents_.value(editor).uri;
    const auto at = editor->cursor();
    bool ok{};
    const auto name = QInputDialog::getText(this, "Rename Symbol", "New name", QLineEdit::Normal, {}, &ok).trimmed();
    if (ok && !name.isEmpty()) server_->rename(uri, at, name, [this](const QList<LspChange>& changes, const QString& error) {
        if (!error.isEmpty()) report(error);
        else applyChanges(changes);
    });
}

void CodePanel::quickFix() {
    auto* editor = current();
    if (!server_ || !editor || !documents_.value(editor).sync) return;
    const auto uri = documents_.value(editor).uri;
    auto range = editor->currentWord();
    const auto found = documents_.value(editor).diagnostics;
    const auto at = editor->cursor();
    QList<LspDiagnostic> nearby;
    for (const auto& diagnostic : found)
        if (at.line >= diagnostic.range.start.line && at.line <= diagnostic.range.end.line) nearby << diagnostic;
    if (!nearby.isEmpty()) range = nearby.first().range;
    const auto before = editor->text();
    server_->actions(uri, range, nearby, [this, editor = QPointer(editor), before](const QList<LspAction>& actions, const QString& error) {
        if (!error.isEmpty()) { report(error); return; }
        if (!editor || current() != editor) return;
        auto* menu = new QMenu(editor);
        menu->setObjectName("codeActions");
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (const auto& action : actions) {
            if (!action.kind.isEmpty() && !action.kind.startsWith("quickfix")) continue;
            menu->addAction(action.title, this, [this, editor, before, action] {
                if (!editor || editor->text() != before) return;
                server_->edits(action, [this, editor, before](const QList<LspChange>& changes, const QString& failed) {
                    if (!editor || editor->text() != before) return;
                    if (!failed.isEmpty()) report(failed);
                    else applyChanges(changes);
                });
            });
        }
        if (menu->isEmpty()) { delete menu; report("No quick fixes at this position"); return; }
        menu->popup(editor->mapToGlobal(QPoint(25, 26)));
    });
}

void CodePanel::applyChanges(const QList<LspChange>& changes) {
    struct Replacement { SourceEditor* editor; QString before, after; };
    QList<Replacement> replacements;
    const auto previouslyActive = QPointer(current());
    for (const auto& change : changes) {
        const auto path = QFileInfo(LspClient::pathOf(change.uri)).canonicalFilePath();
        if (change.kind != LspChange::Kind::Edit || !inProject(path)) {
            report("This action needs a file operation outside the source editor.");
            return;
        }
        const auto uri = LspClient::uriOf(path);
        if (!byUri(uri)) openFile(path);
        auto* editor = byUri(uri);
        if (!editor || editor->readOnly()) { report("This action needs a writable source document."); return; }
        auto pending = std::find_if(replacements.begin(), replacements.end(), [editor](const auto& item) { return item.editor == editor; });
        if (pending == replacements.end()) {
            const auto initial = editor->text();
            replacements.push_back({editor, initial, initial});
            pending = std::prev(replacements.end());
        }
        const auto revised = LspClient::apply(pending->after, change.edits);
        if (!revised || revised->contains(QChar::Null) || revised->toUtf8().size() > maxSourceSize) {
            report("This action does not fit the current source document.");
            return;
        }
        pending->after = *revised;
    }
    for (const auto& entry : replacements) {
        if (entry.before == entry.after) continue;
        const auto at = entry.editor->cursor();
        entry.editor->send(SCI_BEGINUNDOACTION);
        entry.editor->replace({{}, LspClient::positionAt(entry.before, entry.before.size())}, entry.after);
        entry.editor->send(SCI_ENDUNDOACTION);
        entry.editor->select({at, at});
    }
    if (previouslyActive) { tabs_->setCurrentWidget(previouslyActive); previouslyActive->setFocus(); }
}
} // namespace lab
