# Biome files

A biome file describes the five biomes of a streamed world: where they lie, the shape of their
ground, how erosion works on it, what covers it, what grows there and how the sky looks. The built-in
one is [`assets/world/default.s2biome`](../assets/world/default.s2biome). It is embedded in the engine.

A cook takes a file through `Sage2WorldCookDesc.utf8_biomes`; the player takes `--biomes FILE`. The
world file keeps the text, because the engine rebuilds damaged and edited nodes from it.
`biomes_check` explains a mistake with its line, and `biomes_text` returns the open world's file.

## Language

    const tree_line = 470;
    fn above(height) = smooth(tree_line - 90, tree_line, height);

    graph weathering {
        erosion = 0.4 * coast + mountain;                       # names of a graph can be used below their line
        fertility = forest * (1 - above(height));
    }

- `#` starts a comment. Every statement ends with `;`. All values are 64-bit numbers.
- `const` needs a constant. `fn` may use its parameters, constants and functions defined above it.
- A graph is a list of assignments. It must set its outputs, may set names of its own, and sets each
  name once. An output may have the name of an input, which it then replaces.
- Operators: `+ - * /`, unary `-`, and `< <= > >=`, which give 1 or 0.

| Function | Result |
| --- | --- |
| `min(a, b, …)`, `max(a, b, …)`, `clamp(v, lo, hi)`, `abs`, `sqrt`, `exp`, `sin`, `cos`, `floor`, `pow(a, b)`, `hypot(a, b)` | as in C |
| `smooth(a, b, v)` | 0 at `a`, 1 at `b`, smooth between; `a` may be the larger |
| `mix(a, b, t)` | `a + (b - a) * t` |
| `select(c, a, b)` | `a` where `c` is above 0.5, else `b`. A branch that no point needs is not computed |
| `noise(x, z, salt)` | gradient noise, about -1 to 1. `salt` is a whole constant: another salt, another pattern |
| `fbm(x, z, octaves, salt)`, `ridged(x, z, octaves, salt)` | layered noise, 1 to 10 octaves |
| `route_z(x)` | where the road runs |
| `ground_moisture(flow, curvature)`, `stand_cover(fertility, soil, moisture)` | the formulas that the erosion uses |
| `round32(v)` | rounded to a 32-bit float |

`city_x` and `city_z` are constants of the engine, which builds the city there.

## Parts

`border` turns a place (`x`, `z`) into `along`, the position that the borders are measured in.

A `biome` (coast, forest, mountain, city, islands, from west to east) has these entries. Islands has no
`until` or `blend`.

| Entry | Values |
| --- | --- |
| `until`, `blend` | where the next biome takes over; half the width of the change, m |
| `landform { height = …; }` | its ground before erosion, from `x` and `z` |
| `sun` | elevation and azimuth in degrees, strength |
| `air` | Rayleigh, Mie and aerial haze, relative to Earth |
| `exposure` | stops |
| `gain`, `lift`, `tone` | red, green, blue; the same; saturation and contrast |
| `fog` | visual range m (at least 100), top m, falloff m |
| `rocks` | optional: the set that boulders and stones are picked from, 1 to 16 of `strata boulder shard tidal slab tor cut column`. A name given twice is picked twice as often. Without it: `strata, boulder, shard` |
| `grade { red = …; green = …; blue = …; }` | optional: the finished colour of a pixel, from `red`, `green` and `blue` |

`gain`, `lift` and `tone` work on scene light, before tone mapping. A `grade` works after it, on the sRGB
values that the screen gets, 0 to 1. When a world opens, each grade becomes a colour cube (LUT) with 32
steps a side, and the present pass blends the cubes by the camera's biome weights.
`Sage2WorldApi.grade_cube_set` replaces a biome's grade with an Adobe `.cube` file from a colour tool until
the world closes. ReShade effects run after the grades.

A `river NAME` cuts a bed into the blended ground before erosion. A world has at most 16.

| Entry | Values |
| --- | --- |
| `width`, `depth`, `banks` | of the bed on average, 4 to 200 m; from its middle up to its edge, 1 to 50 m; from its edge to untouched ground, 8 to 600 m |
| `point = x, z, bed;` | 2 to 64 of them from the source down, at least 32 m apart; `bed` is the height of its middle and never rises |
| `silt`, `algae` | optional, 0 to 1, 0 without them: how brown and how green its water always is. Clear water is blue-green and lets one see furthest |

The bed winds about a smooth curve through the points, by up to one width to either side, and only ever lowers the ground.
Where exactly it runs depends on the world's seed, so do not place things in the water by hand: ask
`Sage2FieldsApi.water_sample`. It is 0.70 to 1.45 times as wide as `width`: broad and shallow on the riffles, narrower in the
pools, which lie on the outside of its bends. Gravel bars rise to just above the water on the inside. All of this fades where
the bed falls more than some 3 m in 100 and is nearly gone at 6 in 100. Erosion leaves the bed alone.
The road crosses it on a bridge if the cut is deep enough. Water runs in it, 24 m³/s in a bed 22 m wide and more
in a wider one: how deep and how fast follows from the ground's real cross-section and its fall, and at the sea
the river backs up to sea level. It starts below any stretch longer than some 40 m whose banks do not hold it. A graph dresses the bed
through the input `river`, the distance to the nearest bed's edge in metres, negative inside the bed and
1000000 outside every valley. Two more inputs tell what the river does there: `water`, the metres of its calm water
that stand on the ground, negative on dry ground and -1000 where there is none, and `grain`, the diameter in metres of
the largest stone that its floods could move, 0 beyond their reach.

The engine puts loose stones, cobbles, boulders and driftwood into the bed by itself, by `grain`, so `scatter` should
leave the bed out: `smooth(0, 3, river)` does that. It also plants reeds at the edge of slow water and pondweed under it, lets
roots hang out of banks below trees, and draws algae and wet ground. Water standing on the ground after heavy rain
turns every river brown until it has drained, and whoever wades close to the player stirs up mud, more from a fine bed
than from a stony one. Both are only seen: `silt` and `algae` change neither the flow nor what is cooked.

The graphs, all of which are needed. Every one also reads `x`, `z`, `height` and the five biome weights
by name.

| Graph | Also reads | Sets |
| --- | --- | --- |
| `land` | | `height`, the blended ground |
| `city` (reads `x` and `z` only) | | `level`: how many 17 m terraces up the city hill |
| `weathering` | | `erosion` and `fertility`, 0..1 |
| `surface` | `flow` (log2 of the cells that drain here), `soil` (m), `curvature` (1/m), `road` (distance, m), `bridge`, `river` (m), `water` (m), `grain` (m), `eroded` | `sand grass litter rock snow paved dirt wet needles moss mud scree`, `moisture`, `cover`, 0..1 |
| `growth` | the surface, `soil`, `road`, `river`, `water`, `grain` | `wind`, and the affinity of `pine broadleaf cedar maple shrub`, 0..1 |
| `scatter` | the same, `slope` and `light` (tussocks and dryness only) | the chance of `boulders logs stones tussocks`, and `dryness` of the grass |

The city is planned from `level`: retaining walls stand where it is a whole number, houses between them, the
city wall at 6.45 and the palace at the top. The city's `landform` has to rise in the same places. If it does
not, whatever the ground cannot carry is left out.

Results are limited to their range, and a result that is not a number counts as 0, so no file can break
a world. A file has at most 256 KiB.

## How it runs

The file compiles once into straight-line programs. They work on up to 16 points at a time, compute a
shared expression once and skip a `select` branch that none of the points needs. The built-in file cooks
the same world, byte for byte, as the C++ formulas that it replaced
(evidence in [the follow-up report](evidence/M8-FOLLOWUPS-2026-12-24.md)).
