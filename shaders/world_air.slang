// SPDX-License-Identifier: Apache-2.0
// M9 air grid: a small box of moving air around the camera, solved once a frame ahead of the fog.
//   air_move    carries velocity and mist along, adds what impulses do, marks what is solid
//   air_gather  finds how much each cell gains or loses
//   air_solve   half the cells per dispatch: the pressure that would even it out
//   air_settle  applies it; afterwards no air passes through walls or ground, or piles up anywhere
// Velocities sit on the lower faces of the cells (x, y and z each on its own), mist in the middle. All of it is
// cosmetic. AIR_FIXTURE replaces world and wind by simple shapes for tests/air_grid_vk_test.cpp.
#include "world_air.slangh"

struct AirUniforms { // AirUniforms in engine/src/render/air_grid.hpp
    float4 corner;   // lower corner, w = cell size (m)
    int4   shift;    // cells the corner has moved since the last frame, w = 1 if there was one
    float4 step;     // seconds, over-relaxation, sources, boxes
    float4 mist;     // 1 / height, sea level (y), how much there is (0 .. 1)
    float4 fixture;  // tests only: wind, w = floor (y)
    float4 box_min[64];
    float4 box_max[64];
};
struct FieldSource { float4 place, velocity, effect; }; // as in world_fields.slang
struct AirCell {
    float excess;    // air that would pile up in this cell, cell sizes per second
    uint  open;      // one bit for each neighbour that is not solid: -x +x -y +y -z +z
    float kept;      // last frame's pressure, where the next solve starts
    uint  solid;
};

[[vk::binding(0, 0)]] ConstantBuffer<AirUniforms> grid;
[[vk::binding(1, 0)]] SamplerState clamped;
[[vk::binding(2, 0)]] StructuredBuffer<FieldSource> sources;
[[vk::binding(3, 0)]] Texture3D<float4> was;                                      // xyz = velocity on the lower faces, w = mist, both against calm air
[[vk::binding(4, 0)]] [[vk::image_format("rgba16f")]] RWTexture3D<float4> now;    // the same image, one step on
[[vk::binding(5, 0)]] [[vk::image_format("rgba16f")]] RWTexture3D<float4> moved;  // before the pressure
[[vk::binding(6, 0)]] [[vk::image_format("rgba16f")]] RWTexture3D<float4> wind;   // calm air on the faces, w = air that sources add per second
[[vk::binding(7, 0)]] RWStructuredBuffer<AirCell> cells;
[[vk::binding(8, 0)]] RWStructuredBuffer<float> pressure;
struct AirPush { uint odd, pad0, pad1, pad2; };
[[vk::push_constant]] ConstantBuffer<AirPush> pc;

#ifdef AIR_FIXTURE
float3 calm_at(float3 p) { return grid.fixture.xyz; }
float heat_at(float3 p) { return 0.0; }
float ground_at(float3 p) { return grid.fixture.w; }
float mist_thick(float3 p, float per_metre, float sea, float rise) { return exp(-max(p.y - max(grid.fixture.w, sea), 0.0) * per_metre); }
float mist_banks(float3 p) { return 1.0; }
#else
#define SAGE2_WORLD_SET
#include "world_common.slangh"
#include "world_mist.slangh"
[[vk::binding(9, 0)]] Texture3D<float4> push;
[[vk::binding(10, 0)]] Texture3D<float4> air;
float3 calm_at(float3 p) { // level: near the ground the wind's small ups and downs would only be stopped again, and churn the mist
    float3 w = field_air(fields, air, clamped, p).xyz - clip_air(fields, push, clamped, p, 0.0).xyz;
    return float3(w.x, 0.0, w.z);
}
float heat_at(float3 p) { return clip_air(fields, push, clamped, p, 0.0).w; }
float ground_at(float3 p) { float h; return max(surf_height(p.xz, 0u, h) ? h : -1e6, grid.mist.y); }
#endif

uint air_index(int3 c) { return uint((c.z * kAirCells.y + c.y) * kAirCells.x + c.x); }
bool inside(int3 c) { return all(c >= 0) && all(c < kAirCells); }
float bell(float r2) { float k = saturate(1.0 - r2); return k * k; }

float4 sample_was(float3 g) { return was.SampleLevel(clamped, g / float3(kAirCells), 0.0); } // g in last frame's cells
// The same along a smooth curve through the cells (Catmull-Rom, without its small corner weights): in a 4 m/s wind,
// straight lines between them would smear a wake away within a second.
float4 carried(float3 g) {
    float3 c = floor(g - 0.5) + 0.5, f = g - c;
    float3 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float3 w1 = 1.0 - w0 - w2 - w3, mid = w1 + w2, m = c + w2 / mid, lo = c - 1.0, hi = c + 2.0;
    float4 centre = sample_was(m), sum = centre * mid.x * mid.y * mid.z, least = centre, most = centre;
    float all_ = mid.x * mid.y * mid.z;
    float3 at[6] = { float3(lo.x, m.yz), float3(hi.x, m.yz), float3(m.x, lo.y, m.z), float3(m.x, hi.y, m.z), float3(m.xy, lo.z), float3(m.xy, hi.z) };
    float w[6] = { w0.x * mid.y * mid.z, w3.x * mid.y * mid.z, w0.y * mid.x * mid.z, w3.y * mid.x * mid.z, w0.z * mid.x * mid.y, w3.z * mid.x * mid.y };
    [unroll] for (int i = 0; i < 6; ++i) {
        float4 v = sample_was(at[i]);
        sum += v * w[i]; all_ += w[i]; least = min(least, v); most = max(most, v);
    }
    return clamp(sum / all_, least, most); // never beyond what is there, so it cannot build up
}
float3 push_was_at(float3 g) { // velocity at a point: each part lies on its own faces
    if (any(g < 0.0) || any(g > float3(kAirCells))) return 0.0;
    return float3(sample_was(g + float3(0.5, 0.0, 0.0)).x, sample_was(g + float3(0.0, 0.5, 0.0)).y, sample_was(g + float3(0.0, 0.0, 0.5)).z);
}
bool blocked(float3 p) {
    if (p.y < ground_at(p)) return true;
    uint count = uint(grid.step.w);
    for (uint i = 0u; i < count; ++i)
        if (all(p > grid.box_min[i].xyz) && all(p < grid.box_max[i].xyz)) return true; // half a cell larger than the box, so that thin walls hold
    return false;
}

[shader("compute")]
[numthreads(8, 4, 8)]
void air_move_main(uint3 id : SV_DispatchThreadID) {
    int3 c = int3(id);
    float size = grid.corner.w, dt = grid.step.x;
    float3 g = float3(c) + 0.5, p = grid.corner.xyz + g * size, before = float3(grid.shift.xyz);
    bool history = grid.shift.w != 0;
    float3 faces[3] = { float3(-0.5, 0.0, 0.0), float3(0.0, -0.5, 0.0), float3(0.0, 0.0, -0.5) };

    // Velocity: follow the air back to where it came from.
    float3 calm = 0.0, v = 0.0;
    [unroll] for (int i = 0; i < 3; ++i) {
        float3 w = calm_at(p + faces[i] * size);
        calm[i] = w[i];
        if (!history) continue;
        float3 here = g + faces[i] + before, from = here - (w + push_was_at(here)) * (dt / size);
        if (all(from >= 0.0) && all(from <= float3(kAirCells))) { float4 old = carried(from - faces[i]); v[i] = old[i]; }
    }
    float heat = heat_at(p);
    v.y += heat * 6.0 * dt; // hot air rises
    float gain = 0.0, swept = 0.0;
    uint count = uint(grid.step.z);
    for (uint s = 0u; s < count; ++s) {
        FieldSource src = sources[s];
        float inv = min(src.place.w, 1.0 / size); // smaller than a cell: spread over the cell and weakened to match
        float weak = src.effect.w * min(inv / src.place.w * inv / src.place.w * inv / src.place.w, 1.0);
        float3 d = (p - src.place.xyz) * inv, to = src.velocity.xyz + float3(0.0, src.effect.x, 0.0);
        if (dot(d, d) > 4.0) continue;
        if (any(to != 0.0))
            [unroll] for (int i = 0; i < 3; ++i) { float3 e = d + faces[i] * size * inv; v[i] = lerp(v[i], to[i], bell(dot(e, e)) * weak); }
        swept += 3.0 * length(src.velocity.xyz) * inv * bell(dot(d, d) * 0.25) * weak; // a body pushes the mist aside, twice as wide as itself, and clear air fills its wake
        gain += 3.0 * src.velocity.w * src.place.w * bell(dot(d, d)) * weak; // a blast makes room for itself
    }
    // Swirls die away slowly inside and quickly at the sides, where the grid hands over to the wind.
    float open_side = 1.0 - air_share(g);
    v *= exp(-dt * (0.2 + 6.0 * open_side * open_side));

    // Mist: what the disturbance has moved here, measured against the mist that calm air would have.
    float mist = 0.0;
    float here_thick = mist_thick(p, grid.mist.x, grid.mist.y, grid.mist.z), there_thick = here_thick, here_banks = 0.0, there_banks = 0.0;
    float3 stir = history ? push_was_at(g + before) : float3(0.0, 0.0, 0.0);
    bool stirred = dot(stir, stir) > 1e-6;
    float3 slid = 0.0;
    if (stirred) {
        float3 w = calm_at(p), total = w + stir;
        float3 from = g + before - total * (dt / size);
        if (all(from >= 0.0) && all(from <= float3(kAirCells))) mist = carried(from).w;
        // Wind over sloping land, made of steps here, stirs a little everywhere. That is part of calm: the more wind, the more of it.
        float ignored = 0.1 + 0.35 * length(w);
        // The layer follows the land. What counts is how fast air rises or sinks against the ground it passes over.
        float ground = ground_at(p);
        float climb = total.x * (ground_at(p + float3(1.0, 0.0, 0.0)) - ground) + total.z * (ground_at(p + float3(0.0, 0.0, 1.0)) - ground);
        float rise = total.y - climb;
        rise = sign(rise) * max(abs(rise) - ignored, 0.0);
        slid = stir * (max(length(stir) - ignored, 0.0) / length(stir));
        there_thick = mist_thick(p - float3(0.0, rise, 0.0) * dt, grid.mist.x, grid.mist.y, grid.mist.z);
    } else if (history) {
        float3 from = g + before - calm_at(p) * (dt / size);
        if (all(from >= 0.0) && all(from <= float3(kAirCells))) mist = carried(from).w;
    }
    if (here_thick + there_thick > 0.0 && (stirred || gain != 0.0 || swept > 0.0 || heat > 0.001 || mist != 0.0)) {
        here_banks = there_banks = mist_banks(p);
        if (any(slid != 0.0)) there_banks = mist_banks(p - slid * dt);
    }
    float rest = here_thick * here_banks, there = max(there_thick * there_banks + mist, 0.0);
    there *= exp(-dt * (max(gain, 0.0) + swept + 3.0 * heat)); // fresh air thins it, heat dries it
    mist = clamp((there - rest) * exp(-dt * (0.2 + 4.0 * open_side * open_side)), -13.0, 13.0);
    if (abs(mist) < 1e-4) mist = 0.0;

    bool solid = blocked(p);
    if (solid) { // the fog reads between cells, so the ground repeats the mist above it: else the lowest half metre would not clear
        float3 above = g + before + float3(0.0, 1.0, 0.0);
        v = 0.0; gain = 0.0;
        mist = history && all(above >= 0.0) && all(above <= float3(kAirCells)) ? sample_was(above).w : 0.0;
    }
    if (dot(v, v) < 1e-7) v = 0.0;
    moved[id] = float4(clamp(v, -200.0, 200.0), mist);
    wind[id] = float4(calm, gain);
    cells[air_index(c)].solid = solid ? 1u : 0u;
}

bool solid_at(int3 c) { return inside(c) && cells[air_index(c)].solid != 0u; }
static const int3 kNext[3] = { int3(1, 0, 0), int3(0, 1, 0), int3(0, 0, 1) };

[shader("compute")]
[numthreads(8, 4, 8)]
void air_gather_main(uint3 id : SV_DispatchThreadID) {
    int3 c = int3(id);
    uint i = air_index(c), open = 0u;
    float excess = 0.0;
    bool solid = cells[i].solid != 0u;
    if (!solid) {
        float4 m = moved[id], w = wind[id];
        [unroll] for (int a = 0; a < 3; ++a) {
            int3 n = c + kNext[a];
            bool low = !solid_at(c - kNext[a]), high = !solid_at(n);
            // Through a wall no air passes at all: there the difference is minus the wind.
            float into = low ? m[a] : -w[a], out_ = m[a];
            if (inside(n)) { float4 beyond = high ? moved[uint3(n)] : -wind[uint3(n)]; out_ = beyond[a]; }
            excess += out_ - into;
            open |= (low ? 1u : 0u) << (2 * a) | (high ? 1u : 0u) << (2 * a + 1);
        }
        excess -= w.w * grid.corner.w;
    }
    int3 old = c + grid.shift.xyz;
    pressure[i] = !solid && grid.shift.w != 0 && inside(old) ? cells[air_index(old)].kept : 0.0;
    cells[i].excess = excess;
    cells[i].open = open;
}

float pressure_at(int3 c) { return inside(c) ? pressure[air_index(c)] : 0.0; } // the sides are open

[shader("compute")]
[numthreads(4, 4, 8)]
void air_solve_main(uint3 id : SV_DispatchThreadID) {
    int3 c = int3(int(id.x) * 2 + int((id.y + id.z + pc.odd) & 1u), int(id.y), int(id.z));
    uint i = air_index(c);
    AirCell cell = cells[i];
    if (cell.open == 0u) return;
    float sum = 0.0;
    [unroll] for (int a = 0; a < 3; ++a) {
        if ((cell.open >> (2 * a) & 1u) != 0u) sum += pressure_at(c - kNext[a]);
        if ((cell.open >> (2 * a + 1) & 1u) != 0u) sum += pressure_at(c + kNext[a]);
    }
    float p = pressure[i];
    pressure[i] = p + grid.step.y * ((sum - cell.excess) / (float(countbits(cell.open)) + 1e-3) - p); // the small term keeps closed rooms from running away
}

[shader("compute")]
[numthreads(8, 4, 8)]
void air_settle_main(uint3 id : SV_DispatchThreadID) {
    int3 c = int3(id);
    uint i = air_index(c);
    float4 m = moved[id];
    float3 w = wind[id].xyz;
    bool solid = cells[i].solid != 0u;
    float p = pressure[i];
    [unroll] for (int a = 0; a < 3; ++a) {
        if (solid || solid_at(c - kNext[a])) m[a] = -w[a];
        else m[a] -= p - pressure_at(c - kNext[a]);
    }
    now[id] = m;
    cells[i].kept = p;
}
