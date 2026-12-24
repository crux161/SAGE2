# Kage · Court of the Hollow Moon

## Design brief

A walled palace for Meiro. Enter through a low gate, cross a long empty court and
look up into an unlit audience chamber. The roof corners should remain visible in
silhouette against the sky. Repetition, excessive height and the absence of people
make the precinct unsettling. The buildings are maintained.

The studies in `reference/castle/` guide the following choices.

- [x] From `castle-view` and `tower-wireframing`, carry a shallow sag along each
  eave, then turn the corner into a slender, curved blade with a vertical tip.
  Check the outline from below, from the side and in the distance.
- [x] From `castle-outpost`, expose the bracket arms, covered walkway, raised
  sill and dark lower supports. Keep the opening beneath the roof in deep shade.
- [x] From the interior and panel studies, use a cold disc, nested curves,
  repeated grilles, a narrow red path and long negative spaces. Design new
  fretwork. Leave the dais empty.
- [x] Use blue-black tile, oxblood posts, tarnished metal, cold plaster and
  earth on stone footings. Carry these materials into the service buildings.

## Modular roster

The main axis draws on the [Palace Museum's outer and inner courts](https://www.dpm.org.cn/explore/buildings/p/6.html).
The lane and spring-house references belong to Meiro's wider setting. Use a
2 m planning grid, metres and Z up in source, with local −Y facing the visitor.

| Check | Asset | Purpose and silhouette |
| --- | --- | --- |
| [x] | audience_hall | Wide, elevated ceremonial hall, double roof, axial steps |
| [x] | bell_tower | Tall, narrowing tiers and a needle crown |
| [x] | moon_gate | Deep, traversable gatehouse with a chamber above |
| [x] | inner_residence | Low private wing with veranda and closed screens |
| [x] | water_pavilion | Open guard pavilion carried on piers |
| [x] | archive | Narrow plaster storehouse on a stone plinth |
| [x] | gallery | Repeating roofed walk for the sides of the court |
| [x] | earthen_wall | Rammed earth with a tiled cap and stone toe |
| [x] | plaster_wall | Framed pale enclosure with a dark sill |
| [x] | watch_corner | Square corner turret with four raised roof tips |
| [x] | moon_screen | Pierced screen for a threshold or the throne recess |
| [x] | empty_dais | Stepped black platform, blood-red runner and disc |
| [x] | bracket_set | Projecting crossed timber arms and bearing blocks |
| [x] | court_lantern | Hooded processional light with a miniature hooked roof |
| [x] | inuyarai | Bowed bamboo street screen lashed to rails |
| [x] | sokko_open | Stone-lined open side drain |
| [x] | sokko_crossing | Removable stone lids for a street crossing |
| [x] | court_paving | Jointed stone paving for paths and courts |
| [x] | kabata | Outlying spring house with feed, wash basin and overflow |
| [x] | spring_rill | Separate open feed channel for the spring precinct |

## Review gates

- [x] Build full and reduced models with the same pivot. Keep the roof hooks on both.
- [x] Check file references, normals, UVs, triangle counts and glTF validation.
- [x] Inspect the actual exports in neutral light and an eerie assembled court.
- [x] Package editable meshes and a parts index. Leave placement, simulation
  and game testing for later.

## Planting studies · first reference

Start with [ProcThreeTree](../../../reference/ProcThreeTree/README.md) for each planting pass.
Use [Citadel’s Miyawaki simulation](../citadel/source/cinema/miyawaki.py) for
all mixed stands. Its species mix, light competition, crown sizes and mortality
are shared with Iso. Reserve drawn specimens for deliberately tended edges.
The court axis stays bare. The occupied edges and outer landscapes tell the story.

- [x] **Mixed stands.** Grow the Iso headland and both outer banks through
  [the shared Blender study](../iso/source/grove.py). Inspect the planted
  silhouettes using local ProcThreeTree packs and record the survivors.
- [ ] **Foreshore and headland.** Compare the same black pine in shelter and
  in salt wind. Check the shoot clusters against `src/pine.js` and
  `src/shoot-layout.js`. Keep the leader and windward gaps recognizable
  with the atlas reduced. Test roots against the actual ledge triangles as in
  `src/root-site.js` and `src/root-growth.js`. Reject roots hanging in air.
- [ ] **Outer court.** Train one old pine over a wall, leave the lower trunk
  exposed and keep its crown below the hooks. Use `src/branch-sketch.js`
  and `src/pruning.js` as studies for a drawn scaffold and clipped pads.
  Make the socket, planting stone and tree separable.
- [ ] **Spring precinct.** Study `src/hanging/` and `src/plants/` for
  leaf attachment and gravity. Place trailing growth on the damp outer face
  only. Check intake, wash lip and spillway clearance from above.
- [ ] **Variation and review.** Record seed, age, pruning, moisture and exposure
  for each individual. Compare silhouettes and projected needle coverage as
  in `src/lod.js` and `src/foliage-mips.js`. Use Path-Creator for verge
  spacing studies and Hydraulic-Erosion for channel banks after the individual
  plants pass inspection. Keep these studies outside the engine.
