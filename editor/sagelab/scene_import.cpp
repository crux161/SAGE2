// SPDX-License-Identifier: MPL-2.0
#include "scene_import.hpp"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QUrl>
#include <QRandomGenerator>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <array>
#include <limits>

namespace lab {
namespace {
bool readObject(const QString& path,QJsonObject& object,QString& error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size()>64*1024*1024) { error="Cannot read import JSON: "+path; return false; }
    QJsonParseError parse{};
    const auto document=QJsonDocument::fromJson(file.readAll(),&parse);
    if (parse.error!=QJsonParseError::NoError || !document.isObject()) { error="Invalid JSON: "+path; return false; }
    object=document.object(); return true;
}
bool localFile(const QString& root,const QString& uri) {
    if (uri.isEmpty() || uri.contains(QChar('\0'))) return false;
    const QUrl url(uri);
    if (!url.scheme().isEmpty() || url.hasQuery() || url.hasFragment()) return false;
    const auto decoded=QUrl::fromPercentEncoding(uri.toUtf8());
    if (QDir::isAbsolutePath(decoded) || decoded.contains('\\')) return false;
    const QFileInfo file(QDir(root).filePath(decoded));
    return file.isFile() && file.canonicalFilePath().startsWith(root+"/");
}
bool validMeta(const QJsonObject& meta,QString& error) {
    if (QJsonDocument(meta).toJson(QJsonDocument::Compact).size()>1048576) { error="Object metadata exceeds limit"; return false; }
    if (meta.contains("custom_properties") && !meta["custom_properties"].isObject()) {
        error="custom_properties must be an object"; return false;
    }
    if (meta.contains("lod")) {
        const auto tier=meta["lod"].toObject()["tier"];
        if (!tier.isDouble() || tier.toDouble()!=tier.toInt(-1) || tier.toInt(-1)<0 || tier.toInt()>31) {
            error="Invalid LOD tier"; return false;
        }
    }
    if (meta.contains("collider")) {
        const auto collider=meta["collider"].toObject();
        const QStringList shapes{"convex_hull","mesh","box","sphere","capsule"};
        if (collider["backend"]!="jolt" || !shapes.contains(collider["shape"].toString())) {
            error="Invalid collider intent"; return false;
        }
    }
    if (meta.contains("shader") && (!meta["shader"].isString() || meta["shader"].toString().size()>256)) {
        error="Invalid shader remap"; return false;
    }
    return true;
}
}

bool importBundle(const Sage2SceneApi& api,Sage2Engine engine,const QString& directory,
                  Sage2AssetGuid assetNamespace,ImportedBundle& output,QString& error) {
    const auto root=QFileInfo(directory).canonicalFilePath();
    if (root.isEmpty() || !QFileInfo(root).isDir() || !localFile(root,"scene.gltf") || !localFile(root,"scene.sage_meta.json")) {
        error="Missing local glTF/sidecar bundle"; return false;
    }
    QJsonObject gltf,sidecar;
    if (!readObject(root+"/scene.gltf",gltf,error) || !readObject(root+"/scene.sage_meta.json",sidecar,error)) return false;
    if (sidecar["schema_version"].toInt()!=1 || sidecar["gltf"]!="scene.gltf" ||
        !sidecar["objects"].isArray() || !gltf["nodes"].isArray()) {
        error="Unsupported glTF/sidecar schema"; return false;
    }
    for (const auto& field : {QString("buffers"),QString("images")}) {
        for (const auto& value : gltf[field].toArray()) {
            const auto item=value.toObject();
            if (item.contains("uri") && !localFile(root,item["uri"].toString())) {
                error="Missing or nonlocal glTF resource"; return false;
            }
        }
    }
    // The current renderer has UV0 core PBR, IOR and emissive strength. It must
    // not silently ignore unsupported optional glTF extensions.
    const QStringList supported{"KHR_materials_ior","KHR_materials_emissive_strength","KHR_mesh_quantization","KHR_materials_transmission"};
    for (const auto& extension : gltf["extensionsUsed"].toArray()) if (!supported.contains(extension.toString())) {
        error="Unsupported scene extension: "+extension.toString(); return false;
    }
    const auto gltfNodes=gltf["nodes"].toArray();
    const auto gltfMeshes=gltf["meshes"].toArray();
    const auto gltfMaterials=gltf["materials"].toArray();
    QHash<int,QJsonObject> objectMetadata;
    QSet<QString> objectKeys;
    ImportedBundle result; result.directory=root;
    for (const auto& warning : sidecar["source_warnings"].toArray()) {
        if (warning.isString() && warning.toString().size()<4096) result.warnings<<warning.toString();
    }
    for (const auto& value : sidecar["objects"].toArray()) {
        if (!value.isObject()) { error="Invalid object record"; return false; }
        const auto record=value.toObject();
        const auto key=record["object_key"].toString();
        const auto meta=record["meta"].toObject();
        if (key.isEmpty() || key.size()>1024 || objectKeys.contains(key) || !record["meta"].isObject() || !validMeta(meta,error)) {
            if (error.isEmpty()) error="Invalid or duplicate sidecar object key";
            return false;
        }
        objectKeys.insert(key);
        if (record["node"].isNull()) {
            result.warnings<<"No mesh node for "+key+"; retained as source metadata only"; continue;
        }
        const auto index=record["node"].toInt(-1);
        if (!record["node"].isDouble() || index<0 || index>=gltfNodes.size() ||
            record["node"].toDouble()!=index || objectMetadata.contains(index) ||
            gltfNodes[index].toObject()["extras"].toObject()["sage2"].toObject()["object_key"]!=key) {
            error="Sidecar node/object_key does not match glTF"; return false;
        }
        objectMetadata.insert(index,QJsonObject{{"object_key",key},{"meta",meta}});
    }
    double unit=sidecar["coordinates"].toObject()["scene_meters_per_unit"].toDouble(1.0);
    if (!std::isfinite(unit) || unit<=0 || unit>1e12) { error="Invalid scene unit scale"; return false; }
    if (!validMeta(QJsonObject{{"custom_properties",sidecar["custom_properties"]}},error)) return false;
    const auto path=(root+"/scene.gltf").toUtf8();
    const auto status=api.import_gltf(engine,assetNamespace,{path.constData(),static_cast<std::uint32_t>(path.size()),0},
                                    static_cast<float>(unit),&result.root);
    if (status!=SAGE2_OK) { error="Engine scene import failed ("+QString::number(status)+")"; return false; }
    auto fail=[&](QString message) {
        (void)api.unload(engine,result.root); error=std::move(message); return false;
    };
    std::uint32_t count{};
    if (api.nodes(engine,result.root,nullptr,0,&count)!=SAGE2_OK) return fail("Cannot query imported nodes");
    result.nodes.resize(count);
    if (api.nodes(engine,result.root,result.nodes.data(),count,&count)!=SAGE2_OK) return fail("Cannot read imported nodes");
    for (const auto& node : result.nodes) {
        QJsonObject metadata;
        QString name;
        if (node.node_index==UINT32_MAX) {
            name=sidecar["source"].toString(QFileInfo(root).fileName());
            metadata={{"kind","scene"},{"bundle",root},{"schema_version",1},{"asset_namespace",QString::number(assetNamespace)},
                      {"custom_properties",sidecar["custom_properties"]},{"scene_meta",sidecar["scene_meta"]},
                      {"coordinates",sidecar["coordinates"]}};
        } else {
            if (node.node_index>=static_cast<std::uint32_t>(gltfNodes.size())) return fail("Invalid imported node association");
            const auto source=gltfNodes[static_cast<int>(node.node_index)].toObject();
            name=source["name"].toString("Node "+QString::number(node.node_index));
            metadata=objectMetadata.value(static_cast<int>(node.node_index));
            metadata["kind"]="node"; metadata["source_node"]=static_cast<int>(node.node_index);
            if (node.primitive_index!=UINT32_MAX) {
                const auto mesh=source["mesh"].toInt(-1);
                if (mesh<0 || mesh>=gltfMeshes.size()) return fail("Invalid primitive mesh association");
                const auto primitives=gltfMeshes[mesh].toObject()["primitives"].toArray();
                if (node.primitive_index>=static_cast<std::uint32_t>(primitives.size())) return fail("Invalid primitive index");
                const auto primitive=primitives[static_cast<int>(node.primitive_index)].toObject();
                const auto materialIndex=primitive["material"].toInt(-1);
                QJsonObject material;
                if (materialIndex>=0 && materialIndex<gltfMaterials.size()) material=gltfMaterials[materialIndex].toObject();
                const auto materialMeta=material["extras"].toObject()["sage2"].toObject();
                if (!validMeta(materialMeta,error)) return fail(error);
                name+=" / "+material["name"].toString("Primitive "+QString::number(node.primitive_index));
                metadata["kind"]="primitive"; metadata["primitive_index"]=static_cast<int>(node.primitive_index);
                metadata["material"]=materialMeta;
            }
        }
        const auto json=QJsonDocument(metadata).toJson(QJsonDocument::Compact);
        if (api.metadata_set(engine,node.entity,{json.constData(),static_cast<std::uint32_t>(json.size()),0})!=SAGE2_OK)
            return fail("Could not hydrate imported metadata");
        if (node.node_index!=UINT32_MAX && node.primitive_index==UINT32_MAX) {
            const auto meta=metadata["meta"].toObject();
            Sage2SceneTags tags{};
            if (meta.contains("lod")) {
                tags.flags|=SAGE2_SCENE_TAG_LOD;
                tags.lod_tier=static_cast<std::uint32_t>(meta["lod"].toObject()["tier"].toInt());
            }
            if (meta.contains("collider")) {
                const QStringList shapes{"convex_hull","mesh","box","sphere","capsule"};
                tags.flags|=SAGE2_SCENE_TAG_COLLIDER;
                tags.collider_shape=static_cast<std::uint32_t>(shapes.indexOf(meta["collider"].toObject()["shape"].toString())+1);
            }
            if (tags.flags && api.tags_set(engine,node.entity,&tags)!=SAGE2_OK) return fail("Could not hydrate collider/LOD tags");
        }
        result.names.insert(node.entity,name); result.metadata.insert(node.entity,metadata);
    }
    // Framing changes the camera, never the authored geometry or import scale.
    // Accessor bounds are transformed by the engine's exact world matrices.
    std::array<double,3> low{INFINITY,INFINITY,INFINITY}, high{-INFINITY,-INFINITY,-INFINITY};
    const auto accessors=gltf["accessors"].toArray();
    for (const auto& node : result.nodes) {
        if (node.primitive_index==UINT32_MAX) continue;
        const auto meshIndex=gltfNodes[static_cast<int>(node.node_index)].toObject()["mesh"].toInt(-1);
        const auto primitive=gltfMeshes[meshIndex].toObject()["primitives"].toArray()[static_cast<int>(node.primitive_index)].toObject();
        const auto position=primitive["attributes"].toObject()["POSITION"].toInt(-1);
        if (position<0 || position>=accessors.size()) continue;
        const auto accessor=accessors[position].toObject();
        const auto a=accessor["min"].toArray(), b=accessor["max"].toArray();
        if (a.size()!=3 || b.size()!=3) continue;
        for (int corner=0;corner<8;++corner) for (int row=0;row<3;++row) {
            double v=node.world_matrix[12+row];
            for (int k=0;k<3;++k) v+=node.world_matrix[k*4+row]*((corner&(1<<k)) ? b[k].toDouble() : a[k].toDouble());
            if (std::isfinite(v)) { low[row]=std::min(low[row],v); high[row]=std::max(high[row],v); }
        }
    }
    auto& camera=result.previewCamera;
    camera.fov_y_deg=50; camera.aperture_fstop=0;
    std::array<double,3> forward{};
    auto vector=[](const QJsonValue& value,std::array<double,3>& out) {
        const auto a=value.toArray(); if (a.size()!=3) return false;
        for (int i=0;i<3;++i) { out[i]=a[i].toDouble(NAN); if (!std::isfinite(out[i])) return false; }
        return true;
    };
    const auto sourceCamera=sidecar["source_camera"].toObject();
    std::array<double,3> position{},up{};
    const auto fov=sourceCamera["fov_y_degrees"].toDouble(NAN);
    bool authored=sourceCamera["type"]=="PERSP" && vector(sourceCamera["position_meters"],position) &&
        vector(sourceCamera["forward_y_up"],forward) && vector(sourceCamera["up_y_up"],up) && fov>=5 && fov<=150;
    if (authored) {
        const double length=std::hypot(forward[0],forward[1],forward[2]);
        authored=std::abs(length-1)<0.01 && std::abs(forward[1])<0.999;
        // Current viewport cameras support yaw/pitch; rolled/orthographic
        // author cameras remain metadata and use the bounds preview instead.
        const double horizontal=std::hypot(forward[0],forward[2]);
        const std::array<double,3> expected{-forward[0]*forward[1]/horizontal,horizontal,-forward[2]*forward[1]/horizontal};
        double dot=0; for (int i=0;i<3;++i) dot+=expected[i]*up[i];
        authored=authored && dot>0.999;
    }
    double radius=0;
    for (int i=0;i<3;++i) radius+=std::pow(high[i]-low[i],2);
    radius=std::sqrt(radius)*0.5;
    if (authored) {
        camera.position={static_cast<float>(position[0]),static_cast<float>(position[1]),static_cast<float>(position[2])};
        camera.fov_y_deg=static_cast<float>(fov);
        camera.near_plane=static_cast<float>(sourceCamera["near_meters"].toDouble(0.01));
        camera.far_plane=static_cast<float>(sourceCamera["far_meters"].toDouble(10000));
        result.hasPreviewCamera=true;
    } else if (std::isfinite(radius) && radius>0) {
        radius=std::max(radius,0.001);
        const double distance=radius/std::sin(25.0*3.141592653589793/180.0)*1.15;
        forward={-0.539163866,-0.342020143,-0.769751131};
        camera.position={static_cast<float>((low[0]+high[0])*0.5-forward[0]*distance),
            static_cast<float>((low[1]+high[1])*0.5-forward[1]*distance),
            static_cast<float>((low[2]+high[2])*0.5-forward[2]*distance)};
        camera.near_plane=static_cast<float>(radius*0.001); camera.far_plane=static_cast<float>(distance+radius*4);
        result.hasPreviewCamera=true;
        if (!sourceCamera.isEmpty()) result.warnings<<"Author camera is orthographic, rolled or unsupported; preview framed from model bounds";
    }
    if (result.hasPreviewCamera) {
        camera.yaw_deg=static_cast<float>(std::atan2(forward[0],-forward[2])*180.0/3.141592653589793);
        camera.pitch_deg=static_cast<float>(std::asin(std::clamp(forward[1],-1.0,1.0))*180.0/3.141592653589793);
        camera.focus_distance_m=static_cast<float>(std::isfinite(radius) ? std::max(radius,0.01) : 10.0);
    }
    output=std::move(result); return true;
}

QJsonObject captureBundleState(const Sage2EngineApi& core,const Sage2SceneApi& api,const Sage2LookDevApi& lookdev,
    Sage2Engine engine,Sage2Entity root,const QString& directory,const QHash<Sage2Entity,QString>& names) {
    std::uint32_t count{};
    if (api.nodes(engine,root,nullptr,0,&count)!=SAGE2_OK) return {};
    std::vector<Sage2SceneNode> nodes(count);
    if (api.nodes(engine,root,nodes.data(),count,&count)!=SAGE2_OK) return {};
    QHash<Sage2Entity,QJsonArray> keys;
    std::uint32_t bytes{};
    if (api.metadata_read(engine,root,nullptr,0,&bytes)!=SAGE2_OK) return {};
    QByteArray rootMetadata(static_cast<qsizetype>(bytes),'\0');
    if (api.metadata_read(engine,root,rootMetadata.data(),bytes,&bytes)!=SAGE2_OK) return {};
    rootMetadata.chop(1);
    const auto assetNamespace=QJsonDocument::fromJson(rootMetadata).object()["asset_namespace"].toString().toULongLong();
    for (const auto& node : nodes) keys.insert(node.entity,QJsonArray{static_cast<double>(node.node_index),static_cast<double>(node.primitive_index)});
    QJsonArray records;
    for (const auto& node : nodes) {
        Sage2Transform transform{};
        if (core.transform_get(engine,node.entity,&transform)!=SAGE2_OK) return {};
        QJsonObject record{{"key",keys[node.entity]},{"parent",keys.value(node.parent)},
            {"name",names.value(node.entity)},
            {"trs",QJsonArray{transform.position.x,transform.position.y,transform.position.z,
                transform.rotation.x,transform.rotation.y,transform.rotation.z,transform.rotation.w,
                transform.scale.x,transform.scale.y,transform.scale.z}}};
        Sage2SceneTags tags{};
        if (api.tags_get(engine,node.entity,&tags)==SAGE2_OK)
            record["tags"]=QJsonArray{static_cast<int>(tags.flags),static_cast<int>(tags.collider_shape),static_cast<int>(tags.lod_tier)};
        Sage2Renderable renderable{}; Sage2MaterialParams material{};
        if (core.renderable_get(engine,node.entity,&renderable)==SAGE2_OK &&
            lookdev.material_get(engine,renderable.material,&material)==SAGE2_OK) {
            Sage2AssetInfo meshInfo{},materialInfo{};
            if (core.asset_get_info(engine,renderable.mesh,&meshInfo)!=SAGE2_OK ||
                core.asset_get_info(engine,renderable.material,&materialInfo)!=SAGE2_OK ||
                meshInfo.guid<=assetNamespace || materialInfo.guid<=assetNamespace ||
                meshInfo.guid-assetNamespace>1000000 || materialInfo.guid-assetNamespace>1000000) return {};
            record["mesh_asset"]=static_cast<double>(meshInfo.guid-assetNamespace);
            record["material_asset"]=static_cast<double>(materialInfo.guid-assetNamespace);
            QJsonArray values;
            for (float value : material.base_color) values.append(value);
            for (float value : material.emission) values.append(value);
            for (float value : material.absorption) values.append(value);
            values.append(material.metallic); values.append(material.roughness); values.append(material.ior);
            values.append(static_cast<int>(material.flags)); record["material"]=values;
        }
        records.append(record);
    }
    return {{"version",1},{"bundle",directory},{"nodes",records}};
}

Sage2AssetGuid freeAssetNamespace(const Sage2EngineApi& core,Sage2Engine engine,Sage2AssetGuid wanted) {
    // The first asset of every import is a material.
    Sage2AssetHandle taken{};
    if (wanted && core.asset_find(engine,wanted+1,SAGE2_ASSET_MATERIAL,&taken)!=SAGE2_OK) return wanted;
    const auto guid=QRandomGenerator::global()->generate64() & UINT64_C(0x7FFFFFFFFFFFFFFF);
    return guid ? guid : 1;
}

bool restoreBundleState(const Sage2EngineApi& core,const Sage2SceneApi& api,const Sage2LookDevApi& lookdev,
    Sage2Engine engine,const QJsonObject& state,ImportedBundle& output,QString& error,Sage2AssetGuid assetNamespace) {
    if (state["version"].toInt()!=1 || !state["nodes"].isArray()) { error="Unsupported bundle state"; return false; }
    ImportedBundle result;
    if (!importBundle(api,engine,state["bundle"].toString(),freeAssetNamespace(core,engine,assetNamespace),result,error)) return false;
    auto fail=[&](QString message) { (void)api.unload(engine,result.root); error=std::move(message); return false; };
    auto key=[](const QJsonArray& value) { return QString::fromUtf8(QJsonDocument(value).toJson(QJsonDocument::Compact)); };
    QHash<QString,Sage2Entity> entities;
    for (const auto& node : result.nodes)
        entities.insert(key(QJsonArray{static_cast<double>(node.node_index),static_cast<double>(node.primitive_index)}),node.entity);
    for (const auto& node : result.nodes)
        if (api.parent_set(engine,node.entity,SAGE2_INVALID_ENTITY)!=SAGE2_OK) return fail("Cannot prepare saved hierarchy");
    QSet<QString> seen;
    for (const auto& value : state["nodes"].toArray()) {
        const auto record=value.toObject(); const auto id=key(record["key"].toArray());
        const auto entity=entities.value(id,SAGE2_INVALID_ENTITY);
        const auto values=record["trs"].toArray();
        if (entity==SAGE2_INVALID_ENTITY || seen.contains(id) || values.size()!=10) return fail("Invalid bundle node state");
        seen.insert(id);
        float v[10];
        for (int i=0;i<10;++i) {
            if (!values[i].isDouble() || !std::isfinite(values[i].toDouble())) return fail("Invalid bundle transform");
            v[i]=static_cast<float>(values[i].toDouble());
        }
        Sage2Transform transform{{v[0],v[1],v[2]},{v[3],v[4],v[5],v[6]},{v[7],v[8],v[9]}};
        Sage2Transform current{}; (void)core.transform_get(engine,entity,&current);
        const float previous[10]={current.position.x,current.position.y,current.position.z,
            current.rotation.x,current.rotation.y,current.rotation.z,current.rotation.w,
            current.scale.x,current.scale.y,current.scale.z};
        const bool unchanged=std::equal(std::begin(previous),std::end(previous),v);
        // A zero-scale imported matrix can be retained, but not inverted to
        // apply an inspector delta. Skip unchanged transforms in that case.
        if (!unchanged && core.transform_set(engine,entity,&transform)!=SAGE2_OK)
            return fail("Cannot restore bundle transform");
        const auto parentKey=record["parent"].toArray();
        const auto parent=parentKey.isEmpty() ? SAGE2_INVALID_ENTITY : entities.value(key(parentKey),SAGE2_INVALID_ENTITY);
        if ((!parentKey.isEmpty() && parent==SAGE2_INVALID_ENTITY) || api.parent_set(engine,entity,parent)!=SAGE2_OK)
            return fail("Cannot restore bundle hierarchy");
        result.names[entity]=record["name"].toString(result.names[entity]);
        if (record.contains("tags")) {
            const auto tagsArray=record["tags"].toArray();
            if (tagsArray.size()!=3) return fail("Invalid saved collider/LOD tags");
            for (const auto& value : tagsArray)
                if (!value.isDouble() || value.toDouble()!=value.toInt(-1) || value.toInt(-1)<0)
                    return fail("Invalid saved tag value");
            const Sage2SceneTags tags{static_cast<std::uint32_t>(tagsArray[0].toInt()),
                static_cast<std::uint32_t>(tagsArray[1].toInt()),static_cast<std::uint32_t>(tagsArray[2].toInt()),0};
            if (api.tags_set(engine,entity,&tags)!=SAGE2_OK) return fail("Cannot restore collider/LOD tags");
        }
        if (record.contains("material")) {
            const auto a=record["material"].toArray();
            if (a.size()!=16) return fail("Invalid saved material");
            float data[16];
            for (int i=0;i<16;++i) {
                if (!a[i].isDouble() || !std::isfinite(a[i].toDouble())) return fail("Invalid saved material value");
                data[i]=static_cast<float>(a[i].toDouble());
            }
            Sage2MaterialParams material{};
            std::copy(data,data+4,material.base_color); std::copy(data+4,data+8,material.emission);
            std::copy(data+8,data+12,material.absorption);
            material.metallic=data[12]; material.roughness=data[13]; material.ior=data[14];
            if (data[15]<0 || data[15]>SAGE2_MAT_FLAG_GLASS) return fail("Invalid saved material flags");
            material.flags=static_cast<std::uint32_t>(data[15]);
            Sage2Renderable renderable{};
            const auto meshOffset=record["mesh_asset"].toDouble();
            const auto materialOffset=record["material_asset"].toDouble();
            if (meshOffset<1 || materialOffset<1 || meshOffset>1000000 || materialOffset>1000000 ||
                std::floor(meshOffset)!=meshOffset || std::floor(materialOffset)!=materialOffset)
                return fail("Invalid saved asset association");
            const auto ns=result.metadata[result.root]["asset_namespace"].toString().toULongLong();
            if (core.asset_find(engine,ns+static_cast<quint64>(meshOffset),SAGE2_ASSET_MESH,&renderable.mesh)!=SAGE2_OK ||
                core.asset_find(engine,ns+static_cast<quint64>(materialOffset),SAGE2_ASSET_MATERIAL,&renderable.material)!=SAGE2_OK ||
                core.renderable_set(engine,entity,&renderable)!=SAGE2_OK ||
                lookdev.material_set(engine,renderable.material,&material)!=SAGE2_OK) return fail("Cannot restore material parameters");
        }
    }
    const auto rootKey=key(QJsonArray{static_cast<double>(UINT32_MAX),static_cast<double>(UINT32_MAX)});
    if (!seen.contains(rootKey)) return fail("Saved bundle has no import root");
    for (const auto& value : state["nodes"].toArray()) {
        const auto parent=value.toObject()["parent"].toArray();
        if (!parent.isEmpty() && !seen.contains(key(parent))) return fail("Saved parent was deleted");
    }
    for (auto it=entities.cbegin();it!=entities.cend();++it) if (!seen.contains(it.key())) {
        if (core.entity_destroy(engine,it.value())!=SAGE2_OK) return fail("Cannot restore deleted source nodes");
        result.names.remove(it.value()); result.metadata.remove(it.value());
    }
    std::uint32_t count{};
    if (api.nodes(engine,result.root,nullptr,0,&count)!=SAGE2_OK) return fail("Cannot query restored hierarchy");
    result.nodes.resize(count);
    if (api.nodes(engine,result.root,result.nodes.data(),count,&count)!=SAGE2_OK) return fail("Cannot read restored hierarchy");
    output=std::move(result); return true;
}
} // namespace lab
