// SPDX-License-Identifier: MPL-2.0
#include "project_session.hpp"
#include "metadata.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSettings>

namespace lab {
namespace fs = std::filesystem;
namespace {
constexpr int kMaxRecent = 10;
constexpr const char* kRecentKey = "projects/recent";
constexpr const char* kTrustedKey = "projects/trusted";
QString text(const fs::path& path) {
    const auto utf8 = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(utf8.data()), static_cast<qsizetype>(utf8.size()));
}
fs::path native(const QString& path) {
    const auto utf8 = path.toUtf8();
    return fs::path{std::u8string{reinterpret_cast<const char8_t*>(utf8.constData()), static_cast<std::size_t>(utf8.size())}};
}
QString key(const sage2::project::Project& project) {
    const auto path = QFileInfo(text(project.root)).canonicalFilePath();
    return path.isEmpty() ? text(project.root) : path;
}
} // namespace

ProjectSession::ProjectSession(Tools tools, QObject* parent) : QObject(parent), tools_{std::move(tools)} {
    build_.setProcessChannelMode(QProcess::MergedChannels);
    connect(&build_, &QProcess::readyRead, this, [this] { output_ += build_.readAll(); });
    connect(&build_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return; // everything else also arrives as finished
        buildProblems_ << "Cannot start the .NET SDK at " + build_.program();
        if (message) message(true, buildProblems_.back());
        if (buildFinished) buildFinished(false);
    });
    connect(&build_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        output_ += build_.readAll();
        const bool good = status == QProcess::NormalExit && code == 0 && project_ &&
                          fs::is_regular_file(sage2::project::script_library(*project_));
        // MSBuild repeats diagnostics in its summary.
        for (const auto& line : QString::fromUtf8(output_).split('\n')) {
            const auto clean = line.trimmed();
            if ((clean.contains(": error ") || clean.contains(": warning ")) && !buildProblems_.contains(clean))
                buildProblems_ << clean;
        }
        if (!good && buildProblems_.isEmpty()) buildProblems_ << "Script build failed:\n" + QString::fromUtf8(output_.right(4000));
        if (message) for (const auto& problem : buildProblems_) message(problem.contains(": error ") || !good, problem);
        built_ = built_ || good;
        if (buildFinished) buildFinished(good);
    });
    // Copying or renaming a folder makes many events; one refresh after the last is enough.
    refresh_.setSingleShot(true);
    refresh_.setInterval(300);
    connect(&refresh_, &QTimer::timeout, this, &ProjectSession::refreshMetadata);
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this] { refresh_.start(); });
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, [this] { refresh_.start(); });
}
ProjectSession::~ProjectSession() {
    message = {};
    buildFinished = {};
    close();
}

bool ProjectSession::open(const QString& path) {
    sage2::project::Diagnostics problems;
    auto next = sage2::project::load_project(native(path), problems);
    if (message) for (const auto& p : problems)
        message(p.severity == sage2::project::Severity::Error, QFileInfo(path).fileName() + ": " + QString::fromStdString(sage2::project::format(p)));
    if (!next) return false;
    const auto root = key(*next);
    if (project_ && key(*project_) == root) return true;
    QDir directory(root);
    if (!directory.mkpath(".sage2")) {
        if (message) message(true, "Cannot create the project's .sage2 directory in " + root);
        return false;
    }
    auto lock = std::make_unique<QLockFile>(directory.filePath(".sage2/editor.lock"));
    lock->setStaleLockTime(0); // A live editing session can hold the lock indefinitely.
    if (!lock->tryLock(0)) {
        qint64 pid{};
        QString host, app;
        if (message) {
            if (lock->getLockInfo(&pid, &host, &app))
                message(true, QString("Project is locked by %1 (PID %2 on %3).").arg(app).arg(pid).arg(host));
            else message(true, "Cannot lock the project at " + lock->fileName());
        }
        return false;
    }
    close();
    projectLock_ = std::move(lock);
    project_ = std::move(next);
    remember();
    refreshMetadata();
    return true;
}
void ProjectSession::refreshMetadata() {
    if (!project_) return;
    refresh_.stop();
    watch(); // before reading, so that no later change is missed
    sage2::project::Diagnostics problems;
    const auto written = sage2::project::write_metadata(*project_, problems);
    QStringList found;
    for (const auto& p : problems) found << QString::fromStdString(sage2::project::format(p));
    if (!written) found << QString::fromStdString(written.error());
    if (message) for (const auto& line : found) if (!metadataProblems_.contains(line)) message(!written && line == found.back(), line);
    metadataProblems_ = found;
}
void ProjectSession::watch() {
    QStringList wanted;
    for (const char* name : {"Assets", "Scenes"}) {
        const auto folder = QDir(text(project_->root)).filePath(name);
        if (!QFileInfo(folder).isDir()) continue;
        wanted << folder;
        for (QDirIterator it(folder, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories); it.hasNext();) wanted << it.next();
        // A folder does not change when a file in it is written in place.
        for (QDirIterator it(folder, {"scene.gltf"}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) wanted << it.next();
    }
    wanted << text(project_->root); // Assets itself may come later
    const auto present = watcher_.directories() + watcher_.files();
    QStringList gone, added;
    for (const auto& path : present) if (!wanted.contains(path)) gone << path;
    for (const auto& path : wanted) if (!present.contains(path)) added << path;
    if (!gone.isEmpty()) watcher_.removePaths(gone);
    if (!added.isEmpty()) watcher_.addPaths(added);
}
void ProjectSession::close() {
    if (building()) {
        const auto finished = std::exchange(buildFinished, {});
        const auto report = std::exchange(message, {});
        build_.kill();
        build_.waitForFinished(3000);
        buildFinished = finished;
        message = report;
    }
    dropStages();
    refresh_.stop();
    if (const auto watched = watcher_.directories() + watcher_.files(); !watched.isEmpty()) watcher_.removePaths(watched);
    metadataProblems_.clear();
    project_.reset();
    projectLock_.reset();
    buildProblems_.clear();
    built_ = false;
}
QString ProjectSession::name() const { return project_ ? QString::fromStdString(project_->manifest.name) : QString{}; }

bool ProjectSession::trusted() const { return project_ && QSettings{}.value(kTrustedKey).toStringList().contains(key(*project_)); }
void ProjectSession::trust() {
    if (!project_ || trusted()) return;
    QSettings settings;
    settings.setValue(kTrustedKey, settings.value(kTrustedKey).toStringList() << key(*project_));
}

void ProjectSession::build() {
    if (!project_ || building() || !trusted()) return;
    buildProblems_.clear();
    if (tools_.dotnet.empty()) {
        buildProblems_ << "This SAGE·Lab was built without C# scripting (SAGE2_BUILD_SCRIPTING=OFF).";
        if (message) message(true, buildProblems_.back());
        if (buildFinished) buildFinished(false);
        return;
    }
    const auto command = sage2::project::build_command(*project_, {tools_.dotnet, {}, tools_.nugetConfig});
    refreshMetadata();
    QStringList arguments;
    for (std::size_t i = 1; i < command.size(); ++i) arguments << QString::fromStdString(command[i]);
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("DOTNET_CLI_TELEMETRY_OPTOUT", "1");
    environment.insert("DOTNET_NOLOGO", "1");
    environment.insert("DOTNET_SKIP_FIRST_TIME_EXPERIENCE", "1");
    environment.insert("DOTNET_CLI_UI_LANGUAGE", "en"); // the error lines are recognised by their text
    environment.insert("MSBUILDDISABLENODEREUSE", "1"); // leave no build process behind
    build_.setProcessEnvironment(environment);
    build_.setWorkingDirectory(text(project_->root)); // global.json and NuGet.Config are found from here
    output_.clear();
    build_.start(QString::fromStdString(command.front()), arguments, QIODevice::ReadOnly);
}

fs::path ProjectSession::stage() {
    if (!project_) return {};
    const auto source = sage2::project::script_output_directory(*project_);
    const auto target = project_->root / ".sage2" / "play" /
                        (std::to_string(QCoreApplication::applicationPid()) + "-" + std::to_string(++stage_));
    std::error_code ec;
    fs::remove_all(target, ec);
    fs::create_directories(target, ec);
    if (!ec) fs::copy(source, target, fs::copy_options::recursive, ec);
    const auto library = target / sage2::project::script_library(*project_).filename();
    if (ec || !fs::is_regular_file(library)) {
        if (message) message(true, "Cannot prepare the project's scripts for running. Build them first.");
        return {};
    }
    return library;
}
void ProjectSession::dropStages() noexcept {
    if (!project_) return;
    std::error_code ec;
    for (; stage_; --stage_)
        fs::remove_all(project_->root / ".sage2" / "play" / (std::to_string(QCoreApplication::applicationPid()) + "-" + std::to_string(stage_)), ec);
}

QStringList ProjectSession::recent() {
    QStringList out;
    for (const auto& path : QSettings{}.value(kRecentKey).toStringList())
        if (QFileInfo::exists(QDir(path).filePath(QString::fromUtf8(sage2::project::kManifestName)))) out << path;
    return out;
}
void ProjectSession::clearRecent() { QSettings{}.remove(kRecentKey); }
void ProjectSession::remember() {
    QSettings settings;
    auto list = settings.value(kRecentKey).toStringList();
    const auto path = key(*project_);
    list.removeAll(path);
    list.prepend(path);
    settings.setValue(kRecentKey, QStringList{list.mid(0, kMaxRecent)});
}
} // namespace lab
