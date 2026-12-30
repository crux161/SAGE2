// SPDX-License-Identifier: MPL-2.0
// The project open in SAGE·Lab: its manifest, its script build and the copy of the scripts that runs.
#pragma once
#include "project.hpp"
#include <QFileSystemWatcher>
#include <QLockFile>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <memory>
#include <optional>

namespace lab {
class ProjectSession final : public QObject {
public:
    struct Tools {
        std::filesystem::path dotnet;      // empty: this build has no scripting
        std::filesystem::path nugetConfig; // empty: the project's own
    };
    explicit ProjectSession(Tools tools, QObject* parent = nullptr);
    ~ProjectSession() override;

    // Problems go to `message`. The project that was open stays open on failure.
    bool open(const QString& path);
    void close();
    bool isOpen() const noexcept { return project_.has_value(); }
    const sage2::project::Project& project() const { return *project_; }
    QString name() const;
    std::filesystem::path entryScene() const { return project_->path(project_->manifest.entry_scene); }

    // Building runs the project's own MSBuild files, so it can run any program. SAGE·Lab builds a
    // project only after its owner said that its scripts are trusted.
    bool trusted() const;
    void trust();

    bool building() const noexcept { return build_.state() != QProcess::NotRunning; }
    void build();
    bool built() const noexcept { return built_; }
    QStringList buildProblems() const { return buildProblems_; }
    // Copies the last good build and returns the copy's game assembly. The original stays free to be
    // rebuilt while the copy runs. Empty on failure.
    std::filesystem::path stage();

    // Brings .sage2/project.meta.json up to date. Also happens on its own soon after files in Assets or Scenes change.
    void refreshMetadata();

    // Newest first; folders that are gone are left out.
    static QStringList recent();
    static void clearRecent();

    std::function<void(bool error, const QString& text)> message;
    std::function<void(bool success)> buildFinished;

private:
    void remember();
    void watch();
    void dropStages() noexcept;
    Tools tools_;
    std::optional<sage2::project::Project> project_;
    std::unique_ptr<QLockFile> projectLock_;
    QProcess build_;
    QByteArray output_;
    QStringList buildProblems_;
    bool built_{};
    unsigned stage_{};
    QFileSystemWatcher watcher_;
    QTimer refresh_;
    QStringList metadataProblems_; // reported already
};
} // namespace lab
