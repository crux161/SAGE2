# The cinematic citadel

A film-scale scene of Meiro Citadel for a shot that circles the island. It is built entirely by script in Blender 5.3
(Cycles) and is separate from the game-ready kit next door, which it does not change. The owner's pen elevation decides
the silhouette and composition; the owner's plan decides the layout.

Metres, x east, y north, sea level 0. The architecture is at true scale: walls 320 m across, a storey 4 m.

| File | What it holds |
| --- | --- |
| `core.py` | layout constants read off the plan, noise, mesh building, leaning walls, instancing |
| `materials.py` | procedural, world-space materials |
| `terrain.py` | island, crags, sea cave, islets and the eroded snow range |
| `water.py` | sea, shore foam, waterfalls |
| `architecture.py`, `arch_parts.py` | everything of walls and roofs inside the square |
| `landmarks.py` | twin-spired tower, grand stair and guardians, harbour, lower town, overlook, bridges |
| `flora.py` | planting; `miyawaki.py` grows the woods, `trees.py` loads the tree models |
| `life.py` | people, boats, birds, flags, banners |
| `look.py`, `sky_bake.py` | sun, haze, and the baked sky of volumetric cloud |
| `stage.py`, `orbit.py` | named still views, and the 40-second circle |

Build order matters: terrain, water, architecture, landmarks, flora, life, look.

## The woods

`miyawaki.py` follows Akira Miyawaki's method: native species of every layer planted dense and at random, then forty
simulated years of competition for light. It is a plausible simulation with round figures, not a calibrated yield model.
The tree models are grown with ProcThreeTree (MIT; expected in `reference/ProcThreeTree`, which is not versioned) by
`grow_trees.py`, on this machine and without downloads. If the packs are missing, `flora.py` falls back to simpler woods
from the Mori and coast kits.

## Rebuild

Run from the repository root. Everything generated goes to `build/citadel/cinema/`, which is not versioned.

```sh
B=/Applications/Blender.app/Contents/MacOS/Blender
C=assets/world/citadel/source/cinema
python3 $C/grow_trees.py --serve      # once; then open http://127.0.0.1:47831/blender in a browser tab
python3 $C/grow_trees.py              # once, in a second terminal
$B -b --factory-startup --python-exit-code 1 -P $C/sky_bake.py -- 8192 24
$B -b --factory-startup --python-exit-code 1 -P $C/stage.py -- --view sketch,stair,cave --res 1920x1080 --spp 64
$B -b --factory-startup --python-exit-code 1 -P $C/orbit.py -- --spp 40
ffmpeg -framerate 24 -i build/citadel/cinema/orbit/%04d.png -vf "fade=in:0:24,fade=out:918:42" -c:v libx264 -pix_fmt yuv420p -crf 16 orbit.mp4
```

An interrupted orbit render resumes where it stopped. Run one Blender at a time: the clouds and the full scene each
need most of a 24 GB machine's graphics memory.

## Known limits

- Only the camera has motion blur; walkers, boats and cloth are slow enough to stay sharp.
- The camera path closes, but boats, walkers and some birds travel on, so the shot ends on a fade instead of looping.
- People are simple robed figures meant for more than 25 m away. Windows are modelled onto the walls, not cut into them.
- This is a film scene of several million triangles. It is not a game asset and has no colliders or LODs.

## Walking through it: tried, not ready

Tested on 2026-12-23 in a Blender 5.3 window on an M4 Pro. What a walkable version would need:

- **Collision.** Blender's walk mode has none for walls, and it passed under the grand stair and fell out of the
  world. About 4.2 million triangles of terrain, citadel and landmarks are larger than 1.2 m; they need simple hulls.
- **Lighter plants.** The forest is about 220 million triangles of single leaves. Keeping one leaf in ten, enlarged
  2.5 times, cut a lit frame at the quay from about 210 ms to 82 ms, still only 12 frames a second.
- **Interiors.** Buildings are shells; windows and doors are modelled onto the walls.

For the engine, the game-ready pieces in [`assets/world/citadel`](../../README.md) already have LODs and `COL_` hulls
and are the better start. SAGE2 has no character controller yet.
