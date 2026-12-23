// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QObject>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>
#include <QVersionNumber>
#include <functional>
#include <optional>

namespace lab {
struct BlenderInstance { QString executable; QVersionNumber version; };

// Host-only manifest and QProcess adapter. No Python/Blender runtime is linked.
class ProcessPlugin final : public QObject {
public:
    explicit ProcessPlugin(QObject* parent=nullptr);
    ~ProcessPlugin() override;
    bool load(const QString& manifest, QString& error);
    std::optional<BlenderInstance> findBlender(const QString& configured, QString& error) const;
    bool start(const QString& source, const QString& staging, const BlenderInstance&, QString& error,
               bool projectPlugins=false);
    void cancel();
    bool running() const { return process_.state()!=QProcess::NotRunning; }
    QString manifestPath() const { return manifestPath_; }
    QString minimumBlender() const { return minimum_.toString(); }
    std::function<void(QString)> diagnostic;
    std::function<void(bool,QString,QString)> finished; // success, staging, error
private:
    void stdoutReady();
    void fail(QString);
    void complete(int,QProcess::ExitStatus);
    QJsonObject manifest_, result_;
    QString manifestPath_, staging_, source_, prefix_, successEvent_, failure_;
    QVersionNumber minimum_{4,2,0}, maximum_;
    QProcess process_;
    QTimer timeout_;
    QByteArray pending_;
    bool done_{true};
    quint64 generation_{};
};
} // namespace lab
