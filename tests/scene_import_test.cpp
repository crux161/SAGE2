// SPDX-License-Identifier: MPL-2.0
#include "process_plugin.hpp"
#include "scene_import.hpp"
#include "metadata.hpp"
#include "check.h"
#include <sage2/sage2_graphics_abi.h>
#include <sage2/sage2_lookdev_abi.h>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLibrary>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <cstring>

namespace {
void write(const QString& path,const QByteArray& data) {
    QFile file(path); CHECK(file.open(QIODevice::WriteOnly)); CHECK(file.write(data)==data.size());
}
QJsonObject fixture(const QString& directory) {
    const float positions[]={0,0,0,1,0,0,0,1,0};
    write(directory+"/scene.bin",QByteArray(reinterpret_cast<const char*>(positions),sizeof(positions)));
    QJsonArray primitives;
    for (int i=0;i<2;++i) primitives.append(QJsonObject{{"attributes",QJsonObject{{"POSITION",0}}},{"material",i}});
    QJsonArray nodes{
        QJsonObject{{"name","Root"},{"translation",QJsonArray{10,0,0}},{"scale",QJsonArray{2,3,-4}},{"children",QJsonArray{1}}},
        QJsonObject{{"name","Child"},{"mesh",0},{"matrix",QJsonArray{1,0,0,0,0.25,1,0,0,0,0,1,0,3,2,1,1}}},
        QJsonObject{{"name","Instance"},{"mesh",0},{"translation",QJsonArray{0,5,0}},{"scale",QJsonArray{0,1,1}}}};
    QJsonArray records;
    for (int i=0;i<nodes.size();++i) {
        auto node=nodes[i].toObject(); const auto key=node["name"].toString();
        node["extras"]=QJsonObject{{"sage2",QJsonObject{{"object_key",key}}}}; nodes[i]=node;
        records.append(QJsonObject{{"object_key",key},{"node",i},{"meta",QJsonObject{{"custom_properties",QJsonObject{{"gameplay_tag","cloth"}}}}}});
    }
    QJsonObject gltf{{"asset",QJsonObject{{"version","2.0"}}},{"scene",0},
        {"scenes",QJsonArray{QJsonObject{{"nodes",QJsonArray{0,2}}}}},{"nodes",nodes},
        {"meshes",QJsonArray{QJsonObject{{"primitives",primitives}}}},
        {"materials",QJsonArray{QJsonObject{{"pbrMetallicRoughness",QJsonObject{{"baseColorFactor",QJsonArray{1,0,0,1}}}}},
                                QJsonObject{{"pbrMetallicRoughness",QJsonObject{{"baseColorFactor",QJsonArray{0,0,1,1}}}}}}},
        {"buffers",QJsonArray{QJsonObject{{"uri","scene.bin"},{"byteLength",36}}}},
        {"bufferViews",QJsonArray{QJsonObject{{"buffer",0},{"byteLength",36}}}},
        {"accessors",QJsonArray{QJsonObject{{"bufferView",0},{"componentType",5126},{"count",3},{"type","VEC3"},
                                                        {"min",QJsonArray{0,0,0}},{"max",QJsonArray{1,1,0}}}}}};
    write(directory+"/scene.gltf",QJsonDocument(gltf).toJson());
    QJsonObject sidecar{{"schema_version",1},{"gltf","scene.gltf"},{"source","synthetic.blend"},
        {"coordinates",QJsonObject{{"scene_meters_per_unit",0.01}}},
        {"custom_properties",QJsonObject{{"biome","vertical_city"}}},{"objects",records}};
    write(directory+"/scene.sage_meta.json",QJsonDocument(sidecar).toJson());
    return sidecar;
}
}

int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    Sage2EngineApi core{}; Sage2GraphicsApi graphics{}; Sage2SceneApi scene{}; Sage2LookDevApi lookdev{};
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION,sizeof(core),&core)==SAGE2_OK);
    CHECK(sage2_get_graphics_api(SAGE2_GRAPHICS_ABI_VERSION,sizeof(graphics),&graphics)==SAGE2_OK);
    CHECK(sage2_get_scene_api(SAGE2_SCENE_ABI_VERSION,sizeof(scene),&scene)==SAGE2_OK);
    CHECK(sage2_get_scene_api(99,sizeof(scene),&scene)==SAGE2_ERROR_ABI_VERSION);
    CHECK(sage2_get_scene_api(1,1,&scene)==SAGE2_ERROR_BUFFER_SIZE);
    CHECK(sage2_get_lookdev_api(SAGE2_LOOKDEV_ABI_VERSION,sizeof(lookdev),&lookdev)==SAGE2_OK);
    QLibrary vulkan(QStringLiteral(SAGE2_VULKAN_LIBRARY)); CHECK(vulkan.load());
    const auto proc=vulkan.resolve("vkGetInstanceProcAddr"); CHECK(proc);
    auto create=[&](std::uint32_t capacity) {
        Sage2Engine engine{};
        const Sage2EngineConfig config{1,sizeof(config),capacity,64,nullptr,nullptr};
        CHECK(core.create(&config,&engine)==SAGE2_OK);
        const Sage2GraphicsConfig gc{1,sizeof(gc),reinterpret_cast<std::uint64_t>(proc),nullptr,0,1};
        CHECK(graphics.create(engine,&gc)==SAGE2_OK); return engine;
    };
    const auto engine=create(128);
    QTemporaryDir directory; CHECK(directory.isValid());
    auto sidecar=fixture(directory.path());
    lab::ImportedBundle bundle; QString error;
    CHECK(lab::importBundle(scene,engine,directory.path(),0x123400,bundle,error));
    CHECK(bundle.hasPreviewCamera && bundle.previewCamera.fov_y_deg==50);
    CHECK(std::abs(bundle.previewCamera.position.x)<2 && std::abs(bundle.previewCamera.position.y)<2 &&
          std::abs(bundle.previewCamera.position.z)<2); // bounds and source scale apply once
    CHECK(bundle.nodes.size()==8); // import root + 3 source nodes + 4 primitives
    Sage2Entity parent{},child{};
    QSet<quint64> materials;
    QHash<int,quint64> primitiveMeshes;
    for (const auto& node : bundle.nodes) {
        if (node.node_index==0 && node.primitive_index==UINT32_MAX) parent=node.entity;
        if (node.node_index==1 && node.primitive_index==UINT32_MAX) {
            child=node.entity;
            CHECK(std::abs(node.world_matrix[12]-0.16f)<1e-6f);
            CHECK(std::abs(node.world_matrix[13]-0.06f)<1e-6f);
            CHECK(std::abs(node.world_matrix[14]+0.04f)<1e-6f);
            CHECK(std::abs(node.world_matrix[4]-0.005f)<1e-6f); // affine shear retained
        }
        if (node.primitive_index!=UINT32_MAX) {
            Sage2Renderable renderable{}; CHECK(core.renderable_get(engine,node.entity,&renderable)==SAGE2_OK);
            materials.insert(renderable.material);
            const int index=static_cast<int>(node.primitive_index);
            if (primitiveMeshes.contains(index)) CHECK(primitiveMeshes[index]==renderable.mesh);
            primitiveMeshes[index]=renderable.mesh;
            Sage2MaterialParams material{}; CHECK(lookdev.material_get(engine,renderable.material,&material)==SAGE2_OK);
            CHECK(index==0 ? material.base_color[0]==1 : material.base_color[2]==1);
        }
    }
    CHECK(materials.size()==2 && primitiveMeshes.size()==2);
    // Scripts are compiled with GUIDs that the project library works out from the file alone.
    {
        const auto base=sage2::project::bundle_namespace("Assets/Fixture");
        lab::ImportedBundle own;
        CHECK(lab::freeAssetNamespace(core,engine,base)==base);
        CHECK(lab::importBundle(scene,engine,directory.path(),base,own,error));
        CHECK(lab::freeAssetNamespace(core,engine,base)!=base);
        QFile source(directory.path()+"/scene.gltf"); CHECK(source.open(QIODevice::ReadOnly));
        std::vector<sage2::project::MetaAsset> assets; std::string problem;
        CHECK(sage2::project::bundle_assets(source.readAll().toStdString(),"Assets/Fixture",assets,problem));
        CHECK(assets.size()==4 && assets[0].id=="Fixture/Material/Material 1" && assets[3].id=="Fixture/Mesh/Mesh 1/2");
        for (const auto& node : own.nodes) {
            if (node.primitive_index==UINT32_MAX) continue;
            Sage2Renderable renderable{}; CHECK(core.renderable_get(engine,node.entity,&renderable)==SAGE2_OK);
            const auto& mesh=assets[2+node.primitive_index]; const auto& material=assets[node.primitive_index];
            Sage2AssetHandle found{};
            CHECK(mesh.type==SAGE2_ASSET_MESH && core.asset_find(engine,mesh.guid,mesh.type,&found)==SAGE2_OK && found==renderable.mesh);
            CHECK(material.type==SAGE2_ASSET_MATERIAL && core.asset_find(engine,material.guid,material.type,&found)==SAGE2_OK && found==renderable.material);
        }
        CHECK(scene.unload(engine,own.root)==SAGE2_OK);
        CHECK(lab::freeAssetNamespace(core,engine,base)==base);
    }
    const Sage2SceneTags tags{SAGE2_SCENE_TAG_LOD|SAGE2_SCENE_TAG_COLLIDER,SAGE2_COLLIDER_BOX,2,0};
    CHECK(scene.tags_set(engine,child,&tags)==SAGE2_OK);
    Sage2SceneTags copied{}; CHECK(scene.tags_get(engine,child,&copied)==SAGE2_OK);
    CHECK(copied.lod_tier==2 && copied.collider_shape==SAGE2_COLLIDER_BOX);
    const Sage2SceneTags invalid{SAGE2_SCENE_TAG_LOD,0,32,0};
    CHECK(scene.tags_set(engine,child,&invalid)==SAGE2_ERROR_ARGUMENT);
    CHECK(scene.parent_set(engine,parent,child)==SAGE2_ERROR_ARGUMENT);
    Sage2Transform transform{}; CHECK(core.transform_get(engine,parent,&transform)==SAGE2_OK);
    transform.position.x+=1; CHECK(core.transform_set(engine,parent,&transform)==SAGE2_OK);
    std::uint32_t count{}; CHECK(scene.nodes(engine,bundle.root,nullptr,0,&count)==SAGE2_OK);
    std::vector<Sage2SceneNode> updated(count); CHECK(scene.nodes(engine,bundle.root,updated.data(),count,&count)==SAGE2_OK);
    for (const auto& node : updated) if (node.entity==child) CHECK(std::abs(node.world_matrix[12]-0.17f)<1e-6f);
    char untouched='X'; std::uint32_t required=999;
    CHECK(scene.metadata_read(engine,child,&untouched,1,&required)==SAGE2_ERROR_BUFFER_SIZE);
    CHECK(untouched=='X' && required==999);
    bundle.names[child]="Renamed Child";
    const auto state=lab::captureBundleState(core,scene,lookdev,engine,bundle.root,directory.path(),bundle.names);
    CHECK(!state.isEmpty());
    lab::ImportedBundle reopened;
    CHECK(lab::restoreBundleState(core,scene,lookdev,engine,state,reopened,error));
    CHECK(reopened.nodes.size()==bundle.nodes.size());
    for (const auto& node : reopened.nodes) if (node.node_index==1 && node.primitive_index==UINT32_MAX) {
        CHECK(std::abs(node.world_matrix[12]-0.17f)<1e-6f);
        CHECK(reopened.names[node.entity]=="Renamed Child");
        CHECK(scene.tags_get(engine,node.entity,&copied)==SAGE2_OK && copied.collider_shape==SAGE2_COLLIDER_BOX);
    }
    CHECK(scene.unload(engine,reopened.root)==SAGE2_OK);
    auto deletedState=state;
    QJsonArray retained;
    for (const auto& value : state["nodes"].toArray())
        if (value.toObject()["key"].toArray()[0].toDouble()!=2) retained.append(value);
    deletedState["nodes"]=retained;
    CHECK(lab::restoreBundleState(core,scene,lookdev,engine,deletedState,reopened,error));
    CHECK(reopened.nodes.size()==5);
    CHECK(scene.unload(engine,reopened.root)==SAGE2_OK);
    // Bad sidecars/resources are rejected before any entity/asset mutation.
    auto records=sidecar["objects"].toArray(); records.append(records[0]); sidecar["objects"]=records;
    write(directory.path()+"/scene.sage_meta.json",QJsonDocument(sidecar).toJson());
    lab::ImportedBundle rejected;
    CHECK(!lab::importBundle(scene,engine,directory.path(),0x223400,rejected,error));
    CHECK(rejected.root==SAGE2_INVALID_ENTITY);
    QTemporaryDir outside; CHECK(outside.isValid());
    write(outside.path()+"/external.bin",QByteArray(36,'\0'));
    QFile gltfFile(directory.path()+"/scene.gltf"); CHECK(gltfFile.open(QIODevice::ReadOnly));
    auto unsafe=QJsonDocument::fromJson(gltfFile.readAll()).object(); gltfFile.close();
    auto buffers=unsafe["buffers"].toArray(); auto buffer=buffers[0].toObject();
    buffer["uri"]=QDir(directory.path()).relativeFilePath(outside.path()+"/external.bin");
    buffers[0]=buffer; unsafe["buffers"]=buffers;
    write(directory.path()+"/scene.gltf",QJsonDocument(unsafe).toJson());
    CHECK(!lab::importBundle(scene,engine,directory.path(),0x223400,rejected,error));
    CHECK(error.contains("resource"));
    CHECK(scene.unload(engine,bundle.root)==SAGE2_OK);
    CHECK(graphics.scene_items(engine,nullptr,0,&count)==SAGE2_OK && count==0);
    CHECK(graphics.asset_items(engine,nullptr,0,&count)==SAGE2_OK && count==0);
    fixture(directory.path());
    const auto tiny=create(4);
    CHECK(!lab::importBundle(scene,tiny,directory.path(),0x323400,rejected,error));
    CHECK(graphics.scene_items(tiny,nullptr,0,&count)==SAGE2_OK && count==0);
    CHECK(graphics.asset_items(tiny,nullptr,0,&count)==SAGE2_OK && count==0);
    const auto clean=[&](Sage2Engine e) { Sage2GraphicsInfo seen{}; return graphics.info(e,&seen)==SAGE2_OK && seen.sync_validation && !seen.validation_errors && !seen.validation_warnings; };
    CHECK(clean(tiny));
    CHECK(core.destroy(tiny)==SAGE2_OK);
    // Microscopic local triangles and genuinely empty helper primitives both
    // retain their node/material associations. Neither normalizes geometry.
    for (const float extent : {1e-5f,0.0f}) {
        fixture(directory.path());
        const float positions[]={0,0,0,extent,0,0,0,extent,0};
        write(directory.path()+"/scene.bin",QByteArray(reinterpret_cast<const char*>(positions),sizeof(positions)));
        CHECK(lab::importBundle(scene,engine,directory.path(),0x723400,reopened,error));
        CHECK(reopened.nodes.size()==8);
        if (extent==0) {
            Sage2GraphicsInfo info{}; CHECK(graphics.info(engine,&info)==SAGE2_OK);
            CHECK(QString::fromUtf8(info.diagnostic).contains("2 empty primitives retained"));
        }
        CHECK(scene.unload(engine,reopened.root)==SAGE2_OK);
    }
    CHECK(clean(engine));
    CHECK(core.destroy(engine)==SAGE2_OK);

#ifndef Q_OS_WIN
    // Exercise actual QProcess delivery, including partial lines and native
    // chatter. Python is a fake executable fixture, never a product dependency.
    const auto fake=directory.path()+"/fake blender";
    const QByteArray script=QByteArray("#!")+SAGE2_TEST_PYTHON+R"PY(
import sys,json,pathlib,time
if '--version' in sys.argv:
    print('Blender 4.2.0'); sys.exit(0)
stage=pathlib.Path(sys.argv[sys.argv.index('--')+1]); stage.mkdir()
if 'hang' in sys.argv: time.sleep(60)
if 'slow' in sys.argv: time.sleep(3.3)
print('Blender native startup',flush=True)
record='@saltimbocca '+json.dumps(dict(protocol=1,event='result',staging_dir=str(stage),gltf='scene.gltf',metadata='scene.sage_meta.json'))+'\n'
if 'malformed' in sys.argv: record='@saltimbocca invalid-json\n'
sys.stdout.write(record[:15]); sys.stdout.flush(); time.sleep(0.02)
sys.stdout.write(record[15:]); sys.stdout.flush()
sys.exit(7 if 'crash' in sys.argv else 0)
)PY";
    write(fake,script); CHECK(QFile::setPermissions(fake,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
    const auto manifestPath=directory.path()+"/plugin.json";
    QJsonObject manifest{{"schema_version",1},{"kind","process"},{"tier",3},
        {"entrypoint",QJsonObject{{"program","${blender}"},{"arguments",QJsonArray{"--factory-startup","--disable-autoexec","--","${staging_dir}"}}}},
        {"protocol",QJsonObject{{"version",1},{"stdout","prefixed-json-lines"},{"prefix","@saltimbocca "},{"success_event","result"}}},
        {"requirements",QJsonObject{{"blender",QJsonObject{{"minimum","4.2.0"}}}}}};
    write(manifestPath,QJsonDocument(manifest).toJson());
    const auto blend=directory.path()+"/scene with spaces.blend"; write(blend,"fixture");
    lab::ProcessPlugin plugin;
    CHECK(plugin.load(manifestPath,error));
    CHECK(!plugin.findBlender(directory.path()+"/missing",error));
    const auto instance=plugin.findBlender(fake,error); CHECK(instance);
    const auto oldBlender=directory.path()+"/old blender";
    auto oldScript=script; oldScript.replace("Blender 4.2.0","Blender 3.6.0"); write(oldBlender,oldScript);
    CHECK(QFile::setPermissions(oldBlender,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
    CHECK(!plugin.findBlender(oldBlender,error));
    for (int mode=0;mode<5;++mode) {
        {
            auto entry=manifest["entrypoint"].toObject();
            QJsonArray arguments{"--factory-startup","--disable-autoexec","--","${staging_dir}"};
            const QStringList modes{"","crash","malformed","hang","slow"};
            if (mode) arguments.append(modes[mode]);
            entry["arguments"]=arguments; manifest["entrypoint"]=entry; write(manifestPath,QJsonDocument(manifest).toJson());
            CHECK(plugin.load(manifestPath,error));
        }
        QEventLoop loop; bool called=false,success=false;
        plugin.finished=[&](bool ok,QString,QString){called=true;success=ok;loop.quit();};
        CHECK(plugin.start(blend,directory.path()+"/stage"+QString::number(mode),*instance,error));
        if (mode==3) QTimer::singleShot(100,&plugin,&lab::ProcessPlugin::cancel);
        QTimer::singleShot(10000,&loop,&QEventLoop::quit); loop.exec();
        CHECK(called && success==(mode==0 || mode==4));
    }
#endif
    std::puts("PASS C11 scene matrices/hierarchy/instances/materials/metadata/rollback and QProcess contract");
}
