# Castle of the Hollow Moon

![Painting 2's view, rendered](../../previews/hollow_moon/silhouette.jpg)

A film model of the floating castle in `reference/castle/2.jpeg` to `7.jpeg`, built by Python in Blender 5.3 and rendered in
Cycles. It is a look reference and a source of stills. Nothing here is cooked for the engine yet: the island is about ten
million triangles, and several materials have no counterpart in the runtime.

The paintings are local references and are not in the repository. What was measured from them is in [SPEC.md](SPEC.md),
`layout.json` and `fretwork.json`.

## Views

| Views | What they show |
|---|---|
| `silhouette`, `survey` | Paintings 2 and 3: the island against the moon, and from above |
| `grotto`, `phoenix_hall`, `gate_hall`, `throne_hall` | Paintings 4 to 7 |
| `kirin`, `vermilion_bird`, `azure_dragon`, `white_tiger`, `black_tortoise` | One frame for each beast |
| `approach`, `horns` | Flying in from the south-west; under the palace roofs |
| `from_earth`, `moonrise` | The castle on the moon, to the naked eye and through a 640 mm lens |
| `outline` | Painting 2's view on a clear ground: the picture that `earth.py` lays over the moon |

The Kirin stands in the central court. Around it stand the Azure Dragon (east), the Vermilion Bird (south), the White Tiger (west)
and the Black Tortoise with its snake (north). Camera positions, statue positions and the modules of each set are in [plan.py](plan.py).

## Building

Three things must be in place first:

1. The files listed as "needed to build" in [CREDITS.md](CREDITS.md), under `build/kage/hollow_moon/library/`.
2. The Citadel film's tree packs in `build/citadel/cinema/trees/` (see `assets/world/citadel/source/cinema/grow_trees.py`).
3. For the two views from Earth, the outline picture:

```bash
/Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup --python-exit-code 1 -P assets/world/kage/source/hollow_moon/stage.py -- --view outline --spp 64 --out build/kage/hollow_moon/cache/outline.png
```

Then render any view:

```bash
/Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup --python-exit-code 1 -P assets/world/kage/source/hollow_moon/stage.py -- --view survey --spp 160
```

Stills go to `build/kage/hollow_moon/stills/`. `--view` takes several views separated by commas if they share a set, `--res 960x540`
and `--draft` give a quick look, and `--cam=x,y,z,tx,ty,tz,lens` tries another camera. The first build sculpts the rock and the
statues and takes a few minutes; later ones take under ten seconds. The cache grows with every edit to a sculpted part
and can be deleted at any time. `compare.sh` puts a render beside its painting.

## Modules

| File | Contents |
|---|---|
| `palace.py`, `precinct.py`, `pavilions.py`, `land.py`, `beasts.py` | The island |
| `halls.py`, `grotto.py` | The interiors, each built for its painting's camera |
| `air.py`, `earth.py` | Sky, moon, cloud and light at the castle; the view from the ground |
| `kit.py`, `sdf.py`, `paint.py`, `stage.py` | Mesh and curve tools, sculpting, shared materials, the command line |

Paintings 2 and 3 disagree on the massing of the same buildings, so `silhouette` and `survey` build slightly different versions.
A camera move that starts from either frame would have to choose one.

## Seen from Earth

The moon is 31 arcminutes wide and a good eye resolves about 1. In `from_earth` one pixel is about 1 arcminute, and the island
covers about 24 of the moon's 31.

An island about 600 m wide looks that large from only about 85 km away. It would then cross the moon for people
in a strip about a kilometre wide, and nobody else would see it there. At the moon's own distance it would have to be about 2,650 km wide.

So for a castle that travels with the moon for everyone on Earth, the engine should draw it as part of the sky: the
`outline` picture attached to the moon's disc, fading into the full model only when a player travels there. This is a recommendation and is not built.

## Known differences from the paintings

- `silhouette`: the rock has broader, smoother faces than painted, less mist crosses it, and it still covers the foot of the gate.
- `survey`: the south-east cliff and the thickets are plainer, and the sky's spirals are more regular. The dragon and tiger are additions; the painting has neither.
- `grotto`: the pierced screens are simpler than painted, and the foreground reeds are sparser.
- `phoenix_hall`: the mural flames are flatter, and there is little fire in the pit.
- `gate_hall`: the red lines in the court are cruder.
- Checks were made by eye and by averaged colour patches. There is no overlap test between modules.
