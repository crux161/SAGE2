// SPDX-License-Identifier: Apache-2.0
// M9 water, middle field: 128 x 128 m of water around the player in cells of half a metre, moved by the shallow-water
// equations over the ground as it is now. Rivers run through it, bodies push it, and it finds its way over dug ground.
//   near_prepare  carries last frame's water along with the grid, reads the ground, adds what bodies and impulses do
//   near_push     one step: slope, friction and the water's own momentum change the speed
//   near_flow     the same step: water moves from cell to cell
//   near_show     foam, and the surface as it is drawn
//   near_slopes   the slope of that surface
// The scheme is the staggered one of Stelling and Duinmeijer (2003): depths in the middle of the cells, speeds on their lower
// faces. What leaves one cell enters the next, so no water is lost; still water stays still over any ground; and a cell
// cannot run below empty. All of it is cosmetic. Where the sea is deep enough for its own waves (world_ocean.slang) the grid holds
// only what differs from them. NEAR_FIXTURE replaces the world by simple shapes for tests/near_water_vk_test.cpp.
#include "world_near.slangh"

[[vk::binding(0, 0)]] ConstantBuffer<NearUniforms> grid;
[[vk::binding(1, 0)]] RWStructuredBuffer<float4> kept;  // depth, speed on the lower faces, foam; below zero where it is dry: how wet the ground still is
[[vk::binding(2, 0)]] RWStructuredBuffer<float4> now;
[[vk::binding(3, 0)]] RWStructuredBuffer<float4> next;
[[vk::binding(4, 0)]] RWStructuredBuffer<NearCell> cells;
[[vk::binding(5, 0)]] RWStructuredBuffer<NearShown> shown;
[[vk::binding(6, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> pictures; // speed, foam, wet ground; slope
[[vk::binding(9, 0)]] RWStructuredBuffer<int> back; // what the near field's parcels brought back in the last frame, see world_spray.slang

static const float kG = 9.81, kFilm = 0.001, kDeep = 4.0; // waves are no faster than in 4 m of water, which keeps a step stable
static const float kRiverEase = 0.25; // 1/s
static const float kSettle = 14.0;    // seconds in which two thirds of the mud sink back

#ifdef NEAR_FIXTURE
[[vk::binding(7, 0)]] StructuredBuffer<RiverNode> river_nodes;
[[vk::binding(8, 0)]] StructuredBuffer<uint> river_table;
#define near_ubo grid
#define NEAR_RIVERS
#include "world_near.slangh"
// Test grounds: 0 = flat, 1 = hills in a walled basin, 2 = a channel falling along x, 3 = a beach along x.
float near_ground(float2 p) {
    int kind = int(grid.fixture.x);
    if (kind == 1) {
        float2 e = abs(p) - 50.0;
        return 0.8 * sin(p.x * 0.21) * cos(p.y * 0.17) + 0.4 * sin(p.x * 0.9 + p.y * 0.7) + max(max(e.x, e.y), 0.0) * 4.0;
    }
    if (kind == 2) return -p.x * grid.fixture.y + min(pow(p.y / 9.0, 2.0) * 1.4, 1.4 + abs(p.y) * 0.05);
    if (kind == 3) return p.x * 0.1;
    return 0.0;
}
struct SeaHere { float waves, wave; float2 heading; };
SeaHere sea_here(float2 p) { SeaHere s; s.waves = 0.0; s.wave = 0.0; s.heading = 0.0; return s; }
#else
#define SAGE2_WORLD_SET
#include "world_common.slangh"
float near_ground(float2 p) { float h; return surf_height(p, 0u, h) ? h : 0.0; }
struct SeaHere { float waves, wave; float2 heading; };
SeaHere sea_here(float2 p) {
    SeaHere s; s.waves = 0.0; s.wave = 0.0; s.heading = 0.0;
    if (sea.shore_size.w == 0u) return s;
    SeaLocal l = sea_local(p);
    s.waves = max(sea_smooth((-l.ground - grid.sea.y) / (grid.sea.z - grid.sea.y)), 1.0 - near_share(p));
    s.wave = sea_height(p, l, 0.5);
    float way = length(l.climb);
    if (way > 1e-6) s.heading = l.climb / -way;
    return s;
}
#endif

int at(int2 c) { return c.y * kNearSide + c.x; }
bool inside(int2 c) { return all(c >= 0) && all(c < kNearSide); }
int2 near_edge(int2 c) { return clamp(c, 0, kNearSide - 1); }
float bell(float r2) { float k = saturate(1.0 - r2); return k * k; }
float2 place(int2 c) { return grid.corner.xy + (float2(c) + 0.5) * grid.corner.z; }

[shader("compute")]
[numthreads(8, 8, 1)]
void near_prepare_main(uint3 id : SV_DispatchThreadID) {
    int2 c = int2(id.xy);
    float2 p = place(c);
    float size = grid.corner.z, dt = grid.step.y;
    NearCell cell;
    cell.ground = near_ground(p); cell.pad = 0u; cell.mud = 0.0;
    RiverHere river = river_at(p);
    float level = grid.sea.w > 0.0 ? grid.sea.x : -1e6;
    if (river.water) level = max(level, river.level);
    cell.calm = max(level - cell.ground, 0.0);
    cell.calm_flow = river.water ? river_speed(river, cell.calm) : float2(0.0, 0.0);
    // Calm water comes in and goes out at the sides of the grid, and where a river begins or ends.
    float2 g = min(float2(c), float(kNearSide - 1) - float2(c));
    float side = saturate(1.0 - min(g.x, g.y) / 10.0);
    cell.hold = max(side * side, river.water && cell.calm > 0.0 ? river.spring * 0.5 : 0.0) * 0.25;
    SeaHere sea_ = sea_here(p);
    cell.waves = river.water ? sea_.waves * saturate(1.0 - (river.level - grid.sea.x) * 4.0) : sea_.waves;
    cell.wave = sea_.wave; cell.heading = sea_.heading;

    int2 old = c + grid.shift.xy;
    float4 s = float4(cell.calm, cell.calm_flow, 0.0);
    if (grid.shift.z != 0 && inside(old)) {
        s = kept[at(old)];
        cell.mud = shown[at(old)].mud * exp(-dt / kSettle);
        int from = at(old) * 4, parcels = back[from];
        if (parcels > 0) { // they bring their momentum along, and foam
            float more = float(parcels) * grid.bed.y;
            s.yz = (s.yz * s.x + float2(back[from + 1], back[from + 2]) * (grid.bed.y / 256.0)) / max(s.x + more, 0.03);
            s.x += more;
            s.w = saturate(max(s.w, 0.0) + float(back[from + 3]) * (0.004 / 16.0));
        }
    }
#ifdef NEAR_FIXTURE
    else if (grid.fixture.z > 0.0) s = float4(p.x < 0.0 ? grid.fixture.z : grid.fixture.w, 0.0, 0.0, 0.0);
#endif

    float surface = cell.ground + s.x;
    cell.solid = 0u;
    for (int b = 0; b < grid.shift.w; ++b) {
        float4 lo = grid.box_min[b], hi = grid.box_max[b];
        if (all(p > lo.xz) && all(p < hi.xz) && lo.y < surface && hi.y > surface) { cell.solid = 1u; break; }
    }
    // What there is to stir up: a lot of a fine bed, little of a bed of cobbles.
    float loose = river.water ? lerp(1.0, 0.12, smoothstep(0.02, 0.12, river_grain(cell.calm, river.slope))) : 0.7;
    // Bodies: the water they take the place of moves with them, and they drag along what is around them.
    uint count = uint(grid.step.z);
    for (uint i = 0u; i < count; ++i) {
        NearPush q = grid.pushes[i];
        float2 d = p - q.at.xz;
        float inv = 1.0 / max(q.at.w * 1.25, 1.2 * size), weak = saturate(q.at.w * 1.25 * inv);
        weak *= weak;
        if (q.effect.x == 0.0) {
            float2 before = p - q.was.xz;
            float here = bell(dot(d, d) * inv * inv), there = bell(dot(before, before) * inv * inv);
            if (here + there <= 0.0) continue;
            if (s.x > 0.02) {
                s.x = max(s.x + (here * q.velocity.w - there * q.was.w) * weak, s.x * 0.2);
                float2 left = float2(d.x - 0.5 * size, d.y), low = float2(d.x, d.y - 0.5 * size);
                float grip = weak * saturate(q.velocity.w / max(s.x, 0.05)) * 0.5;
                float low_ = 1.0 - smoothstep(0.15, 0.60, q.at.y - cell.ground); // it treads on the bed, or runs close over it
                cell.mud += here * weak * low_ * loose * saturate(length(q.velocity.xyz) * 0.6) * dt * 3.0;
                s.y = lerp(s.y, q.velocity.x, bell(dot(left, left) * inv * inv) * grip);
                s.z = lerp(s.z, q.velocity.z, bell(dot(low, low) * inv * inv) * grip);
            }
            continue;
        }
        // Whoever wades is an impulse too: it stirs the bed if it reaches down to it.
        float treads = smoothstep(1.4, 0.7, abs(q.at.y - cell.ground) / q.at.w) * saturate((length(q.velocity.xz) + abs(q.effect.y)) * 0.25);
        if (treads > 0.0) cell.mud += bell(dot(d, d) * inv * inv) * weak * treads * loose * dt * 4.0;
        float up = abs(surface - q.at.y) / q.at.w, r2 = dot(d, d) * inv * inv + up * up, near_ = bell(r2);
        if (near_ <= 0.0) continue;
        s.x += q.effect.w * near_ * weak * dt; // poured
        if (s.x > kFilm) {
            float2 away = d / max(length(d), 1e-3) * q.effect.y;
            float grip = near_ * weak * q.effect.z * 0.35;
            if (any(q.velocity.xz != 0.0)) s.yz = lerp(s.yz, q.velocity.xz, grip);
            s.yz += away * grip * 0.35;
        }
    }
    if (cell.calm <= 0.0 && s.x > 0.0) s.x = max(s.x - grid.step.w, 0.0); // the ground drinks what lies on it
    cell.mud = s.x > kFilm ? saturate(cell.mud) : 0.0;
    now[at(c)] = s;
    cells[at(c)] = cell;
}

// ---- One step ------------------------------------------------------------------------
float upwind_depth(float4 low, float4 high, float ground_low, float ground_high, float speed) { // of the water that crosses a face
    float sill = max(ground_low, ground_high);
    return min(max((speed > 0.0 ? ground_low + low.x : speed < 0.0 ? ground_high + high.x : max(ground_low + low.x, ground_high + high.x)) - sill, 0.0), kDeep);
}
#define FLUX(name, axis, from)                                                                        \
float name(int2 c) {                                                                                  \
    int2 e = axis; c = near_edge(c);                                                                  \
    int2 b = near_edge(c - e);                                                                        \
    float4 h = from[at(c)], l = from[at(b)];                                                          \
    float v = e.x != 0 ? h.y : h.z;                                                                   \
    return v == 0.0 ? 0.0 : upwind_depth(l, h, cells[at(b)].ground, cells[at(c)].ground, v) * v;      \
}
FLUX(flux_x, int2(1, 0), now)
FLUX(flux_z, int2(0, 1), now)
FLUX(moved_x, int2(1, 0), next)
FLUX(moved_z, int2(0, 1), next)

float push_face(int2 c, bool along_x) {
    int2 e = along_x ? int2(1, 0) : int2(0, 1), t = int2(e.y, e.x), b = c - e;
    float4 h = now[at(c)];
    float v = along_x ? h.y : h.z;
    if (!inside(b)) return v;
    NearCell cc = cells[at(c)], cb = cells[at(b)];
    if ((cc.solid | cb.solid) != 0u) return 0.0;
    float4 l = now[at(b)];
    float dt = grid.step.x, size = grid.corner.z, high = cc.ground + h.x, low = cb.ground + l.x, sill = max(cc.ground, cb.ground);
    float wet = max(high, low) - sill;
    if (wet <= kFilm) return 0.0;
    // The water's own momentum, carried along by what flows into this face's half of both cells.
    float in_ = 0.5 * (along_x ? flux_x(b) + flux_x(c) : flux_z(b) + flux_z(c));
    float out_ = 0.5 * (along_x ? flux_x(c) + flux_x(c + e) : flux_z(c) + flux_z(c + e));
    float under = 0.5 * (along_x ? flux_z(b) + flux_z(c) : flux_x(b) + flux_x(c));
    float over = 0.5 * (along_x ? flux_z(b + t) + flux_z(c + t) : flux_x(b + t) + flux_x(c + t));
#define SPEED(k) (along_x ? now[at(near_edge(k))].y : now[at(near_edge(k))].z)
    float carried = max(in_, 0.0) * (v - SPEED(b)) + min(out_, 0.0) * (SPEED(c + e) - v) + max(under, 0.0) * (v - SPEED(c - t)) + min(over, 0.0) * (SPEED(c + t) - v);
    float mean = max(0.5 * (min(h.x, kDeep) + min(l.x, kDeep)), 0.5 * min(wet, kDeep));
    float a = -carried / (mean * size) - kG * (high - low) / size;
    a -= kG * 0.5 * (cc.wave + cb.wave) * (cc.waves - cb.waves) / size; // where the sea hands its waves over
    float speed = v + a * dt;
    int2 n = near_edge(c + t), m = near_edge(b + t);
    float across = 0.25 * (along_x ? h.z + l.z + now[at(n)].z + now[at(m)].z : h.y + l.y + now[at(n)].y + now[at(m)].y);
    speed /= 1.0 + dt * kG * grid.bed.x * grid.bed.x * sqrt(v * v + across * across) / pow(max(wet, 0.005), 4.0 / 3.0);
    float most = 0.24 * size / dt; // so that four faces cannot empty a cell
    return clamp(speed, -most, most);
}
[shader("compute")]
[numthreads(8, 8, 1)]
void near_push_main(uint3 id : SV_DispatchThreadID) {
    int2 c = int2(id.xy);
    float4 s = now[at(c)];
    next[at(c)] = float4(s.x, push_face(c, true), push_face(c, false), s.w);
}
[shader("compute")]
[numthreads(8, 8, 1)]
void near_flow_main(uint3 id : SV_DispatchThreadID) {
    int2 c = int2(id.xy);
    float4 s = next[at(c)];
    NearCell cell = cells[at(c)];
    float dt = grid.step.x, size = grid.corner.z;
    // Nothing crosses the outer sides: there calm water is put back anyway.
    float w = c.x > 0 ? moved_x(c) : 0.0, e = c.x + 1 < kNearSide ? moved_x(c + int2(1, 0)) : 0.0;
    float n = c.y > 0 ? moved_z(c) : 0.0, f = c.y + 1 < kNearSide ? moved_z(c + int2(0, 1)) : 0.0;
    s.x += (w - e + n - f) * dt / size;
    if (cell.waves > 0.0 || cell.wave != 0.0) {
        // Where the sea's waves end, the grid takes over the water that they carry.
        float2 fade = float2(cells[at(near_edge(c + int2(1, 0)))].waves - cells[at(near_edge(c - int2(1, 0)))].waves,
                             cells[at(near_edge(c + int2(0, 1)))].waves - cells[at(near_edge(c - int2(0, 1)))].waves) * (0.5 / size);
        float deep = clamp(cell.calm, 0.0, kDeep);
        s.x -= dt * deep * dot(cell.heading, fade) * cell.wave * sqrt(kG / max(deep, 0.2));
        s.x += (cell.calm - s.x) * min(cell.waves * dt * 0.35, 1.0);
        s.yz *= 1.0 - min(cell.waves * dt * 0.15, 1.0);
    }
    // A river piles up in front of what stands in it, but not for long: bodies float at the calm level, and the picture must not leave them behind.
    if (cell.calm > 0.0 && any(cell.calm_flow != 0.0)) s.x += (cell.calm - s.x) * min(kRiverEase * dt, 1.0);
    s.xyz = lerp(s.xyz, float3(cell.calm, cell.calm_flow), cell.hold);
    s.x = max(s.x, 0.0);
    now[at(c)] = s;
}

// ---- What is seen --------------------------------------------------------------------
float foam_at(float2 g) { // in cells
    g = clamp(g - 0.5, 0.0, float(kNearSide) - 1.001);
    int2 b = int2(g); float2 f = g - float2(b);
    float4 v = max(float4(now[at(b)].w, now[at(b + int2(1, 0))].w, now[at(b + int2(0, 1))].w, now[at(b + int2(1, 1))].w), 0.0);
    return lerp(lerp(v.x, v.y, f.x), lerp(v.z, v.w, f.x), f.y);
}
float mud_at(float2 g) { // in cells
    g = clamp(g - 0.5, 0.0, float(kNearSide) - 1.001);
    int2 b = int2(g); float2 f = g - float2(b);
    return lerp(lerp(cells[at(b)].mud, cells[at(b + int2(1, 0))].mud, f.x), lerp(cells[at(b + int2(0, 1))].mud, cells[at(b + int2(1, 1))].mud, f.x), f.y);
}
[shader("compute")]
[numthreads(8, 8, 1)]
void near_show_main(uint3 id : SV_DispatchThreadID) {
    int2 c = int2(id.xy);
    float4 s = now[at(c)];
    NearCell cell = cells[at(c)];
    float dt = grid.step.y, size = grid.corner.z;
    float4 e = now[at(near_edge(c + int2(1, 0)))], n = now[at(near_edge(c + int2(0, 1)))];
    float2 speed = 0.5 * float2(s.y + e.y, s.z + n.z);
    bool wet = s.x > kFilm && cell.solid == 0u;
    NearShown o; o.waves = cell.waves; o.depth = s.x; o.mud = wet ? mud_at(float2(c) + 0.5 - speed * (dt / size)) : 0.0; // the water carries it along
    float mark = s.w;
    if (wet) {
        o.surface = cell.ground + s.x;
        float foam = foam_at(float2(c) + 0.5 - speed * (dt / size)) * exp(-dt * 0.45);
        // White water: where it runs together, stands up steeply or shoots over the bed.
        float meets = max(-((e.y - s.y) + (n.z - s.z)) / size, 0.0);
        float froude = length(speed) / sqrt(kG * max(s.x, 0.05));
        float made = max(meets - 0.35, 0.0) * 1.6 + max(froude - 1.15, 0.0) * 0.17 * saturate(length(speed) - 0.8);
        mark = saturate(foam + made * saturate(s.x * 12.0) * dt * 1.6);
    } else {
        // The surface runs on under the bank, so that the shore lies where the ground comes out of the water.
        float sum = 0.0, count = 0.0;
        for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
            int2 k = near_edge(c + int2(i, j));
            if (now[at(k)].x > kFilm && cells[at(k)].solid == 0u) { sum += cells[at(k)].ground + now[at(k)].x; count += 1.0; }
        }
        if (cell.solid != 0u) o.surface = count > 0.0 ? sum / count : cell.ground + s.x;
        else if (count == 0.0) { // on a steep bank the ground that is drawn may lie a metre and more under the one that is known here
            float rises = abs(cells[at(near_edge(c + int2(1, 0)))].ground - cells[at(near_edge(c - int2(1, 0)))].ground) + abs(cells[at(near_edge(c + int2(0, 1)))].ground - cells[at(near_edge(c - int2(0, 1)))].ground);
            o.surface = cell.ground - 0.5 - 4.0 * saturate(rises / grid.corner.z - 0.7);
        }
        else {
            // A front that stands above dry ground ends part of the way there: further the more water lies around, or its edge would show the cells.
            float over = max(sum / count - cell.ground + 0.01, 0.0);
            o.surface = min(sum / count, cell.ground - 0.01) - over * lerp(1.7, 0.0, min(count / 6.0, 1.0));
        }
        o.depth = 0.0;
        mark = mark > 0.0 ? -1.0 : min(mark * exp(-dt / 25.0), 0.0); // just left dry
    }
    kept[at(c)] = float4(s.xyz, mark);
    shown[at(c)] = o;
    pictures[uint3(id.xy, 0u)] = float4(speed, max(mark, 0.0), wet ? 1.0 : -mark);
}
[shader("compute")]
[numthreads(8, 8, 1)]
void near_slopes_main(uint3 id : SV_DispatchThreadID) {
    int2 c = int2(id.xy), l = near_edge(c - int2(1, 0)), r = near_edge(c + int2(1, 0)), d = near_edge(c - int2(0, 1)), u = near_edge(c + int2(0, 1));
    NearShown m = shown[at(c)], a = shown[at(l)], b = shown[at(r)], f = shown[at(d)], g = shown[at(u)];
    // Only between places with water: the ground beside it says nothing about its slope.
    float2 slope = float2((b.depth > 0.0 ? b.surface : m.surface) - (a.depth > 0.0 ? a.surface : m.surface), (g.depth > 0.0 ? g.surface : m.surface) - (f.depth > 0.0 ? f.surface : m.surface)) * (0.5 / grid.corner.z);
    pictures[uint3(id.xy, 1u)] = float4(m.depth > 0.0 ? clamp(slope, -2.0, 2.0) : float2(0.0, 0.0), m.mud, 0.0);
}
