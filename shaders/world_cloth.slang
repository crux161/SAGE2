// SPDX-License-Identifier: Apache-2.0
// M9 cloth: banners, curtains and ropes in the wind of the field bus.
//   cloth_begin    once a frame: remembers what the last frame showed, moves with its place, asks the wind
//   cloth_step     1/960 s: constraints, bodies, forces
//   cloth_finish   once a frame: positions and normals for drawing; a rope gets its round shape here
// The solver is XPBD in its small-step form (Macklin et al. 2019): many steps with one round of constraints each. Every node
// gathers the corrections of its neighbours from the last step's predictions (Jacobi), so a step is one dispatch, the order
// of nodes does not matter, and no thread waits for another. Corrections are scaled by kStretch and kShear; the scheme is stable
// while the largest eigenvalue of that sum stays below 4/3, here 4 * 0.28 + shear. What little it still gives under its
// own weight is cut off by a longest distance to the point that holds it (Kim et al. 2012).
// Positions count from a point close to each cloth, in world directions. Cosmetic: nothing reads it back.
#include "world_cloth.slangh"
#include "world_fields.slangh"

static const uint kClothBodies = 24u;
static const float kStretch = 0.28, kSquash = 0.10, kShear = 0.05, kRope = 0.60; // shares of a correction that are made in one step
static const float kG = 9.81, kFastest = 30.0, kSlack = 1.01, kPi = 3.14159265359;

struct ClothNode { float3 place; float reach; uint tether, pad0, pad1, pad2; }; // from its holder; longest distance to that node, 0 = held itself, below 0 = free
struct ClothBody { float4 a, b, a_was, b_was; }; // a capsule from the render origin; w = radius of a, friction of b
struct ClothUniforms { // engine/src/render/cloth.hpp
    float4 step;      // seconds of a step, seconds not yet simulated, time (s), damping (1/s)
    uint4  info;      // steps, cloths that move, bodies
    float4 fixture;   // tests: wind
    ClothBody bodies[kClothBodies];
    uint4  active[kClothSlots / 4u]; // slots: those that move first
};
[[vk::binding(0, 0)]] ConstantBuffer<ClothUniforms> u;
[[vk::binding(1, 0)]] StructuredBuffer<ClothRecord> cloths;
[[vk::binding(2, 0)]] StructuredBuffer<ClothNode> nodes;
[[vk::binding(3, 0)]] RWStructuredBuffer<float4> spots;   // xyz = where a node is
[[vk::binding(4, 0)]] RWStructuredBuffer<float4> guesses; // where it will be after the next step; w = 1: held. Two sides
[[vk::binding(5, 0)]] RWStructuredBuffer<float4> winds;   // m/s
[[vk::binding(6, 0)]] RWStructuredBuffer<ClothShown> shown;
#ifndef CLOTH_FIXTURE
[[vk::binding(7, 0)]] ConstantBuffer<FieldUniforms> fields;
[[vk::binding(8, 0)]] Texture3D<float4> field_air_map;
[[vk::binding(9, 0)]] SamplerState field_air_sampler;
#endif
struct ClothPush { uint step, side, pad0, pad1; };
[[vk::push_constant]] ConstantBuffer<ClothPush> pass;

static const uint kAll = kClothSlots * kClothNodes;
uint slot_of(uint i) { return u.active[i >> 2][i & 3u]; }
uint2 grid_of(uint g) { return uint2(g & 255u, (g >> 8) & 255u); }
float3 turned(float4 q, float3 v) { float3 t = 2.0 * cross(q.xyz, v); return v + q.w * t + cross(q.xyz, t); }
float3 held_at(ClothRecord c, float3 place, float t) { // t = share of this frame
    return lerp(c.from.xyz, c.to.xyz, t) + turned(normalize(lerp(c.turn_from, c.turn_to, t)), place);
}

float3 air_at(ClothRecord c, float3 p) {
#ifdef CLOTH_FIXTURE
    return u.fixture.xyz;
#else
    float3 w = field_air(fields, field_air_map, field_air_sampler, p).xyz;
    // The clipmap's cells are a metre wide. Smaller eddies travel with the wind; they start the waves that run through cloth.
    float speed = length(w);
    float3 q = p - w * (u.step.z * 0.6);
    return w + (curl3(q * (1.0 / 0.9), 1024, 21u + c.info.w) * 0.7 + curl3(q * (1.0 / 0.35), 1024, 5u + c.info.w) * 0.3) * (c.stuff.w * min(speed, 12.0));
#endif
}

[shader("compute")]
[numthreads(64, 1, 1)]
void cloth_begin_main(uint3 id : SV_DispatchThreadID) {
    uint slot = slot_of(id.y), i = id.x, at = slot * kClothNodes + i;
    ClothRecord c = cloths[slot];
    uint2 g = grid_of(asuint(c.place.w)), drawn = grid_of(c.info.z);
    bool fresh = (c.info.x & 1u) != 0u;
    if (i < g.x * g.y) {
        ClothNode n = nodes[at];
        if (fresh) {
            float3 p = held_at(c, n.place, 0.0);
            float4 guess = float4(p, n.reach == 0.0 ? 1.0 : 0.0);
            spots[at] = float4(p, 0.0); guesses[at] = guess; guesses[at + kAll] = guess;
        } else if (any(c.shift.xyz != 0.0)) {
            spots[at].xyz += c.shift.xyz; guesses[at].xyz += c.shift.xyz; guesses[at + kAll].xyz += c.shift.xyz;
        }
        winds[at] = float4(air_at(c, spots[at].xyz + c.place.xyz), 0.0);
    }
    if (i < drawn.x * drawn.y) shown[at].was = shown[at].at + c.shift.xyz; // cloth_finish repairs it for one that begins anew
}

struct Sum { float3 move; };
// What holds the cloth only pulls it: threads that could also push would stand up on it like posts and carry the rest.
void pull(inout Sum s, float3 p, float4 other, float rest, float along, float against) {
    float3 d = p - other.xyz;
    float l = length(d);
    if (l < 1e-6) return;
    float c = l - rest, share = other.w > 0.0 ? 1.0 : 0.5;
    s.move -= d * ((c > 0.0 ? along : other.w > 0.0 ? 0.0 : against) * share * c / l);
}

[shader("compute")]
[numthreads(64, 1, 1)]
void cloth_step_main(uint3 id : SV_DispatchThreadID) {
    uint slot = slot_of(id.y), i = id.x, base = slot * kClothNodes, at = base + i;
    ClothRecord c = cloths[slot];
    uint2 g = grid_of(asuint(c.place.w));
    if (i >= g.x * g.y) return;
    ClothNode n = nodes[at];
    float h = u.step.x, portion = 1.0 / float(max(u.info.x, 1u)), t = float(pass.step + 1u) * portion;
    uint in_side = base + (pass.side & 1u) * kAll, out_side = base + (~pass.side & 1u) * kAll;
    if (n.reach == 0.0) {
        spots[at].xyz = held_at(c, n.place, t);
        guesses[out_side + i] = float4(held_at(c, n.place, min(t + portion, 1.0)), 1.0);
        return;
    }
    float3 old = spots[at].xyz, p = guesses[in_side + i].xyz, x = p;
    int2 k = int2(int(i % g.x), int(i / g.x)), size = int2(g);
    bool rope = g.x == 1u;
    float dx = c.from.w, dy = c.to.w, slant = sqrt(dx * dx + dy * dy);
    Sum s; s.move = 0.0;
    float along = rope ? kRope : kStretch, against = rope ? kRope : kSquash;
    float3 west = p, east = p, north = p, south = p;
    int w = size.x;
    int me = int(in_side + i);
    if (k.x > 0)          { float4 o = guesses[me - 1]; west = o.xyz;  pull(s, p, o, dx, along, against); }
    if (k.x < size.x - 1) { float4 o = guesses[me + 1]; east = o.xyz;  pull(s, p, o, dx, along, against); }
    if (k.y > 0)          { float4 o = guesses[me - w]; north = o.xyz; pull(s, p, o, dy, along, against); }
    if (k.y < size.y - 1) { float4 o = guesses[me + w]; south = o.xyz; pull(s, p, o, dy, along, against); }
    if (!rope) for (int q = 0; q < 4; ++q) {
        int2 o = k + int2((q & 1) * 2 - 1, (q >> 1) * 2 - 1);
        if (all(o >= 0) && all(o < size)) pull(s, p, guesses[int(in_side) + o.y * w + o.x], slant, kShear, kShear);
    }
    // Bending: two steps along a thread must not come closer than twice its spacing. Cloth has no resistance to being flat.
    float bend = c.stuff.y;
    if (k.x > 1)          pull(s, p, guesses[me - 2], dx * 2.0, 0.0, bend);
    if (k.x < size.x - 2) pull(s, p, guesses[me + 2], dx * 2.0, 0.0, bend);
    if (k.y > 1)          pull(s, p, guesses[me - 2 * w], dy * 2.0, 0.0, bend);
    if (k.y < size.y - 2) pull(s, p, guesses[me + 2 * w], dy * 2.0, 0.0, bend);
    x += s.move;
    if (n.reach > 0.0) {
        float3 hold = guesses[in_side + n.tether].xyz, d = x - hold;
        float l = length(d), most = n.reach * kSlack;
        if (l > most) x = hold + d * (most / l);
    }

    // What it touches. It is pushed out no faster than 4 m/s beyond the body's own speed, and what it slides along holds it
    // back by a share of how hard it was pressed on: cloth that only touches a wall falls freely.
    float skin = max(c.stuff.z, 0.02);
    uint near = c.info.y;
    for (uint b = 0u; b < min(u.info.z, kClothBodies) && near != 0u; ++b) {
        if ((near & (1u << b)) == 0u) continue;
        ClothBody o = u.bodies[b];
        float3 a0 = lerp(o.a_was.xyz, o.a.xyz, t) - c.place.xyz, b0 = lerp(o.b_was.xyz, o.b.xyz, t) - c.place.xyz, axis = b0 - a0;
        float f = saturate(dot(x - a0, axis) / max(dot(axis, axis), 1e-9)), r = o.a.w + skin;
        float3 d = x - (a0 + axis * f);
        float l = length(d);
        if (l >= r) continue;
        float3 out_of = l > 1e-5 ? d / l : float3(0, 1, 0);
        float3 moved = lerp(o.a.xyz - o.a_was.xyz, o.b.xyz - o.b_was.xyz, f) * portion;
        float pressed = min(r - l, 4.0 * h + max(dot(moved, out_of), 0.0));
        x += out_of * pressed;
        float3 slide = x - old - moved; slide -= out_of * dot(slide, out_of);
        x -= slide * min(o.b.w * pressed / max(length(slide), 1e-9), 1.0);
    }
    float into = c.wall.w + skin - dot(x, c.wall.xyz);
    if (into > 0.0) {
        float pressed = min(into, 4.0 * h);
        x += c.wall.xyz * pressed;
        float3 slide = x - old; slide -= c.wall.xyz * dot(slide, c.wall.xyz);
        x -= slide * min(0.4 * pressed / max(length(slide), 1e-9), 1.0);
    }
    into = c.shift.w + skin - x.y;
    if (into > 0.0) {
        float pressed = min(into, 4.0 * h);
        x.y += pressed;
        float2 slide = x.xz - old.xz;
        x.xz -= slide * min(0.5 * pressed / max(length(slide), 1e-9), 1.0);
    }

    float3 v = (x - old) / h;
    float3 air = winds[at].xyz - v;
    float3 a = float3(0.0, -kG, 0.0);
    if (rope) {
        float3 along_it = south - north; along_it /= max(length(along_it), 1e-6);
        air -= along_it * dot(air, along_it);
        float pull_of_air = c.stuff.x * length(air) * h;
        v += air * (pull_of_air / (1.0 + pull_of_air));
    } else {
        float3 normal = cross(east - west, south - north); normal /= max(length(normal), 1e-9);
        float through = dot(air, normal), take = c.stuff.x * abs(through) * h;
        v += normal * (through * take / (1.0 + take)) + (air - normal * through) * min(c.stuff.x * 0.02 * length(air) * h, 0.5); // friction along it is small
    }
    v = (v + a * h) * (1.0 - u.step.w * h);
    float fast = length(v);
    if (fast > kFastest) v *= kFastest / fast;
    spots[at].xyz = x;
    guesses[out_side + i] = float4(x + v * h, 0.0);
}

float3 spot(ClothRecord c, uint base, uint i, float ahead) { // what is not simulated yet is carried on
    float3 p = spots[base + i].xyz;
    return p + (guesses[base + (pass.side & 1u) * kAll + i].xyz - p) * ahead;
}
[shader("compute")]
[numthreads(64, 1, 1)]
void cloth_finish_main(uint3 id : SV_DispatchThreadID) {
    uint slot = slot_of(id.y), i = id.x, base = slot * kClothNodes, at = base + i;
    ClothRecord c = cloths[slot];
    uint2 g = grid_of(asuint(c.place.w)), drawn = grid_of(c.info.z);
    if (i >= drawn.x * drawn.y) return;
    float ahead = id.y < u.info.y ? clamp(u.step.y / u.step.x, 0.0, 1.0) : 0.0;
    uint2 k = uint2(i % drawn.x, i / drawn.x);
    ClothShown o = shown[at];
    float3 n;
    if ((c.info.x & 2u) != 0u) { // a tube around the nodes
        uint before = k.y > 0u ? k.y - 1u : 0u, after = min(k.y + 1u, g.y - 1u);
        float3 along = spot(c, base, after, ahead) - spot(c, base, before, ahead);
        along /= max(length(along), 1e-6);
        float3 side = normalize(abs(along.y) < 0.9 ? cross(along, float3(0, 1, 0)) : cross(along, float3(1, 0, 0))), up = cross(side, along);
        float turn = float(k.x) / float(drawn.x - 1u) * 2.0 * kPi;
        n = side * cos(turn) + up * sin(turn);
        o.at = spot(c, base, k.y, ahead) + n * c.stuff.z;
    } else {
        uint w = g.x;
        float3 e = spot(c, base, k.x < g.x - 1u ? i + 1u : i, ahead) - spot(c, base, k.x > 0u ? i - 1u : i, ahead);
        float3 s = spot(c, base, k.y < g.y - 1u ? i + w : i, ahead) - spot(c, base, k.y > 0u ? i - w : i, ahead);
        n = cross(s, e); float l = length(n); n = l > 1e-9 ? n / l : float3(0, 0, 1);
        o.at = spot(c, base, i, ahead);
    }
    if ((c.info.x & 1u) != 0u) o.was = o.at;
    o.normal = pack_unit(n);
    uint2 uv = uint2(round(float2(k) / float2(max(drawn, uint2(2u)) - 1u) * 65535.0));
    o.uv = uv.x | (uv.y << 16);
    shown[at] = o;
}
