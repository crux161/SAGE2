// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <sage2/sage2_scene_abi.h>
#include <sage2/sage2_lookdev_abi.h>
#include <QHash>
#include <QJsonObject>
#include <QStringList>
#include <vector>
namespace lab {
struct ImportedBundle {
    Sage2Entity root{SAGE2_INVALID_ENTITY};
    QString directory;
    QHash<Sage2Entity,QString> names;
    QHash<Sage2Entity,QJsonObject> metadata;
    std::vector<Sage2SceneNode> nodes;
    QStringList warnings;
    Sage2Camera previewCamera{};
    bool hasPreviewCamera{};
};
bool importBundle(const Sage2SceneApi&,Sage2Engine,const QString& directory,
                  Sage2AssetGuid assetNamespace,ImportedBundle&,QString& error);
QJsonObject captureBundleState(const Sage2EngineApi&,const Sage2SceneApi&,const Sage2LookDevApi&,
    Sage2Engine,Sage2Entity,const QString& directory,const QHash<Sage2Entity,QString>& names);
bool restoreBundleState(const Sage2EngineApi&,const Sage2SceneApi&,const Sage2LookDevApi&,
    Sage2Engine,const QJsonObject&,ImportedBundle&,QString& error,Sage2AssetGuid assetNamespace=0);
// The namespace that scripts know, unless a loaded import uses it already: then, as for 0, a random one.
Sage2AssetGuid freeAssetNamespace(const Sage2EngineApi&,Sage2Engine,Sage2AssetGuid wanted);
} // namespace lab
