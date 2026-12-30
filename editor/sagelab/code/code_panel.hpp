// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "lsp_client.hpp"
#include <QFileSystemWatcher>
#include <QMap>
#include <QPointer>
#include <QWidget>
#include <memory>

class QLabel;
class QTabWidget;
class QTreeWidget;
class QToolButton;

namespace lab {
class SourceEditor;

class CodePanel final : public QWidget {
public:
    explicit CodePanel(QWidget* parent = nullptr);
    ~CodePanel() override;

    void setProject(const QString& root = {});
    void startServer(const QString& manifest, const QString& dotnet, const QString& solution);
    void setBuildProblems(const QStringList& lines);
    bool confirmClose();
    void openDialog();
    void openFile(const QString& path);
    void saveCurrent();
    SourceEditor* current() const;

    std::function<void()> scriptSaved;
    std::function<void(const QString&)> log;

private:
    struct Document {
        QString path, uri, title;
        QByteArray saved;
        QList<LspDiagnostic> diagnostics;
        bool bom{}, sync{}, changedOnDisk{};
    };
    SourceEditor* addDocument(Document document, bool readOnly);
    SourceEditor* byUri(const QString& uri) const;
    bool save(SourceEditor* editor);
    bool confirmClose(SourceEditor* editor);
    void closeDocument(SourceEditor* editor);
    void externalChanged();
    void updateTab(SourceEditor* editor);
    void refreshProblems();
    void navigate(const LspLocation& where);
    void completion();
    void hover();
    void definition();
    void rename();
    void quickFix();
    void applyChanges(const QList<LspChange>& changes);
    void restartServer();
    void report(const QString& text);
    bool inProject(const QString& path) const;

    QString root_;
    QMap<SourceEditor*, Document> documents_;
    QFileSystemWatcher watcher_;
    QTimer diskCheck_;
    std::unique_ptr<LspClient> server_;
    QStringList buildProblems_;
    QLabel* state_{};
    QTabWidget* tabs_{};
    QTreeWidget* problems_{};
    QToolButton* restart_{};
};
} // namespace lab
