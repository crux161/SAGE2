// SPDX-License-Identifier: Apache-2.0
// M8 GPU-driven world expansion: streamed prop and foliage points become
// visibility-buffer instances (near) or impostor cards (far), cascades get their
// own cluster lists, and both rasterise with no per-object CPU work.
#include "world_pass.slangh"
#include "prop_colors.slangh"

struct GpuClusterDesc {
    float4 sphere, parent_sphere, cone;
    float cluster_error, parent_error;
    uint page_id, vertex_word_off, tri_word_off, counts_and_lod, child_page_first, child_page_count, material_hint, group_id, pad0, pad1;
};
struct GpuVisibleCluster { uint instance_id, cluster_id, physical_slot, flags; };
struct WorldBatch { float3 origin; uint first; uint count; uint kind; uint pad0; uint pad1; }; // kind 0 props, 1 foliage
struct WorldChunk { uint batch; uint offset; };
struct PropInstance { float px, py, pz, yaw, sx, sy, sz, pitch; uint mesh, palette, style, seed; };
struct FoliagePoint { uint xz; float y; uint packed; uint traits; }; // engine/src/world/flora.hpp
struct WorldMesh { uint cluster_first, cluster_count; float radius; uint pad; };
struct WorldPush { uint cascade; uint pad0; uint pad1; uint pad2; };
[[vk::push_constant]] ConstantBuffer<WorldPush> push;

[[vk::binding(0, 0)]] ConstantBuffer<VisBufUniforms> ubo;
[[vk::binding(1, 0)]] ConstantBuffer<WorldPass> wp;

float4 mul_cascade(uint c, float4 v) {
    return float4(dot(wp.csm_vp_r[c][0], v), dot(wp.csm_vp_r[c][1], v), dot(wp.csm_vp_r[c][2], v), dot(wp.csm_vp_r[c][3], v));
}
float3 transform_point(GpuVisInstance inst, float3 p) {
    float4 hp = float4(p, 1.0);
    return float3(dot(inst.model_r0, hp), dot(inst.model_r1, hp), dot(inst.model_r2, hp));
}

#ifdef STAGE_COMPUTE
[[vk::binding(2, 0)]] StructuredBuffer<WorldBatch> batches;
[[vk::binding(3, 0)]] StructuredBuffer<WorldChunk> chunks;
[[vk::binding(4, 0)]] StructuredBuffer<PropInstance> props;
[[vk::binding(5, 0)]] StructuredBuffer<FoliagePoint> foliage;
[[vk::binding(6, 0)]] StructuredBuffer<WorldMesh> meshes;
[[vk::binding(7, 0)]] RWStructuredBuffer<GpuVisInstance> instances;
// [0..2] cull dispatch, [3] raw instances, [4..7] camera cards draw, [8..11] shadow cards draw,
// [12..23] cascade cluster draws, [24] near trees, [25] grass, [26] props, [27..30] cluster draw of the mirrored view,
// [32..39] what the fields hold at the camera, [40..43] draw of the cards that only the mirrored view has: `cards` behind the first limits.z
[[vk::binding(8, 0)]] RWStructuredBuffer<uint> args;
[[vk::binding(9, 0)]] RWStructuredBuffer<WorldCard> cards;
[[vk::binding(10, 0)]] RWStructuredBuffer<WorldCard> shadow_cards;
[[vk::binding(11, 0)]] StructuredBuffer<GpuClusterDesc> clusters;
[[vk::binding(12, 0)]] StructuredBuffer<uint> page_table;
[[vk::binding(14, 0)]] RWStructuredBuffer<GpuVisibleCluster> shadow_visible;
[[vk::binding(16, 0)]] ConstantBuffer<FieldUniforms> fields; // M9 field bus
[[vk::binding(17, 0)]] Texture3D<float4> field_air_map;
[[vk::binding(18, 0)]] SamplerState field_air_sampler;
[[vk::binding(19, 0)]] Texture2DArray<float4> field_marks_map;
[[vk::binding(20, 0)]] SamplerState field_marks_sampler;
[[vk::binding(23, 0)]] ConstantBuffer<NearUniforms> near_ubo; // M9 water: the rivers, and what moves around the player
[[vk::binding(24, 0)]] StructuredBuffer<RiverNode> river_nodes;
[[vk::binding(25, 0)]] StructuredBuffer<uint> river_table;
[[vk::binding(26, 0)]] Texture2DArray<float4> near_pictures;
#define NEAR_RIVERS
#include "world_near.slangh"

static const uint kMirrorCards = 8192u; // engine/src/render/water_mirror.hpp
// Plants that are smaller than this in the mirrored view are cards there, though the picture itself has their geometry.
bool mirror_card(float half_size, float dist) { return half_size * ubo.cam_pos_fov.w * ubo.screen_params.y * 0.25 < 110.0 * dist; }
static const float kMirrorGrass = 30.0; // m: beyond that, ground cover is too small in the mirrored view to be drawn
static const uint kMeshTree = 58u, kMeshCount = kMeshTree + kSpecies; // meshes[lod * kMeshCount + mesh]; props carry two coarse proxies
static const uint kMeshCobbles = 53u; // kPropRiverCobbles and the shingle after it: half buried, their shade hardly leaves them
static const uint kMeshRubble = 19u; // kPropIshigaki and the corner after it: podium stones

uint hash1(uint v) { v = (v ^ (v >> 16)) * 0x45d9f3bu; v = (v ^ (v >> 16)) * 0x45d9f3bu; return v ^ (v >> 16); }
float unit(uint h) { return float(h & 0xFFFFFFu) * (1.0 / 16777216.0); }

bool in_frustum(float3 c, float r) {
    [unroll] for (uint i = 0u; i < 6u; ++i) if (dot(ubo.frustum_planes[i].xyz, c) + ubo.frustum_planes[i].w < -r) return false;
    return true;
}
// What calm water mirrors: the turned over world within the picture, which reaches a little beyond the screen.
bool in_mirror(float3 c, float r) {
    float top = c.y + r - wp.mirror.x, eye = ubo.cam_pos_fov.y - wp.mirror.x;
    if (wp.mirror.y == 0.0 || top < 0.0) return false;
    // The way to it from the turned over eye crosses the level of the water. Where that is beyond all water, land is in between.
    if ((length(c.xz - ubo.cam_pos_fov.xz) - r) * eye > wp.mirror.y * (eye + top)) return false;
    float3 m = mirrored(c, wp.mirror.x);
    return in_frustum(m, r + 0.08 * length(m - ubo.cam_pos_fov.xyz));
}
bool in_picture(float3 c, float r) { return in_frustum(c, r) || in_mirror(c, r); }
// Shadow casters off screen still matter: keep anything that can reach the cascades.
bool casts_into_view(float3 c, float r) {
    float3 d = c - ubo.cam_pos_fov.xyz;
    float along = clamp(dot(d, wp.sun_dir.xyz), 0.0, 400.0);
    if (length(d - wp.sun_dir.xyz * along) > wp.shadow.x + r) return false;
    float3 e = c - wp.sun_dir.xyz * (along + 120.0); // the shadow swept away from the sun
    [unroll] for (uint i = 0u; i < 6u; ++i) {
        float4 p = ubo.frustum_planes[i];
        if (max(dot(p.xyz, c), dot(p.xyz, e)) + p.w < -r) return false;
    }
    return true;
}
void emit(GpuVisInstance inst) {
    uint slot;
    InterlockedAdd(args[3], 1u, slot);
    if (slot < wp.limits.y) instances[slot] = inst;
}

static const float4 kPalette[8] = {
    float4(0.075, 0.105, 0.125, 0.42), float4(0.36, 0.075, 0.045, 0.50), float4(0.36, 0.345, 0.32, 0.80),
    float4(0.125, 0.080, 0.052, 0.62), float4(0.42, 0.31, 0.15, 0.42), float4(0.30, 0.285, 0.265, 0.88),
    float4(0.115, 0.112, 0.115, 0.82), float4(0.36, 0.325, 0.27, 0.86) }; // basalt, pale sandstone

void expand_prop(WorldBatch b, uint i) {
    PropInstance p = props[b.first + i];
    uint mesh = min(p.mesh, kMeshTree - 1u);
    WorldMesh m = meshes[mesh];
    if (m.cluster_count == 0u) return;
    float3 pos = b.origin + float3(p.px, p.py, p.pz);
    float s = max(p.sx, max(p.sy, p.sz));
    float r = m.radius * s;
    float dist = length(pos - ubo.cam_pos_fov.xyz);
    float px = r * ubo.cam_pos_fov.w * ubo.screen_params.y / max(dist - r, 0.5);
    if (px < 1.6) return;
    if (px < 26.0) m = meshes[(px < 8.0 ? 2u : 1u) * kMeshCount + mesh];
    if (!in_picture(pos, r) && !casts_into_view(pos, r)) return;
    float cy = cos(p.yaw), sy = sin(p.yaw), cp = cos(p.pitch), sp = sin(p.pitch);
    GpuVisInstance o;
    if (p.style == 5u || p.style == 0u || p.style == 10u) { // spline masonry pitches along its length (X), rotation Y * Z
        o.model_r0 = float4(cy * cp * p.sx, -cy * sp * p.sy, sy * p.sz, pos.x);
        o.model_r1 = float4(sp * p.sx, cp * p.sy, 0.0, pos.y);
        o.model_r2 = float4(-sy * cp * p.sx, sy * sp * p.sy, cy * p.sz, pos.z);
    } else {
        o.model_r0 = float4(cy * p.sx, sy * sp * p.sy, sy * cp * p.sz, pos.x);
        o.model_r1 = float4(0.0, cp * p.sy, -sp * p.sz, pos.y);
        o.model_r2 = float4(-sy * p.sx, cy * sp * p.sy, cy * cp * p.sz, pos.z);
    }
    float4 c = kPalette[min(p.palette, 7u)];
    float t = unit(hash1(p.seed * 7919u + p.mesh)) - 0.5;
    o.base_color = float4(c.rgb * (1.0 + t * 0.30), saturate(c.a + t * 0.08));
    o.mat_extra = float4(p.style == 3u ? 0.75 : 0.0, 2.0 + float(mesh), /* shadow proxy index */ float(p.style), float(p.seed));
    o.cluster_first = m.cluster_first; o.cluster_count = m.cluster_count;
    o.radius_bits = asuint(r); o.max_scale = s;
    emit(o);
    InterlockedAdd(args[26], 1u);
}

// How far each species is drawn as geometry and as a card, as shares of the user's two distances. Undergrowth
// is hidden by the canopy long before the canopy itself fades; a cedar is twice as tall as the others and its card coarser; ground cover has its own distance and no cards.
static const float2 kReach[kSpecies] = { float2(1.0, 1.0), float2(1.0, 1.0), float2(1.0, 1.0), float2(0.0, 0.0), float2(1.6, 1.0), float2(0.85, 0.45), float2(0.60, 0.18), float2(0.0, 0.0), float2(0.70, 0.17), float2(0.0, 0.0) };

// Pondweed: its mesh streams along +x. The current turns it, draws it out and presses it down, and waves run along the bed.
void expand_pondweed(float3 pos, float scale, float tint, float stress, float jitter, float dist) {
    float reach = wp.foliage.z * (0.55 + 0.45 * jitter);
    if (dist > reach || !in_frustum(pos + float3(0.0, 0.3, 0.0), 1.7 * scale + 0.6)) return;
    scale *= 1.0 - smoothstep(0.82, 1.0, dist / max(reach, 1.0));
    RiverHere river = river_at(pos.xz);
    if (!river.water) return;
    float depth = river.level - pos.y, share = near_share(pos.xz);
    float2 flow = river_speed(river, depth);
    if (share > 0.0) flow = lerp(flow, near_pictures.SampleLevel(field_air_sampler, float3((pos.xz - near_ubo.corner.xy) / (near_ubo.corner.z * float(kNearSide)), 0.0), 0.0).xy, share);
    float speed = length(flow), lay = speed / (speed + 0.35);
    float2 way = speed > 0.02 ? flow / speed : river.way / max(length(river.way), 1e-3);
    float2 down = float2(way.x < 0.0 ? -1.0 : 1.0, way.y < 0.0 ? -1.0 : 1.0); // whole waves in 256 m, so they do not jump with the render origin
    float phase = wp.sun_dir.w * (0.9 + 0.8 * min(speed, 2.0)) - dot(pos.xz, down) * (6.28318530718 * 40.0 / 256.0) + jitter * 1.5;
    float turn = (jitter - 0.5) * 0.5 + (0.07 + 0.13 * lay) * sin(phase) + 0.05 * sin(phase * 2.3 + jitter * 9.0);
    float2 d = float2(way.x * cos(turn) - way.y * sin(turn), way.x * sin(turn) + way.y * cos(turn));
    float along = lerp(0.45, 1.10, lay) * scale, up = lerp(1.35, 0.65, lay) * (1.0 + 0.14 * sin(phase * 0.7 + 1.0)) * scale;
    up = clamp(up, 0.0, 1.6 * max(depth, 0.02)); // half a metre tall at scale 1: it stays under the surface
    GpuVisInstance o;
    o.model_r0 = float4(d.x * along, 0.0, -d.y * scale, pos.x);
    o.model_r1 = float4(0.0, up, 0.0, pos.y);
    o.model_r2 = float4(d.y * along, 0.0, d.x * scale, pos.z);
    o.base_color = float4(tint, stress, scale, 0.60);
    o.mat_extra = float4(0.0, 0.0, 16.0 + 9.0, 0.0);
    WorldMesh m = meshes[kMeshTree + 9u];
    o.cluster_first = m.cluster_first; o.cluster_count = m.cluster_count;
    float most = max(max(along, up), scale);
    o.radius_bits = asuint(m.radius * most); o.max_scale = most;
    emit(o);
    InterlockedAdd(args[25], 1u);
}

void expand_foliage(WorldBatch b, uint i) {
    FoliagePoint f = foliage[b.first + i];
    uint species = f.packed & 15u;
    float yaw = float((f.packed >> 4) & 1023u) * (6.28318530718 / 1024.0);
    float tint = float((f.packed >> 14) & 255u) * (1.0 / 255.0);
    float scale = float(f.packed >> 22) * (4.0 / 1023.0);
    float stress = float((f.traits >> 8) & 255u) * (1.0 / 255.0);
    float3 pos = b.origin + float3(float(f.xz & 0xFFFFu) * (1.0 / 64.0), f.y, float(f.xz >> 16) * (1.0 / 64.0));
    uint h = hash1(f.packed ^ (f.xz * 3u));
    if (unit(h) >= wp.foliage.w) return;
    float dist = length(pos - ubo.cam_pos_fov.xyz);
    float jitter = unit(hash1(h + 1u));
    if (species == 9u) { expand_pondweed(pos, scale, tint, stress, jitter, dist); return; }
    float half_size = wp.card_extent[species].x * scale;
    float3 centre = pos + float3(0.0, wp.card_extent[species].y * scale, 0.0);
    bool ground = species == 3u || species == 7u;
    // The shared wind bends a plant downwind and makes it swing about that; shear keeps every later stage consistent.
    float2 wind = field_air(fields, field_air_map, field_air_sampler, centre).xz;
    float speed = length(wind);
    float swing = sin(wp.sun_dir.w * (1.3 + 0.7 * jitter) + jitter * 40.0);
    float2 give = species == 3u ? float2(0.022, 0.030) : species == 7u ? float2(0.008, 0.012) : species == 8u ? float2(0.010, 0.014) : float2(0.0010, 0.0022); // steady, swinging; per m/s
    float2 bend = (wind * (give.x + give.y * swing) + float2(-wind.y, wind.x) * (give.y * 0.4 * sin(wp.sun_dir.w * 0.9 + jitter * 23.0))) / (1.0 + speed * (ground || species == 8u ? 0.045 : 0.012));
    // A tree keeps the lean it grew with; packed over +-kMaxLean.
    float2 lean = bend
                + (float2(float((f.traits >> 16) & 255u), float(f.traits >> 24)) * (2.0 / 255.0) - 1.0) * 0.35;
    bool visible = ground ? in_frustum(centre, half_size * 1.45) || (dist < kMirrorGrass && in_mirror(centre, half_size * 1.45)) : in_picture(centre, half_size * 1.45);
    if (ground) {
        float reach = wp.foliage.z * (0.55 + 0.45 * jitter);
        if (dist > reach || !visible) return;
        scale *= 1.0 - smoothstep(0.82, 1.0, dist / max(reach, 1.0));
        float4 marks = field_marks(fields, field_marks_map, field_marks_sampler, pos.xz);
        scale *= (1.0 - 0.75 * marks.w) * (1.0 - 0.85 * marks.z) * (1.0 - 0.6 * saturate(marks.y * 4.0)); // trodden, burnt, buried
    } else {
        if (dist > wp.foliage.y * kReach[species].y * (0.68 + 0.32 * jitter)) return;
        bool caster = dist < wp.shadow.x && casts_into_view(centre, half_size * 1.45) && ((species != 6u && species != 8u) || dist < 60.0);
        bool near_mesh = dist < wp.foliage.x * kReach[species].x + jitter * 6.0 - 3.0;
        WorldCard card;
        card.pos_scale = float4(pos, scale);
        card.species_tint = species | (uint(tint * 255.0) << 8) | (uint(stress * 255.0) << 24);
        card.yaw = yaw; card.lean_x = lean.x; card.lean_z = lean.y;
        if (caster) { // near trees cast from geometry in the first cascade and from this card beyond it
            uint slot; InterlockedAdd(args[9], 1u, slot);
            card.species_tint |= near_mesh ? 0x10000u : 0u;
            if (slot < wp.limits.z) shadow_cards[slot] = card;
        }
        card.species_tint &= 0xFF00FFFFu;
        if (near_mesh && wp.mirror.y != 0.0 && mirror_card(half_size, dist) && in_mirror(centre, half_size * 1.45)) {
            uint slot; InterlockedAdd(args[41], 1u, slot);
            if (slot < kMirrorCards) cards[wp.limits.z + slot] = card;
        }
        if (!near_mesh) {
            if (!visible) return;
            uint slot; InterlockedAdd(args[5], 1u, slot);
            if (slot < wp.limits.z) cards[slot] = card;
            return;
        }
        if (!visible && !caster) return;
    }
    WorldMesh m = meshes[kMeshTree + species];
    float cy = cos(yaw) * scale, sy = sin(yaw) * scale;
    GpuVisInstance o;
    o.model_r0 = float4(cy, lean.x * scale, sy, pos.x);
    o.model_r1 = float4(0.0, scale, 0.0, pos.y);
    o.model_r2 = float4(-sy, lean.y * scale, cy, pos.z);
    o.base_color = float4(tint, stress, scale, ground ? 0.72 : 0.78);
    o.mat_extra = float4(0.0, ground ? 0.0 : 1.0, 16.0 + float(species), 0.0);
    o.cluster_first = m.cluster_first; o.cluster_count = m.cluster_count;
    float l = length(lean), stretch = scale * 0.5 * (l + sqrt(l * l + 4.0)); // the most that this shear lengthens anything
    o.radius_bits = asuint(m.radius * stretch); o.max_scale = stretch;
    emit(o);
    InterlockedAdd(args[ground ? 25 : 24], 1u);
}

[shader("compute")]
[numthreads(1, 1, 1)]
void world_reset_main() {
    for (uint i = 0u; i < 32u; ++i) args[i] = 0u;
    args[1] = 1u; args[2] = 1u; args[3] = wp.limits.x;
    args[4] = 6u; args[8] = 6u;
    for (uint c = 0u; c < 3u; ++c) { args[12u + c * 4u] = 372u; args[15u + c * 4u] = c * wp.limits.w; }
    args[27] = 372u; args[30] = 3u * wp.limits.w;
    args[40] = 6u; args[41] = 0u; args[42] = 0u; args[43] = wp.limits.z;
}
[shader("compute")]
[numthreads(64, 1, 1)]
void world_expand_main(uint3 gid : SV_GroupID, uint3 gtid : SV_GroupThreadID) {
    WorldChunk c = chunks[gid.x];
    WorldBatch b = batches[c.batch];
    uint i = c.offset + gtid.x;
    if (i >= b.count) return;
    if (b.kind == 0u) expand_prop(b, i); else expand_foliage(b, i);
}
[shader("compute")]
[numthreads(1, 1, 1)]
void world_args_main() {
    args[0] = min(args[3], wp.limits.y);
    args[5] = min(args[5], wp.limits.z);
    args[9] = min(args[9], wp.limits.z);
    args[41] = min(args[41], kMirrorCards);
    // What the fields hold at the camera, for Sage2FieldStats.
    float4 air = field_air(fields, field_air_map, field_air_sampler, fields.eye.xyz);
    float4 marks = field_marks(fields, field_marks_map, field_marks_sampler, fields.eye.xz);
    for (uint i = 0u; i < 4u; ++i) { args[32u + i] = asuint(air[i]); args[36u + i] = asuint(marks[i]); }
}

[shader("compute")]
[numthreads(64, 1, 1)]
void world_shadow_cull_main(uint3 gid : SV_GroupID, uint3 gtid : SV_GroupThreadID) {
    GpuVisInstance inst = instances[gid.x];
    if (inst.mat_extra.y < 0.5) return;
    uint cas = push.cascade;
    float inv_r = length(wp.csm_vp_r[cas][0].xyz); // 1 / cascade radius
    float bound = asfloat(inst.radius_bits);
    if (cas > 0u && inst.mat_extra.z >= 16.0) return;
    if (bound > 0.0) {
        float4 q = mul_cascade(cas, float4(inst.model_r0.w, inst.model_r1.w, inst.model_r2.w, 1.0));
        if (any(abs(q.xy) > 1.0 + bound * inv_r)) return;
        float px = bound * inv_r * 1536.0;
        if (px < 1.5) return;
        float fine = cas == 0u ? 26.0 : 120.0; // far cascades are only seen from 20 m and beyond
        uint mesh = inst.mat_extra.y > 1.5 ? uint(inst.mat_extra.y - 1.5) : kMeshCount;
        bool cobbles = mesh >= kMeshCobbles && mesh < kMeshCobbles + 2u;
        if (cobbles && cas > 0u) return;
        bool rubble = cobbles || mesh >= kMeshRubble && mesh < kMeshRubble + 2u; // rough blocks: the joints between them cast nothing worth drawing
        if (mesh < kMeshCount && (px < fine || rubble)) {
            WorldMesh m = meshes[(px < fine * (cas == 2u ? 0.75 : 0.34) || (rubble && cas > 0u) ? 2u : 1u) * kMeshCount + mesh];
            inst.cluster_first = m.cluster_first; inst.cluster_count = m.cluster_count;
        }
    }
    float error = 2.0 / (inv_r * 1536.0);
    for (uint ci = gtid.x; ci < inst.cluster_count; ci += 64u) {
        uint id = inst.cluster_first + ci;
        GpuClusterDesc c = clusters[id];
        float3 cc = transform_point(inst, c.sphere.xyz);
        float cr = c.sphere.w * inst.max_scale;
        // Error is compared with the shadow texel, not the screen: finer casters cannot be resolved.
        if (c.parent_error * inst.max_scale <= error || c.cluster_error * inst.max_scale > error) continue;
        float4 q = mul_cascade(cas, float4(cc, 1.0));
        if (any(abs(q.xy) > 1.0 + cr * inv_r) || q.z < -0.02) continue;
        uint slot_page = page_table[c.page_id];
        if (slot_page == 0xFFFFFFFFu) continue;
        uint slot; InterlockedAdd(args[13u + cas * 4u], 1u, slot);
        if (slot >= wp.limits.w) { InterlockedAdd(args[13u + cas * 4u], 0xFFFFFFFFu); continue; }
        GpuVisibleCluster v; v.instance_id = gid.x; v.cluster_id = id; v.physical_slot = slot_page; v.flags = 0u;
        shadow_visible[cas * wp.limits.w + slot] = v;
    }
}
// The clusters of the mirrored view: as cull_pass1_main in visbuf_cull.slang, with coarser meshes for its smaller picture.
float mirror_error(float error, float3 c, float r) { return error * ubo.cam_pos_fov.w * ubo.screen_params.y * 0.5 / max(length(c - ubo.cam_pos_fov.xyz) - r, 0.15); }
[shader("compute")]
[numthreads(64, 1, 1)]
void world_mirror_cull_main(uint3 gid : SV_GroupID, uint3 gtid : SV_GroupThreadID) {
    GpuVisInstance inst = instances[gid.x];
    float bound = asfloat(inst.radius_bits);
    float3 at = float3(inst.model_r0.w, inst.model_r1.w, inst.model_r2.w);
    if (inst.mat_extra.z >= 16.0 && inst.mat_extra.y < 0.5) { // ground cover; pondweed lies under the water
        if (inst.mat_extra.z > 24.5 || length(at - ubo.cam_pos_fov.xyz) > kMirrorGrass) return;
    } else if (inst.mat_extra.z >= 16.0) {
        uint species = uint(inst.mat_extra.z) - 16u;
        float scale = inst.base_color.b;
        if (mirror_card(wp.card_extent[species].x * scale, length(at - ubo.cam_pos_fov.xyz))) return;
    }
    if (bound > 0.0 && (!in_mirror(at, bound) || mirror_error(bound, mirrored(at, wp.mirror.x), bound) < 5.0)) return; // nothing narrower than five of its pixels: a far town is thousands of pieces
    if (inst.mat_extra.z == 8.0) inst.cluster_count = uint(inst.base_color.r); // which tiles of the ground this view draws is for build_instances() to say
    for (uint ci = gtid.x; ci < inst.cluster_count; ci += 64u) {
        uint id = inst.cluster_first + ci;
        GpuClusterDesc c = clusters[id];
        float3 cc = transform_point(inst, c.sphere.xyz);
        float cr = c.sphere.w * inst.max_scale;
        if (!in_mirror(cc, cr)) continue;
        if (c.parent_error < 1e20 && mirror_error(c.parent_error * inst.max_scale, mirrored(transform_point(inst, c.parent_sphere.xyz), wp.mirror.x), c.parent_sphere.w * inst.max_scale) <= wp.mirror.z) continue;
        if (mirror_error(c.cluster_error * inst.max_scale, mirrored(cc, wp.mirror.x), cr) > wp.mirror.z) continue;
        uint slot_page = page_table[c.page_id];
        if (slot_page == 0xFFFFFFFFu) continue;
        uint slot; InterlockedAdd(args[28], 1u, slot);
        if (slot >= wp.limits.w) { InterlockedAdd(args[28], 0xFFFFFFFFu); continue; }
        GpuVisibleCluster v; v.instance_id = gid.x; v.cluster_id = id; v.physical_slot = slot_page; v.flags = 0u;
        shadow_visible[3u * wp.limits.w + slot] = v;
    }
}
#else
[[vk::binding(7, 0)]] StructuredBuffer<GpuVisInstance> instances;
[[vk::binding(9, 0)]] StructuredBuffer<WorldCard> cards;
[[vk::binding(10, 0)]] StructuredBuffer<WorldCard> shadow_cards;
[[vk::binding(11, 0)]] StructuredBuffer<GpuClusterDesc> clusters;
[[vk::binding(13, 0)]] StructuredBuffer<uint> pool;
[[vk::binding(14, 0)]] StructuredBuffer<GpuVisibleCluster> shadow_visible;
[[vk::binding(15, 0)]] StructuredBuffer<uint> card_atlas;
[[vk::binding(21, 0)]] StructuredBuffer<ClothRecord> cloths; // M9 cloth
[[vk::binding(22, 0)]] StructuredBuffer<ClothShown> cloth_shown;

struct ShadowOut { float4 pos : SV_Position; };
[shader("vertex")]
ShadowOut world_shadow_vertex(uint vid : SV_VertexID, uint iid : SV_VulkanInstanceID) {
    ShadowOut o; o.pos = float4(2.0, 2.0, 0.0, 1.0);
    GpuVisibleCluster vc = shadow_visible[iid];
    GpuClusterDesc c = clusters[vc.cluster_id];
    uint tri = vid / 3u;
    if (tri >= ((c.counts_and_lod >> 8) & 255u)) return o;
    uint base = vc.physical_slot * 16384u;
    uint v = (pool[base + c.tri_word_off + tri] >> ((vid - tri * 3u) * 8u)) & 255u;
    uint a = base + c.vertex_word_off + v * 8u;
    float3 p = transform_point(instances[vc.instance_id], float3(asfloat(pool[a]), asfloat(pool[a + 1u]), asfloat(pool[a + 2u])));
    o.pos = mul_cascade(push.cascade, float4(p, 1.0));
    o.pos.z = min(o.pos.z, 1.0); // pancake casters in front of the light's near plane
    return o;
}

struct CardOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation uint view_base : TEXCOORD1;
    nointerpolation uint id : TEXCOORD2;
    nointerpolation float px : TEXCOORD3;
};
struct ShadowCardOut { // no id: a vertex output the fragment stage never reads is a validation warning
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation uint view_base : TEXCOORD1;
    nointerpolation float px : TEXCOORD2;
};
static const float2 kCorner[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };

CardOut card_vertex(WorldCard c, uint vid, uint id, float3 to_eye, out float3 world) {
    uint species = c.species_tint & 255u;
    float3 right, up, facing; uint row;
    card_basis(to_eye, right, up, facing, row);
    float2 k = kCorner[vid];
    float h = wp.card_extent[species].x * c.pos_scale.w;
    world = c.pos_scale.xyz + float3(0.0, wp.card_extent[species].y * c.pos_scale.w, 0.0) + (right * k.x + up * k.y) * h;
    float rise = world.y - c.pos_scale.y; // below the foot too, as the mesh and the G-buffer do
    world.xz += float2(c.lean_x, c.lean_z) * rise;
    CardOut o;
    o.uv = float2(k.x * 0.5 + 0.5, 0.5 - k.y * 0.5);
    o.view_base = card_view_base(species, c.yaw, facing, row);
    o.id = id; o.px = h;
    return o;
}
[shader("vertex")]
CardOut world_card_vertex(uint vid : SV_VertexID, uint iid : SV_VulkanInstanceID) {
    WorldCard c = cards[iid];
    uint species = c.species_tint & 255u;
    float3 to_eye = ubo.cam_pos_fov.xyz - (c.pos_scale.xyz + float3(0.0, wp.card_extent[species].y * c.pos_scale.w, 0.0));
    float3 world;
    CardOut o = card_vertex(c, vid, 0x40000000u | iid, to_eye, world);
    o.pos = mul_rows(ubo.vp_r, float4(world, 1.0));
    o.px = o.px * ubo.cam_pos_fov.w * ubo.screen_params.y / max(length(to_eye), 1.0);
    return o;
}
[shader("fragment")]
float4 world_card_fragment(CardOut i) : SV_Target0 {
    uint t = card_atlas[card_texel_index(i.view_base, i.uv, i.px)];
    if ((t >> 24) < 96u) discard;
    uint v = i.id;
    return float4(float(v & 255u), float((v >> 8) & 255u), float((v >> 16) & 255u), float((v >> 24) & 255u)) * (1.0 / 255.0);
}
[shader("vertex")]
ShadowCardOut world_card_shadow_vertex(uint vid : SV_VertexID, uint iid : SV_VulkanInstanceID) {
    float3 world;
    CardOut c = card_vertex(shadow_cards[iid], vid, 0u, wp.sun_dir.xyz, world);
    // The card runs through the middle of the crown. Tilt it away from the sun, or it would shade the far half of its
    // own tree along a straight line. The foot stays where it is, so trunks and their shadows still meet.
    WorldCard tree = shadow_cards[iid];
    world -= wp.sun_dir.xyz * min(max(world.y - tree.pos_scale.y, 0.0), wp.card_extent[tree.species_tint & 255u].x * tree.pos_scale.w) * 0.6;
    ShadowCardOut o; o.uv = c.uv; o.view_base = c.view_base;
    o.pos = mul_cascade(push.cascade, float4(world, 1.0));
    if (push.cascade == 0u && (shadow_cards[iid].species_tint & 0x10000u) != 0u) o.pos = float4(2.0, 2.0, 0.0, 1.0);
    o.pos.z = min(o.pos.z, 1.0);
    o.px = c.px * length(wp.csm_vp_r[push.cascade][0].xyz) * 1536.0;
    return o;
}
[shader("fragment")]
void world_card_shadow_fragment(ShadowCardOut i) {
    uint t = card_atlas[card_texel_index(i.view_base, i.uv, i.px)];
    if ((t >> 24) < 96u) discard;
}

// ---- M9 cloth: one instance per slot, and the number of its triangles from the CPU. Both sides are drawn.
float3 cloth_point(uint slot, uint vid) {
    uint i = cloth_corner(cloths[slot].info.z, vid / 3u, vid % 3u);
    return i == 0xffffffffu ? float3(0.0, 0.0, 0.0) : cloth_shown[slot * kClothNodes + i].at + cloths[slot].place.xyz;
}
struct ClothOut { float4 pos : SV_Position; nointerpolation uint id : TEXCOORD0; };
[shader("vertex")]
ClothOut world_cloth_vertex(uint vid : SV_VertexID, uint slot : SV_VulkanInstanceID) {
    ClothOut o;
    o.pos = mul_rows(ubo.vp_r, float4(cloth_point(slot, vid), 1.0));
    o.id = kClothBit | (slot << 10) | (vid / 3u);
    return o;
}
[shader("fragment")]
float4 world_cloth_fragment(ClothOut i) : SV_Target0 {
    uint v = i.id;
    return float4(float(v & 255u), float((v >> 8) & 255u), float((v >> 16) & 255u), float((v >> 24) & 255u)) * (1.0 / 255.0);
}
[shader("vertex")]
ShadowOut world_cloth_shadow_vertex(uint vid : SV_VertexID, uint slot : SV_VulkanInstanceID) {
    ShadowOut o; o.pos = mul_cascade(push.cascade, float4(cloth_point(slot, vid), 1.0));
    o.pos.z = min(o.pos.z, 1.0);
    return o;
}

// ---- M9 calm water: the world turned over at its level, as colours, normals and depth. world_mirror.slang lights it.
float4 mirror_place(float3 p) {
    float4 h = mul_rows(ubo.vp_r, float4(mirrored(p, wp.mirror.x), 1.0));
    h.xy *= kMirrorGuard;
    return h;
}
struct MirrorOut {
    float4 pos : SV_Position;
    [[vk::location(0)]] float3 color : COLOR0; // square root of the albedo
    [[vk::location(1)]] float3 normal : NORMAL0;
    [[vk::location(2)]] float height : TEXCOORD0;
    [[vk::location(3)]] nointerpolation float2 kind : TEXCOORD1; // kMirror..., glow
};
struct MirrorTexel { float4 color : SV_Target0; float4 normal : SV_Target1; };
float3 towards_mirror(float3 n, float3 p) { return dot(n, mirrored(ubo.cam_pos_fov.xyz, wp.mirror.x) - p) < 0.0 ? -n : n; }
[shader("vertex")]
MirrorOut world_mirror_vertex(uint vid : SV_VertexID, uint iid : SV_VulkanInstanceID) {
    MirrorOut o; o.pos = float4(2.0, 2.0, 0.0, 1.0); o.color = 0.0; o.normal = float3(0.0, 1.0, 0.0); o.height = 0.0; o.kind = 0.0;
    GpuVisibleCluster vc = shadow_visible[iid];
    GpuClusterDesc c = clusters[vc.cluster_id];
    uint tri = vid / 3u;
    if (tri >= ((c.counts_and_lod >> 8) & 255u)) return o;
    uint base = vc.physical_slot * 16384u;
    uint v = (pool[base + c.tri_word_off + tri] >> ((vid - tri * 3u) * 8u)) & 255u;
    uint a = base + c.vertex_word_off + v * 8u;
    GpuVisInstance inst = instances[vc.instance_id];
    float3 p = transform_point(inst, float3(asfloat(pool[a]), asfloat(pool[a + 1u]), asfloat(pool[a + 2u])));
    float3 ln = float3(asfloat(pool[a + 4u]), asfloat(pool[a + 5u]), asfloat(pool[a + 6u]));
    float2 uv = float2(asfloat(pool[a + 3u]), asfloat(pool[a + 7u]));
    float3 n = normalize(float3(dot(inst.model_r0.xyz, ln), dot(inst.model_r1.xyz, ln), dot(inst.model_r2.xyz, ln)));
    uint style = uint(inst.mat_extra.z);
    float3 albedo = inst.base_color.rgb;
    o.kind = float2(kMirrorPlain, 0.0);
    if (style == 8u) o.kind.x = inst.mat_extra.w > 0.5 ? kMirrorIsland : kMirrorGround;
    else if (style == 9u) { albedo *= 0.92; o.kind.x = kMirrorRock; }
    else if (style == 10u) {
        uint id = min(uint(uv.x + 0.5), 33u), mesh = uint(inst.mat_extra.y + 0.5) - 2u;
        if (id != 0u) albedo = kSculptedColor[id].rgb;
        if (id == 29u) o.kind.y = 12.0 / kMirrorGlow;
        else if (id == 4u && (mesh == kMeshLantern || mesh == kMeshJoyato)) o.kind.y = 16.0 / kMirrorGlow;
    } else if (style >= 16u) {
        bool bark = uv.y < 0.0;
        albedo = foliage_albedo(style - 16u, inst.base_color.r, uv.x, saturate(uv.y), bark, n.y, inst.base_color.g);
        if (!bark) o.kind.x = kMirrorLeaf;
        n = towards_mirror(n, p);
    }
    o.color = sqrt(saturate(albedo)); o.normal = n; o.height = p.y;
    o.pos = mirror_place(p);
    return o;
}
[shader("vertex")]
MirrorOut world_mirror_cloth_vertex(uint vid : SV_VertexID, uint slot : SV_VulkanInstanceID) {
    uint i = cloth_corner(cloths[slot].info.z, vid / 3u, vid % 3u);
    float3 p = cloth_point(slot, vid);
    MirrorOut o; o.pos = mirror_place(p); o.height = p.y; o.kind = float2(kMirrorPlain, 0.0);
    o.color = sqrt(saturate(cloths[slot].color.rgb));
    o.normal = i == 0xffffffffu ? float3(0.0, 1.0, 0.0) : towards_mirror(unpack_unit(cloth_shown[slot * kClothNodes + i].normal), p);
    return o;
}
[shader("fragment")]
MirrorTexel world_mirror_fragment(MirrorOut i) {
    if (i.height < wp.mirror.x - kMirrorClip) discard;
    MirrorTexel t; t.color = float4(i.color, i.kind.x); t.normal = float4(normalize(i.normal) * 0.5 + 0.5, i.kind.y);
    return t;
}
struct MirrorCardOut {
    float4 pos : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float height : TEXCOORD1;
    [[vk::location(2)]] nointerpolation uint view_base : TEXCOORD2;
    [[vk::location(3)]] nointerpolation uint id : TEXCOORD3;
    [[vk::location(4)]] nointerpolation float px : TEXCOORD4;
};
[shader("vertex")]
MirrorCardOut world_mirror_card_vertex(uint vid : SV_VertexID, uint iid : SV_VulkanInstanceID) {
    WorldCard c = cards[iid];
    float3 to_eye = mirrored(ubo.cam_pos_fov.xyz, wp.mirror.x) - (c.pos_scale.xyz + float3(0.0, wp.card_extent[c.species_tint & 255u].y * c.pos_scale.w, 0.0));
    float3 world;
    CardOut k = card_vertex(c, vid, iid, to_eye, world);
    MirrorCardOut o; o.uv = k.uv; o.view_base = k.view_base; o.id = iid; o.height = world.y; o.pos = mirror_place(world);
    o.px = k.px * ubo.cam_pos_fov.w * ubo.screen_params.y * 0.5 / max(length(to_eye), 1.0); // of the smaller picture
    return o;
}
[shader("fragment")]
MirrorTexel world_mirror_card_fragment(MirrorCardOut i) {
    if (i.height < wp.mirror.x - kMirrorClip) discard;
    uint t = card_atlas[card_texel_index(i.view_base, i.uv, i.px)];
    if ((t >> 24) < 96u) discard;
    WorldCard c = cards[i.id];
    float3 on = oct_unpack8(t & 0xFFFFu);
    float cy = cos(c.yaw), sy = sin(c.yaw);
    float3 n = normalize(float3(cy * on.x + sy * on.z, on.y, -sy * on.x + cy * on.z));
    bool bark = (t & 0x800000u) != 0u;
    float3 albedo = foliage_albedo(c.species_tint & 255u, float((c.species_tint >> 8) & 255u) * (1.0 / 255.0), float((t >> 16) & 127u) * (1.0 / 127.0), 0.7, bark, n.y, float(c.species_tint >> 24) * (1.0 / 255.0));
    MirrorTexel o; o.color = float4(sqrt(saturate(albedo)), bark ? kMirrorPlain : kMirrorLeaf); o.normal = float4(n * 0.5 + 0.5, 0.0);
    return o;
}
#endif
