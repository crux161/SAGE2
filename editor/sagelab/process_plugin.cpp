// SPDX-License-Identifier: MPL-2.0
#include "process_plugin.hpp"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>

namespace lab {
namespace {
QString executablePath(QString path) {
#ifdef Q_OS_MACOS
    if (path.endsWith(".app",Qt::CaseInsensitive)) path+="/Contents/MacOS/Blender";
#endif
    const QFileInfo info(path);
    if (info.isFile() && info.isExecutable()) return info.canonicalFilePath();
    return QStandardPaths::findExecutable(path);
}
}

ProcessPlugin::ProcessPlugin(QObject* parent) : QObject(parent) {
    process_.setProcessChannelMode(QProcess::SeparateChannels);
    QObject::connect(&process_,&QProcess::readyReadStandardOutput,this,[this]{stdoutReady();});
    QObject::connect(&process_,&QProcess::readyReadStandardError,this,[this]{
        const auto bytes=process_.readAllStandardError();
        if (diagnostic && !bytes.isEmpty()) diagnostic(QString::fromUtf8(bytes));
    });
    QObject::connect(&process_,&QProcess::finished,this,[this](int code,QProcess::ExitStatus status){complete(code,status);});
    QObject::connect(&process_,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
        if (error==QProcess::FailedToStart) { fail(process_.errorString()); complete(-1,QProcess::CrashExit); }
    });
    timeout_.setSingleShot(true);
    QObject::connect(&timeout_,&QTimer::timeout,this,[this]{fail("Blender export timed out"); cancel();});
}

ProcessPlugin::~ProcessPlugin() {
    finished={}; diagnostic={};
    QObject::disconnect(&process_,nullptr,this,nullptr);
    if (running()) {
        process_.terminate();
        if (!process_.waitForFinished(2000)) { process_.kill(); process_.waitForFinished(2000); }
    }
}

bool ProcessPlugin::load(const QString& manifest,QString& error) {
    error.clear();
    if (running()) { error="An import is already running"; return false; }
    QFile file(manifest);
    if (!file.open(QIODevice::ReadOnly) || file.size()>65536) { error="Cannot read process plugin manifest"; return false; }
    QJsonParseError parse{};
    const auto document=QJsonDocument::fromJson(file.readAll(),&parse);
    const auto object=document.object();
    const auto protocol=object["protocol"].toObject();
    const auto entry=object["entrypoint"].toObject();
    if (parse.error!=QJsonParseError::NoError || object["schema_version"].toInt()!=1 ||
        object["kind"]!="process" || object["tier"].toInt()!=3 ||
        entry["program"]!="${blender}" || !entry["arguments"].isArray() ||
        protocol["version"].toInt()!=1 || protocol["success_event"].toString().isEmpty() ||
        (protocol["stdout"]!="json-lines" && protocol["stdout"]!="prefixed-json-lines")) {
        error="Unsupported Tier 3 Blender process manifest"; return false;
    }
    const auto requirements=object["requirements"].toObject()["blender"].toObject();
    minimum_=QVersionNumber::fromString(requirements["minimum"].toString());
    maximum_=QVersionNumber::fromString(requirements["maximum_exclusive"].toString());
    if (minimum_.segmentCount()!=3 || (!maximum_.isNull() && QVersionNumber::compare(maximum_,minimum_)<=0)) {
        error="Manifest needs a valid Blender minimum version"; return false;
    }
    for (const auto argument : entry["arguments"].toArray()) if (!argument.isString()) {
        error="Plugin arguments must be strings"; return false;
    }
    prefix_=protocol["prefix"].toString();
    if (protocol["stdout"]=="prefixed-json-lines" && prefix_.isEmpty()) {
        error="Prefixed protocol requires a prefix"; return false;
    }
    successEvent_=protocol["success_event"].toString();
    manifestPath_=QFileInfo(file).canonicalFilePath(); manifest_=object;
    return true;
}

std::optional<BlenderInstance> ProcessPlugin::findBlender(const QString& configured,QString& error) const {
    error.clear();
    QStringList candidates;
    const auto requirement=minimum_.toString()+(maximum_.isNull() ? "+" : " to <"+maximum_.toString());
    const auto explicitPath=configured.isEmpty() ? qEnvironmentVariable("SAGE2_BLENDER") : configured;
    if (!explicitPath.isEmpty()) candidates<<explicitPath;
    else {
        candidates<<QStandardPaths::findExecutable("blender");
#ifdef Q_OS_MACOS
        candidates<<"/Applications/Blender.app"<<QDir::homePath()+"/Applications/Blender.app";
        for (const auto& base : {QString("/Applications"),QDir::homePath()+"/Applications"}) {
            for (const auto& name : QDir(base).entryList({"Blender*.app"},QDir::Dirs)) candidates<<base+"/"+name;
        }
#elif defined(Q_OS_WIN)
        for (const auto& base : {qEnvironmentVariable("ProgramFiles"),qEnvironmentVariable("ProgramFiles(x86)")}) {
            QDir dir(base+"/Blender Foundation");
            for (const auto& name : dir.entryList({"Blender*"},QDir::Dirs)) candidates<<dir.filePath(name+"/blender.exe");
        }
#else
        candidates<<"/opt/blender/blender";
#endif
    }
    candidates.removeDuplicates();
    QStringList failures;
    std::optional<BlenderInstance> selected;
    for (const auto& candidate : candidates) {
        if (candidate.isEmpty()) continue;
        const auto path=executablePath(candidate);
        if (path.isEmpty()) { failures<<candidate+": not executable"; continue; }
        QProcess probe;
        probe.start(path,{"--version"});
        if (!probe.waitForStarted(2000) || !probe.waitForFinished(5000)) {
            probe.kill(); probe.waitForFinished(1000); failures<<candidate+": version probe timed out"; continue;
        }
        const auto text=QString::fromUtf8(probe.readAllStandardOutput());
        const auto match=QRegularExpression("(?:^|\\n)Blender ([0-9]+\\.[0-9]+\\.[0-9]+)").match(text);
        const auto version=QVersionNumber::fromString(match.captured(1));
        if (probe.exitStatus()!=QProcess::NormalExit || probe.exitCode()!=0 || version.isNull() ||
            QVersionNumber::compare(version,minimum_)<0 || (!maximum_.isNull() && QVersionNumber::compare(version,maximum_)>=0)) {
            failures<<candidate+": unsupported Blender version (requires "+requirement+")"; continue;
        }
        if (!selected || QVersionNumber::compare(version,selected->version)>0) selected=BlenderInstance{path,version};
    }
    if (!selected) error="Install Blender "+requirement+" or choose its executable in Configure Blender Import.\n"+failures.join("\n");
    return selected;
}

bool ProcessPlugin::start(const QString& source,const QString& staging,const BlenderInstance& blender,QString& error,bool projectPlugins) {
    error.clear();
    if (running() || manifest_.isEmpty()) { error="Process plugin unavailable or busy"; return false; }
    if (!QFileInfo(source).isFile() || QFileInfo(source).suffix().compare("blend",Qt::CaseInsensitive)!=0) {
        error="Expected a local .blend file"; return false;
    }
    if (QFileInfo::exists(staging)) { error="Import staging path must be fresh"; return false; }
    source_=QFileInfo(source).canonicalFilePath(); staging_=QFileInfo(staging).absoluteFilePath();
    if (!QDir().mkpath(QFileInfo(staging_).absolutePath())) { error="Cannot create staging parent"; return false; }
    staging_=QFileInfo(staging_).dir().canonicalPath()+"/"+QFileInfo(staging_).fileName();
    QStringList arguments;
    for (const auto value : manifest_["entrypoint"].toObject()["arguments"].toArray()) {
        QString argument=value.toString();
        argument.replace("${plugin_dir}",QFileInfo(manifestPath_).absolutePath());
        argument.replace("${source}",source_); argument.replace("${staging_dir}",staging_);
        if (argument.contains("${")) { error="Unknown plugin argument placeholder"; return false; }
        if (argument.endsWith(".py") && !QFileInfo(argument).isFile()) { error="Blender worker script is missing: "+argument; return false; }
        arguments<<argument;
    }
    if (!projectPlugins) arguments<<"--no-project-plugins";
    pending_.clear(); result_={}; failure_.clear(); done_=false; ++generation_;
    process_.setProgram(blender.executable); process_.setArguments(arguments);
    // Importing user files cannot enable their embedded auto-execution.
    if (!arguments.contains("--disable-autoexec") || !arguments.contains("--factory-startup")) {
        error="Blender plugin must use factory startup and disable file auto-execution"; done_=true; return false;
    }
    timeout_.start(30*60*1000);
    process_.start();
    return true;
}

void ProcessPlugin::fail(QString reason) {
    if (failure_.isEmpty()) failure_=std::move(reason);
}
void ProcessPlugin::cancel() {
    if (done_) return;
    fail("Import cancelled"); process_.terminate();
    const auto generation=generation_;
    QTimer::singleShot(3000,this,[this,generation]{if (generation==generation_ && !done_ && running()) process_.kill();});
}
void ProcessPlugin::stdoutReady() {
    pending_+=process_.readAllStandardOutput();
    while (pending_.contains('\n')) {
        const auto index=pending_.indexOf('\n');
        const auto line=pending_.left(index); pending_.remove(0,index+1);
        if (line.size()>1048576) { fail("Worker protocol line exceeds limit"); cancel(); return; }
        QByteArray json=line;
        if (!prefix_.isEmpty()) {
            const auto prefix=prefix_.toUtf8();
            if (!line.startsWith(prefix)) { if (diagnostic) diagnostic(QString::fromUtf8(line)); continue; }
            json=line.mid(prefix.size());
        }
        QJsonParseError parse{};
        const auto event=QJsonDocument::fromJson(json,&parse).object();
        if (parse.error!=QJsonParseError::NoError || event["protocol"].toInt()!=1 || !event["event"].isString()) {
            fail("Malformed worker protocol event"); cancel(); return;
        }
        const auto kind=event["event"].toString();
        if (kind=="error") fail(event["message"].toString("Worker failed"));
        else if (kind==successEvent_) {
            if (!result_.isEmpty()) { fail("Duplicate worker result"); cancel(); return; }
            result_=event;
        }
        if (diagnostic && (kind=="log" || kind=="progress"))
            diagnostic(kind=="log" ? event["message"].toString() : "Export: "+event["phase"].toString());
    }
    if (pending_.size()>1048576) { fail("Unterminated worker protocol line exceeds limit"); cancel(); }
}
void ProcessPlugin::complete(int code,QProcess::ExitStatus status) {
    if (done_) return;
    timeout_.stop(); stdoutReady();
    if (!pending_.trimmed().isEmpty()) fail("Truncated worker output");
    if (status!=QProcess::NormalExit || code!=0) fail("Blender exited unsuccessfully ("+QString::number(code)+")");
    if (result_.isEmpty()) fail("Worker exited without an export result");
    if (QDir::cleanPath(result_["staging_dir"].toString())!=QDir::cleanPath(staging_) ||
        result_["gltf"]!="scene.gltf" || result_["metadata"]!="scene.sage_meta.json") fail("Invalid worker output paths");
    done_=true;
    const bool success=failure_.isEmpty();
    if (!success) QDir(staging_).removeRecursively();
    if (finished) finished(success,staging_,failure_);
}
} // namespace lab
