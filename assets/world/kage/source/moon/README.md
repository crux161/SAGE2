# Court of the Hollow Moon

Open the [21-view tour](../../previews/moon/index.html) locally. The arrows move between plates. Select a number on the [north-up plan](../../previews/moon/survey.jpg) to visit that location.

In `Court-of-the-Hollow-Moon.blend`, use the scene selector for the island and six independent interior studies. Select a camera in the Outliner and use **View → Cameras → Set Active Object as Camera**. Scrub frames 1–480 in the Earth camera. The island and moon sweep 22.5° about the observer with a constant apparent separation of 6.63°. The island stays upright.

## Procession

The plan uses metres, +X east, +Y north and +Z up. From Suzaku in the south the ceremonial axis opens onto a Kirin facing the high house. Smaller enclosed courts flank the approach. The White Tiger walk stays dry on the west. The Black Tortoise wall shelters the north garden. The northeastern spring drops into the Azure Dragon river and a swimming basin with a planted shelf and a white southern beach. The water is sculpted. There is no hydraulic simulation or underground return.

The six interiors explore the gate, veiled passage, throne hall, ordeal chamber, waterside grotto and spring mirror at room scale. They remain separate sets. The vaulted darkness, pale stone, attenuated roof tips and abrupt changes of scale draw on castle plates 2–7. No game level is installed.

## Rebuild

Run from `assets/world/kage` with Blender 5.3 on PATH. Sources use the Kage, Iso and Mori collections and their material maps (including Poly Haven CC0 maps, credited in the parent collections). Generate the Citadel cinema tree packs first to reproduce the canopy. The exterior uses Citadel's Miyawaki competition and ProcThreeTree geometry, with Mori fallback. The accompanying CSV records 851 surviving plants for the published layout. ProcThreeTree's MIT notice is packed in the Blender text editor.

```sh
for scene in island threshold veils audience vigil grotto mirror; do
    blender -b -t 8 --factory-startup --python-exit-code 1 -P source/moon/stage.py -- "$scene" --final || exit 1
done
blender -b --factory-startup --python-exit-code 1 -P source/moon/inspect_pack.py
blender -b --factory-startup --python-exit-code 1 -P source/moon/bind.py
```

Output goes to `build/kage/moon` at repository root. The final step appends the rooms and reopens the packed file to check it. The combined file can be used without the source packs.
