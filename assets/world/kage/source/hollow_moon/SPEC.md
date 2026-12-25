# Castle of the Hollow Moon: build specification

Measured from `reference/castle/{2..7}.jpeg`. Metres; x east, y north, z up; origin = court paving under the centre of the kirin dais. `px` = pixels in the ORIGINAL files (2,4,5,6,7: 2304x1728; 3: 2688x1512; y down).
Status tags: **[M]** measured by back-projection, **[C]** chosen (the painting does not fix it), **[?]** weak reading.
Companion files in this folder: `spec_data.json` (world polylines), `fretwork.json` (cut-outs), `ideal.py` (wireframe overlay on 2 and 3; import its P2/P3 projection functions), `crops/ov2.jpg`, `crops/ov3.jpg` (the proof overlays), `crops/*.jpg` (gridded enlargements; look at these while modelling).

## 0. Scale, cameras, contradictions

**Scale: camera height of painting 3 = 130 m [C].** It gives an island 422 m wide at the kirin's latitude. Independent checks: (a) in painting 6 the candle row and carpet fix a 1.5 m eye, and the kirin then comes out 15.2 m tall; back-projected from painting 3 at H=130 it is 14.2 m [M]. (b) Main gate door leaf 6.6 m wide x 7.7 m high; curtain wall 9.5 m to the eave: monumental but real palace sizes. (c) Palace stair 9.8 m wide, rises 15 m. The painted treads are 0.5 to 0.6 m high at this scale: draw the painted number of bands (about 27), then cut each band into 3 real treads for close shots. The interiors solve independently to human scale (candle stand 1.5 m).

**Cameras.** All six paintings are one-point (4: two-point) perspectives with upright verticals, so use a LEVEL camera (pitch 0) plus lens shift; never pitch the camera. Blender: sensor 36 mm, fit HORIZONTAL, rotation (90,0,yaw) deg, resolution = the painting's size. Checked with `world_to_camera_view`: every test point returned within 1.5 px.

| Painting | position (x,y,z) | yaw | f px | lens mm | shift_x | shift_y | horizon px | hFOV | coordinate frame |
|---|---|---|---|---|---|---|---|---|---|
| 2 | (0,-295,-9) | 0 (north) | 1575 | 24.61 | -0.0007 | +0.0590 | 1000 | 72.4 | world, with shot-2 offsets below |
| 3 | (0,-295.7,130) | 0 (north) | 1640 | 21.96 | 0.0001 | -0.2195 | 166 | 78.7 | world |
| 4 | (0,0,3.3) | 0 | 1492 | 23.31 | 0 | +0.1111 | 1120 | 75.3 | grotto set, +y = view, z=0 water |
| 5 | (0,0,1.7) | 0 | 1240 | 19.38 | +0.1680 | +0.1133 | 1125 (vp x 765) | 85.8 | phoenix hall set, +y = to idol |
| 6 | (0,0,1.5) | 0 | 1163 | 18.17 | +0.0095 | +0.1688 | 1253 (vp x 1130) | 89.5 | gate hall set, +y = to door |
| 7 | (0,0,1.6) | 0 | 1507 | 23.55 | +0.0004 | +0.1523 | 1215 (vp x 1151) | 74.8 | throne hall set, +y = to altar |

Equivalent pitch if shift is impossible: 2 -> +4.9 deg up, 3 -> 19.8 deg down, 4 -> 9.7 up, 5 -> 12 up, 6 -> 18.5 up, 7 -> 13.1 up (verticals will then converge, which the paintings do not show).

**f of painting 3 is a compromise.** Kirin dais square => f 1194; red lattice pyramid square => 1640 to 1680; phoenix circle round => 2190. At 1640 the pyramid is exactly square, the palace fits a square plan, and the overlay is exact, but the kirin dais becomes 1.36 times deeper than wide and the phoenix circle an ellipse 1 : 0.75. Build them that way for the painting-3 shot. For other angles scale the circle and dais about their own centres to 1:1.

**Contradictions between paintings: build as switchable collections**
1. *Shot 2 is not the same massing as 3.* Match 2 with offsets on the same geometry: palace + mound **+19 m in z**; gatehouse + south wall **-5.3 m**; hide phoenix terrace, altar, obelisks and terrace parapets; put a rock lip in front of the gate, top z 0 (undulating 0 to -5), and add the collection `SILHOUETTE_2` (section 3.4). Mountains, great wall, waterfall and forest are not visible in 2: hide them. With these offsets the wireframe lands on the painting to about 10 px (`crops/ov2.jpg`).
2. *Needle on the finial*: 9 m in painting 3, 36 to 42 m in painting 2. Make its length a parameter; default 38 m, 9 m for shot 3.
3. *Painting 6*: a plain wall with two towers stands behind the kirin, not the palace or the gatehouse, and its court has its own horizon (px 1227 against 1253 inside). Treat hall 6 as a separate set with its own backdrop; do not place it inside the island.
4. *Painting 3's distant north*: ground there runs to infinity if flat. The wall and falls stand on a rising forest bank [C]: z = 0 at y 255, linear to 58.5 at y 419.
5. *The kirin* is near-black bronze in 3 and olive-bronze in 6. Same sculpture, two gradings.

Provenance note: the small .webp/.jpg studies are animation frames and signed production sheets (they carry a (c) SUNRISE line). They were used for construction detail only; do not ship or trace them.

### Previous attempt (`prev.jpg`): concrete differences
1. Palace is a wide temple with black walls and a thin toy pagoda on top. Painting: one continuous gold pyramid of concave roofs flowing into a tapering, plank-ribbed, windowless gold shaft.
2. Four giant horn blades are missing (small curls instead); brackets are wiry spirals, not flat-sided massive S-scrolls with two volutes.
3. Palace stands on a dark plinth with a frieze of tiny rocks. Painting: a violet boulder mound 20 m high and about 180 m wide, wider than the roof.
4. Three walled side compounds (6+ extra halls), inner gate, side pavilions and corner pavilions clutter the plan. The painted court is EMPTY paving with red lines, a dais, 4 altars, 1 blue square and 1 red pyramid.
5. The court is a narrow strip. Painting: a T/cross, 112 m wide in the south and 206 m wide in the north, filling the picture's centre.
6. No angular grey retaining walls, no white zigzag path, no canyon; the west is a smooth snow field.
7. Lake is a bright blue oval with a scrap of sand. Painting: dark olive-teal water and a huge thick white crescent on its EAST side.
8. No red-lacquer, blue-roofed pavilions on stilts with bridges (one gold pavilion instead).
9. Great wall is a thin gold fence. Painting: colossal, dark, battlemented, with two battered towers.
10. Mountains are thin grey spikes. Painting: fat, round-headed ultramarine tors with flat paint facets.
11. Phoenix is a spread-winged bird on an octagonal brass drum. Painting: an upright, lyre-shaped crown of black and red claws on a stepped black square altar.
12. Terrace obelisks are plain red cones. Painting: black truncated pyramids with thin red ribs.
13. Rim is a scalloped rounded disc; underside is a fringe of uniform vertical prisms. Painting: irregular angular plan and few, big, overlapping buttresses that taper to one central point.
14. Moon is grey-white and cropped, with sharp noisy maria. Painting: the full disc, warm cream-yellow, soft halo, its diameter 1.7 times the palace's painted height (mound to needle tip), centred exactly behind it.
15. Sky is uniform teal swirl with even star dots. Painting: near-black corners, brushed clouds, few stars.
16. Kirin is a turquoise standing horse on a drum. Painting: a SEATED, frontal, dark bronze dragon-lion with upright antlers on a square plinth.
17. Grotto: one pavilion with a simple roof and chain-of-rings frieze. Painting: two-storey pavilion with cross-gabled porch, covered galleries left and right, colossal 4 m square timbers with real arches, winding stream with two falls.
18. Hall 6: grille doors stand in the nave, frieze is rings; painting has free nave columns, hanging gold lattice valances with tassels and a coffered ceiling.
19. Phoenix hall: robot-like armour, no fire murals, no gold halo, no clerestory light, camera centred (painting: camera at the left third, hall seen obliquely).
20. Throne hall of painting 7 was not built at all.
21. Lighting is smooth PBR with mid-grey shadows. Paintings: hard two-tone facets, black shadows, thin lit edges.

## 1. Global plan

Projection for checking: `px = 1343.8 + 1640 x/(y+295.7)`, `py = 166 + 1640 (130-z)/(y+295.7)`.

### 1.1 Traced polylines [M] (x,y)
- `rim_west` (z 0): (-12.8,-127.1) (-29.1,-113.4) (-40.5,-113.4) (-57.1,-106.1) (-66.4,-99.1) (-86.0,-84.5) (-104.6,-76.9) (-119.8,-69.9) (-141.1,-51.8) (-153.4,-40.1) (-168.6,-37.0) (-188.1,-27.2) (-198.9,-18.5) (-206.8,0.8) (-205.4,13.7) (-201.9,20.6) (-219.5,45.9) (-246.6,75.7) (-273.8,111.1) (-280.7,129.0) (-282.5,149.3) (-291.1,182.3) (-292.6,204.7)
- `rim_east` (z 0): (12.8,-127.3) (29.7,-113.4) (44.6,-112.6) (61.3,-100.9) (73.3,-95.4) (84.1,-89.6) (102.0,-84.7) (120.6,-78.9) (128.1,-72.7) (127.2,-66.3) (146.8,-57.0) (165.9,-42.5) (180.4,-29.2) (193.0,-16.7) (211.0,-5.3) (224.3,12.3) (239.0,49.8) (251.0,77.0) (247.8,91.2)
- `terrace_parapet_W` (z 1.5): (-12.6,-129.0) (-28.8,-115.4) (-40.0,-115.4) (-40.5,-106.7) (-51.0,-106.7) (-50.6,-103.0) (-62.2,-103.7) (-61.0,-78.8)
- `terrace_parapet_E` (z 1.5): (12.6,-129.3) (29.4,-115.4) (44.1,-114.7) (47.6,-102.9) (61.5,-102.4) (61.2,-78.0)
- `W1_outer` (z 1): (-60.7,-77.9) (-62.1,-83.1) (-86.6,-83.1) (-85.2,-67.0) (-121.3,-67.0) (-148.5,-45.7) (-151.5,-13.7) (-179.4,-13.7) (-190.9,3.1) (-188.5,12.2)
- `W2_outer_mid` (z 1): (-210.2,47.7) (-211.4,36.4) (-197.4,13.5)
- `W3_outer_north` (z 1): (-204.6,41.1) (-207.2,76.1) (-238.2,109.5) (-237.0,124.0) (-282.7,149.6) (-290.3,200.9)
- `W4_bastion_front` (z 1): (-237.0,124.0) (-210.9,121.5) (-213.3,150.6)
- `W4b_bastion_north` (z 1): (-222.6,195.1) (-230.1,248.1) (-250.0,248.1)
- `W5_small` (z 1): (-171.7,126.5) (-154.2,126.5) (-157.2,163.2)
- `W6_long` (z 1): (-147.5,121.5) (-126.7,121.5) (-121.2,22.9) (-79.1,22.4) (-78.2,3.5) (-119.0,5.6)
- `W7_pit` (z 1): (-109.7,-10.6) (-77.9,-10.6) (-77.4,-28.0) (-109.2,-27.3) (-109.7,-10.6)
- `W8_lower` (z 1): (-109.0,-34.2) (-77.2,-34.6) (-76.6,-81.4)
- `bastion_stair_top_bottom` (z 0): (-222.6,182.3) (-219.8,188.8) (-193.2,149.3) (-193.4,137.6)
- `path_left_edge` (z 0): (-200.8,249.5) (-185.0,144.7) (-179.4,66.2) (-121.3,-12.6)
- `path_right_edge` (z 0): (-185.8,249.5) (-175.6,144.7) (-167.5,66.2) (-122.2,6.7) (-70.4,5.0) (-67.5,-11.1) (-121.3,-12.6)
- `canyon_edge_N` (z 0): (-155.8,57.2) (-144.5,72.5) (-138.5,103.5) (-133.4,82.3) (-136.4,54.3) (-139.1,37.9) (-131.9,22.9) (-121.7,10.6)
- `canyon_edge_mid` (z 0): (-198.6,35.3) (-179.2,40.5) (-160.8,30.2) (-154.7,15.9) (-137.3,7.1) (-130.9,-5.3) (-128.3,-27.2) (-123.0,-40.1)
- `lake_shore_ccw` (z 0): (73.1,22.9) (68.8,-7.3) (67.8,-22.1) (73.3,-32.2) (84.1,-43.1) (92.3,-46.1) (103.4,-43.4) (118.0,-39.8) (131.2,-32.2) (148.5,-17.8) (161.3,-2.9) (169.2,8.4) (174.6,23.4) (176.9,40.0) (173.7,53.2) (169.3,60.2) (147.0,71.2) (125.1,60.2) (109.9,40.5) (97.4,32.8) (82.7,30.2)
- `beach_outer` (z 0): (102.3,-46.1) (105.6,-51.3) (117.9,-55.4) (137.0,-47.8) (152.3,-38.9) (169.6,-23.1) (183.0,-10.0) (191.7,4.5) (197.4,23.4) (200.6,44.8) (196.0,56.6) (187.5,65.0) (170.0,60.2)

Rim behind y 205 (west) and y 91 (east) is hidden by mountains; close it with [C]: west (-290,240) (-285,290) (-262,340) (-215,385) (-140,430) (0,440) (140,435) (225,420) (285,350) (305,270) (300,190) (275,130). The island is an irregular angular shield, about 422 m wide at y 0, about 590 m at y 250, 570 m long. Rock shelf outside the grey walls is 10 to 45 m wide on the west, 2 to 5 m lower than the paving.

### 1.2 Golden court wall (idealised, symmetric; overlay error under 12 px)
- Outer face, clockwise: (-61.4,-85.1) (-61.4,39.5) (-108.7,39.5) (-108.7,244.2) (108.7,244.2) (108.7,39.5) (61.4,39.5) (61.4,-85.1).
- Inner face: offset 5.6 m inward: lower court 111.6 x 124.6 m, upper court 206 x 193.5 m.
- The upper court splays slightly: inner half-width 103 at y 80, 112 at y 238 (use the splay for shot 3).
- North-west wing wall: face on y 251 from x -256 to -109, with its gate x -206 to -176, door x -196 to -185. No matching north-east wing.
- Gate pavilions sit astride the side walls: lower pair centred (+-58.6,-6), length 24 m in y (-18 to 6); upper pair centred (+-106,130), y 115 to 145.
- Main gatehouse centred (0,-82).
- Boulders (violet, 2 to 4 m, one irregular row, half buried) along the outer foot of: south wall except the gate and terrace corners; both shoulder walls (y 36 to 39); east shoulder merges into the lake edge.

### 1.3 Court floor
- Large irregular pale slabs 6 to 12 m, hairline dark joints 0.08 m, broken and incomplete, a few cracks. No grid.
- Red lines are flush inlay. Broad bands: N-S x -2.6..2.6 from the gate (y -74) to the dais (y -21) and from the dais to the stair foot (y 67); E-W y -2.9..2.5 from both side gates (x +-54) to the dais (x +-16).
- Thin lines 0.75 m wide [M]:
  - x = +-36.4 from y -61 to 82, broken only by the E-W band.
  - North inner: (+-5.1,72) -> (+-5.1,30.7) -> (+-20,30.7) -> altar; altar (+-20,27) -> (+-20,6.8) -> (+-54,6.8).
  - South inner: (+-6.2,-61) -> (+-6.2,-28.3) -> (+-20.3,-28.3); altar (+-20.3,-31) -> (+-20.3,-7.2) -> (+-54,-7.2).
  - Cross ties at y 51.5: x -58 to -36.4 (west); x 43 to 56 (east).
  - Pyramid frame: (26.4,-53) (45.2,-53) (45.3,-34.5) (26,-34.5), 1.2 m wide; tie from the frame's south side to y -61 at x 36.4.
  - Blue square (sunken pool or slab, pale grey-blue, red rim 1.2 m): (31.7,44.3) to (42.3,59.6). No western twin.
- Small altars (black box 2.9 x 2.2 x 1.9 m with an inset red panel, flared red tray on top, two or three black prongs to 4.3 m): (-20.2,27) (20,27) (-20.2,-31) (20.4,-31).
- Red lattice pyramid: base 12 x 12.2 m, x 29.6..41.6, y -49.8..-37.6; height 6.0; top 7.3 m square, open, dark well with a pale glass sheet 0.5 m below the rim. Red members 0.5 m; each face has 1 double central upright and 2 horizontals (3 rows x 2 panels), dark glass between, corner posts 0.6 m.

### 1.4 Dais and kirin block
- Tier 1: base 31.6 x 42.8 (x +-15.8, y +-21.4), 5 risers of 0.5 m on all sides, top 24.6 x 36 at z 2.45. Stairs centred on S, W, E: 5.0 m clear between white cheek blocks 0.9 m wide; the side ones are 5.5 m wide with sloping rails.
- Tier 2: 18 x 29.4, z 2.45 to 5.1, two courses with a dark reveal.
- Block (black-green bronze): NOT centred on the dais: foot x +-4.9, y -10.4..0, z 5.1 to 9.4 [M, depth +-1.5 m]; kirin's front paws at y about -9; heavy top slab 0.7 m, recessed panel with relief, moulded foot.

### 1.5 South: phoenix terrace
- Floor z 0, rough warm grey-mauve. Parapet: pale coping 1.6 m wide at z 1.5, polylines `terrace_parapet_W/E` above. West has TWO setbacks, east ONE: keep the asymmetry.
- Retaining wall below the coping 8 to 14 m of grey rendered masonry with vertical stains, then rock.
- Stair to the void: x -5.5..5.5, starts y -129, going south, falls 0.5 m per m, white-grey treads, white cheek walls 1.6 m with square posts 2 m high; the picture's edge cuts it at y -146. End it broken 4 to 6 m further on [C].
- Two black pillar lamps with white cube caps at (+-7.8,-124), 5.5 m high.
- Red ellipse ring: centre (0,-106.4), semi-axes 23.6 (x) and 17.7 (y) at the outer edge, 1.3 m wide.
- Red lines: E-W triple at y -103.9 (0.9), -107.2 (1.8 broad), -109.9 (0.9), x +-26.5 to the altar's side stairs; N-S triple x -4.1, 0 (broad 2.8), 4.3 from the altar stair to y -127; pairs x +-29.3 and +-31.3 between the two obelisks of each side.
- Obelisks (4), black: SW (-29.9,-110), SE (29.9,-110), NW (-28.9,-87), NE (29.2,-87) (centres). Plinth 7.0 x 7.0 x 1.2 with bevel; shaft 6.0 to 3.8 m square, z 1.2 to 6.1; slightly projecting lid 4.3 m, stepped cap 3.4 x 3.4 to z 7.5. Each face: one red frame line under the lid and 3 thin (0.35 m) red ribs converging with the taper, stopping 0.4 m above the plinth. The two northern ones carry small gilt flame horns at the cap's sides.

### 1.6 West: dry garden and retaining walls
- Wall coping polylines W1 to W8 above. Coping 1.8 to 2.4 m wide, near white, z 1; walls vertical, planar, cool grey with rust and damp streaks; faces drop 6 m to the inner ground on the inside, 8 to 14 m outside. Every corner is sharp: nothing curves.
- Inner ground: cracked beige-mauve strata plates with 2 to 6 m ledges; a canyon (polylines `canyon_edge_*`), 8 to 12 m deep with brown vertical walls.
- Path (`path_*_edge`): white crazy paving, 16 m wide by painting, running from the north-west gate to (-185,145), to (-173,66), to (-121,0), then east to the west side gate. Side branch from the bastion stair (-193,143) and a patch of paving east of the small wall at (-130..-100, 125..150).
- NW bastion: walls W3, W4, with a stair (9 treads, 7 m wide) between two square piers at (-215,185) and (-205,155).
- Tan crags: twin peak A apex (-272,205,37), B (-261,215,43), base 55 m wide; single crag apex (-154,215,15), base 35 m. Sandy ochre, columnar, rounded tops. Low 5 to 8 m boulders in pit W7 (two mounds) and along W6.

### 1.7 East: river, lake, beach, pavilions
- River centreline (x, y, z, width): (169.2,376.0,43.2,17.2) (139.4,364.4,39.0,13.3) (121.2,353.2,35.0,10.7) (137.3,336.4,29.0,9.3) (165.8,327.5,25.9,6.4) (192.8,316.8,22.1,6.3) (214.1,303.1,17.2,11.7) (224.4,291.9,13.2,13.8) (210.8,279.3,8.7,13.5) (183.5,265.5,3.7,15.1) (163.7,245.4,0.0,15.8) (157.1,213.1,0.0,14.9) (167.7,189.9,0.0,13.0) (183.0,168.7,0.0,13.6) (189.7,144.7,0.0,15.0) (188.7,119.0,0.0,15.2) (177.6,99.8,0.0,16.4) (161.3,78.9,0.0,18.3) (147.0,66.2,0.0,21.2)
  Turquoise with fine white flow lines; rubble-stone banks 3 m wide in violet-grey; white rapids at the mouth.
- Fall: lip (184,350,115), foot (161,342,49), 6 m wide at the lip and 10 m at the foot; first metres curve outward; plume of white mist 25 m wide.
- Lake z -1: `lake_shore_ccw`. Beach: between the shore and `beach_outer`: thickness 8 m at the north horn, 30 m at (175..205, 20), tapering again to the south-west pavilion. Two or three pale ripple contours parallel to the sand, 4 to 10 m out.
- P1 north pavilion: two storeys, rectangular, deck 13 (x) x 25 (y), south-west pile (135,74.4); deck z 7, lower eave 12, upper eave 17.5, ridge 22, ridge axis N-S, one gable facing south; covered bridge west to the court wall at y 95, 7 m wide.
- P2 middle pavilion: single storey, chamfered/octagonal deck about 14 m across centred (91,-14), deck z 6.5, eave 10.5, small flat cap with four upturned horns z 13, finial 18.4. Bridge 6 m wide, y -21..-15, from the court wall (67) to (84), red rail each side.
- P3 south pavilion: square, 8 x 6 m, south-west pile (88.7,-58.6), deck z 5, eave 10.4, top 13, finial 16.3; ladder on its west side; stands at the tip of the beach.
- All: vermilion posts and rails, blue-black tile, pale hip lines ending in long white upturned horns.
- South-east marsh: reeds with ochre heads in clumps 3 to 5 m tall by painting, dark teal shrubs, thick to the rim. North-east bank: umbrella pines and shrubs; grass olive-ochre strips.

### 1.8 North
| Element | x | y | top z | base span x |
|---|---|---|---|---|
| W massif main (round head, 2.5 times taller than wide) | -169 | 330 | 164 | -200..-135 |
| W second | -203 | 330 | 130 | -217..-188 |
| W right | -126 | 320 | 130 | -148..-103 |
| W left | -248 | 300 | 97 | -270..-227 |
| W far left | -265 | 280 | 58 | -280..-258 |
| E fall left peak | 172 | 360 | 154 | 142..186 |
| E fall right peak | 206 | 350 | 147 | 180..239 |
| E shoulder | 233 | 335 | 115 | 214..275 |
| E needle | 267 | 235 | 85 | 232..300 |
| E needle shoulder | 276 | 215 | 45 | 267..285 |
| E lowest | 263 | 150 | 32 | 238..282 |

- Great wall: face y 419, x -132..157 visible (runs into the mountains at both ends), foot z 58, top 110, projecting parapet band 98.6 to 110 with a row of small square loops every 5 m and rounded merlons 2 m every 4.5 m. Colour dark olive-umber, one value above the forest.
- Two towers centred x -57 and 53: battered, 25 m wide at the top (z 112), about 48 m at the foot; three square windows near the top; hipped tile roof, eave z 115, half-width 17, ridge 126 with two end horns.
- Forest between y 245 and 419: near-black cypress spires 12 to 25 m, thickest against the wall foot and left of the palace; round dark-teal canopies below; scattered violet boulders and pale fallen trunks.

## 2. Golden palace

Axis (0,149). Square plan. Hp = 155 m (ground to finial tip of painting 3). Values are the mean of the readings from 2 and 3, which agree within 12 percent up the whole tower.

| Part | eave half-width m (/Hp) | eave z m (/Hp) | top half-width m | top z m (/Hp) | corner tip e, z |
|---|---|---|---|---|---|
| Mound | 90 foot (.58) | 0 | 48 | 20.5 (.13) | |
| Red colonnade | 46 (.30) | 20.5 | 46 | 24 (.155) | |
| R1 main roof | 49.8 (.32) | 25.0 (.16) | 30.0 (.19) | 41.5 (.27) | horn 74, 55 |
| red-gold dentil band | 30.5 | 41.5 | 30.5 | 46 (.30) | |
| R2 | 33.0 (.21) | 46.5 (.30) | 16.5 (.106) | 60 (.39) | 36, 48.5 (meets the upper volute) |
| R3 | 19.0 (.12) | 63 (.41) | 10.5 (.068) | 71 (.46) | 24.6, 67.7 |
| shaft S3 | 10.5 -> 8.8 | 71 | | 80.5 (.52) | |
| R4 | 12.0 (.077) | 83 (.535) | 7.8 (.05) | 88.5 (.57) | 16.2, 86.2 |
| shaft S4 | 7.8 -> 6.5 | 88.5 | | 101 (.65) | |
| R5 | 9.0 (.058) | 103 (.665) | 5.8 (.037) | 108 (.70) | 13.7, 106.3 |
| shaft S5 (longest) | 5.8 -> 4.5 | 108 | | 126.7 (.82) | |
| R6 ring, with 4 small needles | 5.2 (.034) | 128 (.826) | 4.6 | 131 | 10.3, 129.6; needle top z 138.5 |
| lantern | 4.0 | 131 | 4.0 | 135 | frieze with a wave motif |
| R7 | 5.2 | 136 (.877) | 4.0 | 138 | 7.8, 138 |
| R8 cap | 4.5 | 141 (.91) | 2.4 | 143.2 | 8.0, 143 |
| crescent horns | 0 | low 145.5 | tips +-4.9 | 151 | |
| needle | r 0.5 -> 0.1 | 145.5 | | 154.5 (shot 3) or 184 (default) | bead at 60 percent |

Half-widths are to the middle of a side; corners add the upturn. Every shaft tapers 14 to 22 percent per stage with four raised gold corner ribs (0.6 m, ringed by a collar 1.5 m above the roof) and vertical plank ribs every 0.9 m; there are no windows.

**Half-profile polylines (r,z), middle of a side.** Strongly concave: at mid-run the surface is at 30 percent of the rise, not 50.
- **R1 main (lowest)**: (30.0,41.5) (31.6,38.5) (34.6,34.7) (38.1,31.4) (41.9,29.1) (45.8,27.0) (49.8,25.0)  corner = horn blade (below)
- **R2**: (16.5,60.0) (18.6,55.8) (22.1,51.9) (25.9,49.5) (30.4,47.4) (33.0,46.5)  corner tip on the diagonal (36.0,48.5)
- **R3**: (10.5,71.0) (11.6,68.5) (13.4,66.2) (15.3,64.8) (17.6,63.6) (19.0,63.0)  corner tip on the diagonal (24.6,67.7)
- **R4**: (7.8,88.5) (8.3,86.8) (9.2,85.2) (10.2,84.2) (11.3,83.4) (12.0,83.0)  corner tip on the diagonal (16.2,86.2)
- **R5**: (5.8,108.0) (6.2,106.5) (6.9,105.0) (7.6,104.1) (8.5,103.3) (9.0,103.0)  corner tip on the diagonal (13.7,106.3)
- **R6 ring**: (4.6,131.0) (4.7,130.1) (4.8,129.2) (4.9,128.7) (5.1,128.2) (5.2,128.0)  corner tip on the diagonal (10.3,129.6)
- **R7**: (4.0,138.0) (4.2,137.4) (4.4,136.8) (4.7,136.4) (5.0,136.1) (5.2,136.0)  corner tip on the diagonal (7.8,138.0)
- **R8 cap**: (2.4,143.2) (2.7,142.5) (3.1,141.9) (3.6,141.5) (4.2,141.2) (4.5,141.0)  corner tip on the diagonal (8.0,143.0)

Rules: eaves are straight across the middle 70 percent, then rise; the corner tip projects 25 to 35 percent of the eave half-width beyond it (R3 to R8) and rises by the same amount as it projects x 0.8. Hip ridge rolls 1.2 m (R1) to 0.4 m (R8) thick, brighter than the field. Tile is ribbed: half-round battens every 1.3 m on R1 (76 per side), 1.1 on R2, 0.8 above; round end caps catch light as a dotted line. Fascia 1.2 m, dark soffit.

**Dormer gables** (south side certainly; repeat on all four [C]):
- R1: apex (0, z 39.5), foot half-width 13.7 at z 27, gable plane at 42 m from the axis; concave barge boards 1.1 m, points curl up 0.6 m; dark recessed triangle with 2 horizontal slats and a lozenge; leaf-shaped finial to z 44 (4.5 m).
- R2: apex z 58.5, foot half-width 9.7 at z 48.8, plane at 28 m; finial to z 61.
- Side elevation of 2: barge curve offsets from apex (0,0) (4,-4.2) (13,-14) (27,-29) (41,-41) (55,-50) in px of painting 2 (0.265 m each).

**Colonnade and door**: 17 red square posts at 5.4 m, 1.1 m thick, z 20.5 to 24, black behind; each foot buried in the boulders. Red door band: frame 4.3 m wide, z 15 to 20 at y 97, bright vermilion door set in the mound directly above the stair, below the colonnade.

**Stair**: foot (x +-4.9, y 67.5, z 0), head (x +-4.3, y 95, z 15); slope 28.6 deg; grey-green treads, two steel-blue cheek beams 0.9 m proud 0.5 m.

**Mound**: footprint (x,y): (-93,117) (-72,95) (-45,82) (-17,72.5) (22,77.5) (50,86) (75,98) (87,119) (92,150) (85,185) (60,212) (0,222) (-60,212) (-88,180). Profile south: z 0 at 77, 9 at 88, 16 at 97, 20.5 at 103. Made of tall, vertical, cleft violet blocks 3 to 8 m wide and 6 to 14 m high, packed like organ pipes, tumbling into 1 to 3 m loose rocks at the foot. East side in black-blue shadow.

### Horn blades and S-brackets (in the vertical DIAGONAL plane of each corner; e = distance along x = along y from the axis, true radius = 1.414 e)
Traced from painting 3; (e,z) in metres. Divide by 155 for fractions.
- Horn upper edge, tip to root: (74.6,55.3) (73.3,51.0) (71.0,45.9) (68.5,40.8) (65.2,35.8) (61.6,32.4) (58.2,30.1)
- Horn lower edge, tip to root: (74.6,55.3) (72.9,48.2) (70.4,41.7) (67.5,36.4) (64.0,31.6) (60.6,28.4) (56.5,25.9) (51.3,24.2)
- So the horn dips BELOW the eave line before rising 30 m; depth 5 m at the root, 3 m at mid-length, needle-sharp tip. Section: bevelled wedge 2.4 m wide at the root with a bright upper-inner bevel. Painting 2 gives a slightly smaller tip (70,46): 72,52 is a safe mean.
- Lower volute: centre (55.1,31.7), radius 3.2, 1.5 turns, sits on the horn's root, opens to the inside.
- Post outer edge: (51.9,30.9) (50.0,32.8) (48.3,36.0) (47.4,40.6) (47.2,45.4) (47.0,49.0) (45.7,51.2) (43.5,51.5) (41.5,50.6)
- Post inner edge and underside of the arm: (47.0,28.2) (44.8,32.7) (43.5,37.3) (43.0,43.3) (42.2,45.6) (38.1,44.2) (34.5,45.0): the post is 4 to 5 m wide and leaves a clear opening against R1.
- Upper volute: centre (38.1,50.7), radius 3.6, 1.5 turns.
- S-bend outer edge up to the needle tip: (38.8,54.8) (43.7,57.4) (45.0,59.6) (45.2,63.3) (45.2,65.7) (43.7,66.7) (38.1,66.8) (36.8,68.1) (36.5,71.8) (36.5,89.2) (36.3,109.6)
- S-bend inner edge back down: (36.3,109.6) (35.6,89.1) (35.2,71.6) (34.9,65.3) (35.8,63.2) (40.4,63.0) (41.5,61.4) (40.4,59.5) (37.0,57.2) (34.0,53.9) (32.1,49.8) (32.4,46.5) (34.5,45.0)
- The upper hook has SQUARE shoulders (two nearly right-angled corners, radius 1 m), the lower part is round: keep that change of character.
- Plate 2.6 m thick at the post, 2.0 at the S, flat faces with a crisp chamfer; needle 1.3 m square at z 70 with a collar at z 88, 0.2 at the tip. Needle height 43 m = 0.28 Hp, taller than R5.
- The four are identical. The rear pair appears inside and above the front pair in both paintings; do not shrink it by hand.

## 3. Gatehouse, towers, small gates, walls

### 3.1 Main gatehouse (centre (0,-82); r,z of half elevation)
- Body: battered block, foot half-width 16.5 at z 0 (south face y -88.4), plinth step at z 2 (15.0), top half-width 13.1 at z 9.6; gold plaster, darker vertical bay in the middle.
- Doorway: reveal x -5.6..5.7, two-leaf red lattice door 6.9 wide, z 0.9 to 8.6, 2 x 4 panels, black behind, red head beam; pale threshold ramp.
- Lower roof: eave half-width 14.3, z 12.2, tips (15.8,13.5); rises to half-width 11.4 at z 14 under the gallery.
- Gallery: red rail x +-11.3, z 12.8 to 14.7, 9 bays, two horizontal rails, dark void behind.
- Upper roof: eave half-width 12.4, z 17.3, tips (15.0,18.6); ridge half-length 9.9 at z 19.9; finial horns at both ridge ends to z 23.4, curving inward at the foot. Half-profile (from the tip): (15.0,18.6) (13.6,17.7) (12.4,17.3) (11.2,17.8) (10.4,18.8) (9.9,19.9).
- Depth 16.3 (y -90.3 to -74 at the lower eave).
- Painting 2 profile check, half-widths px at 7.5 px/m: ridge 57 at py 819; upper eave 73 at 848, tip 103 at 836; lower eave 95 at 887, tip 123 at 874; body 92 at 903; door 27 wide each side, py 907 to 935.

### 3.2 Side gates (4) and north-west gate
- Side gates, ridge along the wall (y): body two battered buttresses either side of a dark passage, projecting 4 m into the court, foot 4.5 m wide; lower skirt roof z 9 to 11, upper gable-and-hip roof eave 12.9, ridge 19, end horn 20; length 24 at the foot, 17 at the ridge; gable (dark triangle, 4 m high) faces south. The wall ridge runs into them at z 11.
- NW gate: body x -206..-176, 9.5 high; door 11 x 8.5; roof eave z 15, ridge 19.9, ridge length 21, finials 22.9.

### 3.3 Golden wall section (width x height)
(0,0) (5.6,0) (5.6,8.6) (7.0,9.5) (2.8,11.2) (-1.4,9.5) (0,8.6): vertical gold plaster, dark cornice 1.2 m under the eave, tile slopes with 0.35 m half-round tiles at 0.9 m, one pale ridge roll 0.6 m. Corners lift in a small horn 1.6 m. Shoulder and north walls 1.5 m higher (ridge 12.7) [M].

### 3.4 SILHOUETTE_2 collection (only for the front view)
Corner tower (2 at (+-66.5,-81), base z -4.7; 2 smaller-looking far ones at (+-169,10), base z -19.5; all four the same size). Yaw 33 deg outward so an edge faces the viewer. Heights above the base:
- shaft 13.6 m square at the foot, 11.6 at z 14.0, battered; vertical plank framing with two crossed double beams at 2/3 height.
- flared corbel z 14.0 to 15.8, from 11.6 to 17.5 m, 9 inclined struts per side;
- balcony deck 17.5 m, rail 1.5 m with block posts;
- lantern 11.5 m square, z 15.8 to 21;
- roof eave 17 m square at z 21, tips 21 m at z 23.7; ridge 8.4 m long at z 25.6 swinging up at both ends to beaked horns 34 and 31; three plain needles between them.
- Wing walls: ridge from (66.5,-81,3.9) to (169,10,-6.5), section as 3.3, mirrored.
Skyline behind the wall (x at y; z before any offset):
| Object | x | y | width | base z | top z |
|---|---|---|---|---|---|
| Pagoda, 4 roofs of width 14.5 to 16 plus ringed spire (spire 30 percent) | 71 | 45 | 15.8 | 14 | 53 |
| Broken granite obelisk, rough reddish edges, wider lower third | -71.5 | 25 | 11.6 / 5.7 top | 12.7 | 49.5 |
| Brown cleft crag | -49 | 35 | 22 to 30 | 13 | 35 |
| Red lattice pyramid | 35 | -35 | 21.8 / 5 top | 8.7 | 19.4 |
| Low hall + needle | 85 | 35 | 17 | 13 | 18 / 27 |
| Kiosk with ball spire | -88 | 35 | 11.5 | 12 | 25 |
| Dark spire tower with 3 crown rings | -128 | 25 | 8 | 4 | 37 |
| Blunt obelisk | 126 | 5 | 11.8 / 7 top | 3.4 | 27 |
| Stump obelisk, gable hall | -145, -132 | 5 | 6, 16 | 0 | 7.4, 8 |
| Small stupa | 145 | 15 | 6 | 1 | 12 |

## 4. Underside

Silhouette seen from the front, (x,z), left to right [M]; depths assumed 304 m at the tips, 345 m at the centre:
(-191,-27) (-180,-42) (-176,-43) (-170,-54) (-166,-51) (-155,-73) (-153,-64) (-150,-66) (-149,-62) (-143,-60) (-138,-71) (-129,-88) (-121,-94) (-114,-104) (-107,-100) (-106,-92) (-97,-89) (-93,-96) (-82,-106) (-75,-122) (-61,-136) (-54,-129) (-46,-118) (-38,-126) (-33,-138) (-24,-146) (-20,-145) (-9,-155) (2,-165) (14,-156) (33,-137) (48,-119) (55,-115) (57,-123) (63,-128) (67,-137) (74,-130) (83,-116) (96,-103) (107,-95) (113,-101) (121,-111) (127,-103) (132,-88) (138,-78) (145,-75) (150,-67) (155,-58) (160,-56) (163,-62) (165,-54) (175,-39) (185,-27) (190,-21)
- One central apex at (2,-165); rim to apex is 634 px against a 1976 px width in painting 2 (0.32). Seven secondary teeth per profile. Side slope 40 to 45 deg, not vertical.
- Structure: about 22 big buttresses around the rim, each 22 to 40 m wide at the top, near-vertical for the upper 35 to 50 percent, then tapering to a chisel point; they overlap in 3 tiers. Front tier tips z -60 to -75, second -90 to -110, third -115 to -140, core -165. Dark gaps 5 to 15 m wide between them.
- Rim lip overhangs 3 to 6 m with lumpy tops (3 to 6 m), lit ochre on the upper edge only.
- Facets: primary planes 12 to 25 m, broken by elongated vertical facets 2 to 5 m wide and 6 to 15 m long; no fine noise. Two materials: warm grey-brown on faces turned to the viewer, blue-slate on faces turned right.
- Painting 3 from above: west cliffs brown with vertical columns, tips at 60 to 90 m below; east cliffs violet-black, vegetation hanging 5 m over the edge; three separate teeth on the east silhouette.
- Mist: one band across the right half at z -65 to -85, a second at -110 (left), opacity up to 0.5; the cloud sea starts at z -95.

## 5. Sculptures

### 5.1 Kirin (paintings 3 and 6). Height K = 14.2 m feet to antler tips
Seated upright like a guardian lion, strictly frontal and symmetric, facing south in the island set and facing the viewer in 6.
| Part | z/K | half-width/K |
|---|---|---|
| paws (4 to 5 claws, 0.13 K wide each, 0.09 K gap between) | 0 to .07 | .17 |
| forelegs: straight columns, scaled, 0.085 K thick | .07 to .36 | .16 outside |
| haunches bulging behind the forelegs | .02 to .27 | .195 |
| chest: 6 to 7 broad V-shaped belly plates | .20 to .47 | .11 |
| shoulders | .40 to .47 | .145 |
| shoulder flame blades, 2 per side, upswept | .37 to .62 | .19 |
| beard, chin | .50 to .54 | .04 |
| face: broad leonine muzzle, open scowl, heavy brows | .53 to .70 | .075 |
| mane spikes and ears: 4 per side, radiating | .60 to .78 | .18 |
| antlers: two main beams, 3 tines each, lyre shape, tips slightly in | .74 to 1.0 | .15 at .92 |
Surface: round-scaled neck, shoulders and legs (scale 0.03 K), polished ridges, dark cavities. Painting 3: near-black with cold white highlights, small red accent at the crown. Painting 6: olive-bronze with grey-green light.
Pedestal of 6: top slab .43 K wide, frieze with raised reliefs of running beasts, two-step foot .54 K wide, height .25 K, slate blue-black.
The acquired kirin model is usable only if it can be posed seated and frontal; a standing horse-like qilin fails items 9 and 28 of the checklist.

### 5.2 Phoenix altar (painting 3)
- Altar: tier 1 29.2 x 20.6 m (x +-14.6, y -119.1..-98.5), z 0 to 1.5, bevelled; tier 2 21.4 x 13.5, to z 2.6, with a red inlaid band 1.0 m wide running round tier 1 between the two, open at the stairs. South stair x +-4.4, y -121 to -113, 11 treads, black cheek beams with square heads; side stairs reach x +-18.9, 5.5 m wide, with a handrail beam.
- Top: red ring (outer 7.2 x 5.2 semi-axes, 1.3 wide) and four red arc segments in the corners. Hexagonal plinth in 2 steps, 9 then 6.5 m across, to z 3.6; silver edge line.
- Sculpture: a FLAT, frontal emblem, 19 m wide, 23.8 m high, about 5 m deep; like a crown of claws. Coordinates (x,z) above the plinth top, left half, mirror for the right:
- main feather outer edge: (-3.3,23.8) (-3.0,21.5) (-3.7,18.6) (-5.4,15.8) (-5.9,12.9) (-5.1,9.4)
- main feather inner edge: (-3.3,23.8) (-2.9,20.9) (-3.2,18.1) (-4.4,14.6) (-4.5,11.7) (-3.3,8.9) (-2.1,7.9)
- feather 2: (-6.3,18.3) (-7.1,15.2) (-7.0,12.9) (-6.0,10.0)
- feather 3: (-8.4,14.7) (-8.7,12.9) (-7.9,10.6) (-6.2,9.1)
- feather 4: (-9.5,10.6) (-8.9,8.9) (-7.1,6.3)
- belly outline: (-7.1,6.0) (-5.1,4.3) (-2.2,2.2) (-1.0,0.0) (0.0,0.0)
- head and crest: (0.3,15.3) (-0.3,12.9) (-1.4,10.8) (-0.7,9.8) (-0.1,10.6) (0.8,12.3)
- breast blade (bright red): (0.0,9.1) (-0.9,6.6) (0.0,4.3) (0.8,6.8)
- Head: slender hooked beak pointing LEFT (viewer's), one tall crest blade; the head rises only to 65 percent of the wing height, inside the lyre-shaped gap. Two main feathers curve in and up, almost touching: gap 6.6 m at the tips, 11.5 m at mid-height.
- Glossy lacquer: bright crimson on ridges and outer blades, black in the root and folds. Facets hard, no feather barbs.

### 5.3 Seated phoenix idol (painting 5). Hall coordinates, idol at y 15.75, axis x 4.5
Total height 5.5 m (feet z 2.5, crest 7.96), span 5.6 m. Crouching, talons gripping the block's front edge, knees wide, body upright, head bent forward with the beak on the breast, turned slightly to its left.
- crest tip (4.5,7.96); 5 to 7 upright flame plumes from z 6.6; eyes z 6.37 (small, red, angry brow); beak tip (4.64,5.64), 1 m long.
- breast armour: overlapping chevron plates, 5, from z 6.0 to 3.8, half-width 0.75 at z 5.7; waist (4.4,3.7) half-width 0.35.
- wings: shoulders (3.9,6.0) / (5.3,6.0); wrists up at (3.14,7.96) and (5.63,7.71), hooked; outer edge falls (2.4,7.0) (1.7,6.0) (1.33,4.7); 5 long primaries per wing ending z 2.8 to 4.6, sharp, slightly fanned inward; ruff of 4 short blades at each upper arm.
- knees (3.24,4.43) and (5.46,4.37); shins vertical to feet (3.6,2.53) and (5.0,2.53); 4 talons each 0.45 m.
- tail blades behind the block to (2.0,1.95) and (6.3,1.95).
- Surface: black stone or bronze, planes with cold blue-grey top light and thin glowing red lower edges.

## 6. Interiors (each in its own set; camera = origin at eye height, see section 0)

### 6.1 Painting 4: grotto pavilion
Directions: long axis u = (0.729, 0.685) (47 deg right of view; the galleries and giant beams follow it), short axis v = (-0.685, 0.729). z 0 = water.
- Pile feet [M]: pavilion front corner (-5.9,24.4); along u (-4.3,26.2) (-2.65,27.8); porch corners (-0.7,25.6) and (2.8,28.5); side back (-8.5,26.9). Bay 2.4 m, porch projects 2.9 and is 4.5 wide. Left gallery piles (-11.0,25.8) (-13.0,24.3) (-15.0,22.4): bay 2.6. Right gallery runs 20 m on to (17,48).
- Levels: tie beams z 0.9 and 1.9; deck 2.65 to 3.0; rail 3.8 (posts with rounded knobs, 2 rails); wall plate 5.35; brackets 6.25; lower eave 6.8; corner horns 8.3; upper wall band 8.0 to 9.0; upper eave 9.6; ridge 12.2, running from (-7.2,27) to (-0.2,32.7); ridge-end horn 14.9.
- Columns 0.42 m round, vermilion; piles 0.55 m. Walls: white plaster panels in red frames over lattice screens (4 leaves a bay); upper storey: 5 white panels a side, each with a bronze cloud plaque 0.6 of the panel.
- Roofs: dark olive-grey round tiles, pitch concave, 0.3 m tile; eave ends pale; hip ridges end in long thin horns 1.8 m. Upper roof: hip-and-gable, red triangular gable to the left; ridge carries 7 thin spikes and one golden 9-ring stupa finial 1.6 m high at the centre. Porch has its own cross gable (red triangle, bronze pendant), its ridge meeting the lower roof at right angles; two carved scroll brackets and a white lotus plaque over its opening.
- Galleries: gable tile roof ridge 7.0, eave 5.9; open sides with rail; piles every bay.
- Giant frame, along u from (-18.8,41.0): square columns 4.2 m thick, centres at t -1, 25, 59 m (unequal as painted); top of the last one z 40 with a mossy stone ball of 3.6 m; main beam z 28.7 to 33, 3 m deep, purple-black underside edge; arch braces spring from each column's capital block (z 22.8, 1.5 m step) and curve up toward the viewer across the picture (quarter ellipse, 3 m thick). Upper parts are cropped by the frame: columns must continue out of sight.
- Pierced panel under each beam, z 23.5 to 28.2, thickness 0.7, legs dropping to z 21.8 at the columns with stepped ends. Band centrelines (t along beam from column 1, z), left half; mirror about t 11.5:
  - scroll_A: (3.9,24.5) (3.5,25.7) (3.3,26.5) (3.7,27.3) (4.4,27.6) (4.8,27.3) (4.7,26.7) (4.2,26.3) (3.9,26.4)
  - scroll_B: (4.8,25.4) (4.9,26.2) (5.0,27.0) (5.5,27.6) (6.1,27.7) (6.6,27.4) (6.4,26.8) (5.8,26.5) (5.6,26.8)
  - loop_C: (6.4,25.4) (6.4,26.0) (6.8,26.6) (7.5,27.0) (8.2,26.8) (8.3,26.2)
  - hook_D: (6.8,27.4) (7.4,27.7) (8.2,27.7) (8.6,27.2) (8.5,26.4) (8.4,25.9) (8.8,25.4) (9.3,24.9) (9.3,24.3)
  - wave_E: (2.2,24.3) (3.6,24.3) (4.4,23.8) (5.0,23.7) (6.1,25.0) (7.2,25.6) (8.2,26.2)
  - tie_F: (4.0,25.0) (5.2,25.5) (6.4,25.5)
  - stem_G: (4.1,22.8) (4.6,23.9) (4.4,24.6) (3.9,24.8)
  - scroll_H: (4.1,23.0) (3.2,22.6) (2.5,22.8) (2.5,23.5) (3.0,24.1) (3.6,24.1) (3.6,23.6) (3.2,23.1) (2.9,23.2)
  - loop_I: (6.7,25.4) (7.6,25.6) (8.2,25.2) (8.4,24.5) (8.1,24.1) (7.4,24.0) (6.8,24.4) (6.6,25.1)
  - stem_J: (9.8,27.8) (9.9,27.2) (9.5,26.4) (9.7,25.6) (10.1,25.2) (10.2,24.5)
  - ladder_L: (11.1,27.9) (11.1,24.2)
  - ladder_R: (11.8,27.9) (11.8,24.1)
  - rung1: (11.1,27.4) (11.8,27.4)
  - rung2: (11.1,26.6) (11.8,26.6)
  - rung3: (11.1,26.0) (11.8,26.0)
  - rung4: (11.1,25.2) (11.8,25.3)
  - arm_L: (10.2,26.5) (10.6,27.3) (11.1,27.6)
  - foot_L: (10.6,25.1) (10.3,24.5) (10.6,24.1) (10.9,24.7) (10.6,25.1)
  - lower_edge: (2.0,21.8) (3.6,21.8) (4.1,22.4) (4.8,23.4) (6.8,23.5) (10.2,23.7) (14.0,23.9) (17.4,24.1) (18.2,23.4)
  - upper_edge: (3.3,28.2) (6.8,28.3) (10.2,28.5) (14.0,28.6) (18.2,28.7) (22.0,28.8)
  Band width 0.75 m, black-brown face, pale rose edge light on the lower side.
- Sand: white, shoreline (nearest point (-1.3,11.2)): (-9.5,17.5) (-7.8,14.6) (-8.3,13.0) (-5.5,11.9) (-1.3,11.2) (3.0,11.6) (5.5,13.2) (4.6,14.6) (8.5,16.8) (13.5,21) (16.5,27) (14,33) (9,36). Candle stands at (-1.2,10.2) (-5.6,11.6) (3.0,10.9) (7.3,14.4) (-9.9,16.0) (16.8,25.9) (17.5,31.4): 7 in all.
- Stream: upper fall px (2060..2110, 700..960), about 5 m wide 12 m high; S-bend; lower fall px (1700..1830, 1165..1255) into the pool at (15,36.5), 3.5 m wide.
- Cave: opening upper right px (1500..2000, 60..400) with green glow; second small gap px (780..1000, 150..290). Rock: rounded stacked blocks 2 to 6 m, blue-violet, glow-lit edges green.
- Foreground: dark reeds, broad-leaf plants, bulrushes along the two bottom corners up to px y 1380 left, 1360 right; sand visible in the middle.

### 6.2 Painting 5: phoenix hall
Nave between column rows x -1.2 and 10.4, centre 4.55; camera stands at x 0, near the left row. Bay 3.5 m. Column 0.75 m square, dark red.
- Clerestory: beam z 4.0 to 5.4; window strip z 5.8 to 6.65, vertical slats 0.12 m every 0.45, pale green; both sides; continuous on the left, interrupted by posts on the right.
- Ceiling: coffer lattice, red-brown bars 0.22 m, cells about 1.9 m; flat centre and sloping sides; a tie beam at y 12.5, z 8.8, x 3.0 to 7.8, with a cusped bracket at each end: right one (7.76,8.7) (8.2,8.5) (8.47,7.8) (8.9,7.75) (9.32,7.35), mirrored left. Behind it the lattice slopes down to the end wall. [? exact ceiling pitch]
- Aisles: left aisle raised 1 m: rough stone floor, stone pillars 0.7 m with corbel braces at 45 deg, block walls, 6-step stair with sloped cheek at y 6.5 to 9, red two-bar rail. Right aisle: dark panels, same rail.
- Carpet: x -0.75 to 10, y from before the camera to 12.5, vermilion, gold border 0.18 m.
- Web pattern: hub = pit centre (4.24,7.8). Radials, azimuth in deg from +x counter-clockwise (+y = idol): -121, -142, -168, 160, 125, 89, 36, 14, -20, -63, -95. Width 0.16 m, straight, running to the border. Rings at radii 2.2, 3.0, 3.8, 4.9, (6.3) m measured on the radials; between radials each segment sags toward the hub by 9 percent (concave), width 0.09 m. Colour pale pink, brushed, edges not perfectly sharp.
- Fire pit: outer rim corners (2.5,6.6) (4.7,6.8) (5.1,8.7) (2.8,8.25), i.e. about 2.3 x 1.9 m, slightly skewed as painted; 0.17 high, rim 0.3 wide, slate grey; red-brown inner walls, ember bed, black coals. Four stepped blocks (3 steps of 0.12 m; base 0.76 m square, top 0.45) at the corners, centres (2.7,6.35) (5.05,6.75) (2.8,8.6) (5.5,9.4).
- Smoke: ribbons (x from the pit centre, z, width), in the plane y 8.0, flat, translucent cream, denser low:
  - A (-.43,.1,.08) (-.43,.4,.08) (-.50,.7,.09) (-.65,1.0,.09) (-.71,1.3,.09) (-.59,1.5,.10) (-.41,1.7,.13) (-.45,2.0,.15) (-.63,2.2,.12) (-.74,2.4,.08) (-.66,2.7,.06) (-.56,3.0,.05)
  - B (-.18,.1,.15) (-.16,.4,.09) (-.19,.8,.12) (-.32,1.0,.17) (-.36,1.25,.09) (-.27,1.5,.05) (-.18,1.9,.02)
  - C (-.05,.1,.13) (-.03,.4,.08) (.02,.7,.10) (.10,1.0,.12) (-.01,1.2,.09) (-.05,1.4,.08) (.05,1.7,.08) (-.11,2.1,.05) (-.21,2.3,.04) (-.39,2.5,.03)
  - D (.11,.1,.12) (.23,.4,.09) (.36,.8,.17) (.30,1.0,.15) (.24,1.25,.09) (.36,1.4,.06) (.53,1.6,.13) (.60,1.9,.12) (.53,2.1,.12) (.37,2.35,.10) (.37,2.5,.12) (.53,2.7,.10) (.53,3.2,.06)
- Candle rows: left x -0.5, y 4.5, 5.7, 6.8, 8.05, 9.7, 11.2, 12.6 (7 visible); right x 8.8, y 7.8, 8.55, 9.25, 10.0, 10.8, 11.6, 12.5, 13.35, 14.05 (9 visible).
- Dais, black stone with red carpet tops: low platform front y 12.55, x 1.1 to 8.1, two steps z 0.31, 0.66 (left step corner at x 1.1); red stair x 2.9 to 6.0, 7 treads. Blocks: x 1.55..7.2 z to 1.1; 2.0..6.9 to 1.5; 2.35..6.5 to 1.95; seat 2.9..5.8 to 2.4. A red cloth 0.75 m wide falls down the middle between two slanting slabs.
- End wall y 18.55: gold oval halo centre (4.8,6.3), semi-axes 3.87 x 4.67, band 0.45 (gold in the lower two thirds, dark red above). Inside: concentric red rings centred (4.95,8.2): radii 1.03 to 1.42, 1.85 to 2.1, 2.45 to 2.7. Flame tongues border the halo from 8 to 4 o'clock over the top, 0.6 to 1.4 m long. Two fire murals: left x -0.97..1.4, z 0.6..6.3; right x 7.9..10.7, z 0.6..6.6: S-curved tongues, dark red outside, orange-yellow core at the foot.
- Two hanging pierced bronze screens with tassels at the lower corners: right one in the plane x 5.5, y 4.5 to 6.5, z 4.0 to 5.8; left one in the plane x 0.8, y 3.4 to 6.9, z 4.0 to 5.9. Use the 6.4 "centre panel" cut-outs stretched to this format (same motif family; not separately traced [?]).

### 6.3 Painting 6: hall looking at the kirin
- Nave columns x +-6.0 (faces +-5.6), 0.8 m round, stone foot 1.1 m square x 0.25; at y 5.4, 10.0, 14.7, 20.1 (bay 4.7). Aisle walls x +-9.2.
- Longitudinal beam: z 6.9 to 7.7 passing in front of the columns; above it black.
- Ceiling z 12.5: main beams along y at x 0, +-1.8, +-3.5, +-5.45; cross beams every 1.85; bars 0.22 m; each coffer has two inner steps. Ceiling edge x +-5.6 framed by a heavy beam.
- Valances between columns: z 5.6 to 6.85, gold-edged rectilinear lattice (square frets, a lozenge in the centre of each bay), ends dropping in a cusped bracket to z 5.0; a silk tassel at each end: cord from z 5.75, knot 5.4, skirt 5.25 to 4.65, 0.2 wide.
- Aisle wall, bottom up: panelled dado z 0 to 0.8 (raised cartouches), lattice doors 1.15 to 4.3 (interlocking squares, 5 leaves a bay), beam, pale relief panels 4.7 to 5.75 (long + short), beam, plaster frieze 6.0 to 6.9 with cloud-shaped strut silhouettes.
- Door opening y 20.1: x +-5.6, top z 12.45. Pierced black valance with gold edge: cut-outs in 6.4.
- Carpet x +-2.0, deep crimson, border 0.22 m with a running scroll in gold-red between two gold lines, ends at the threshold (y 20.4). Gold floor lines at x +-5.05. Floor: near-black polished boards along x joints 0.35 m.
- Candle stands x +-3.0 at y 4.2, 6.8, 10.1, 13.2, 17.1, 20.1; taller type: total 2.16, dish 1.75, ONE flat ring (radius 0.19) below the dish at 1.55, plain base radius 0.22.
- Outside (court floor 0.38 m lower; horizon px 1227): pedestal front y 64, kirin on the axis; red lines converge to (1130,1227); wall face about y 95 to 110 with a dark tile cap, two battered towers with three-tiered roofs at px x 975 and 1262, violet-grey pointed rocks at the wall's foot px y 1085 to 1220, cypress and one umbrella pine behind, a crag with a thin watch-tower at px (882,905).

### 6.4 Painting 7: throne hall
- Side walls x +-9.0 (on a red plinth 0.7 high projecting 0.4), columns 0.55 m at y 12.0, 16.7, 23.0, 28.9, 35, 41 (first four [M], bay about 6). End wall y 43.7.
- Windows between columns: sill z 1.85, head z 9.4, a silver-grey slab lintel 0.35 m, one pale jamb slab 0.5 m wide inside the far edge; two grey rails on the dado at z 1.0 and 1.35. Second red beam z 10.8 to 11.4 with a grey lower edge.
- Brackets: from each column at z 13.0 a red beam rises at about 40 deg to x +-7.4, z 16 with a short vertical end.
- Ceiling z 16.0, x +-7.35, square coffers 2.45 m, bars 0.3 m bright red, panels black-red, edge shadow inside.
- Black polished floor with mirror streaks of the windows; tiles 3 m, joints faint.
- Carpet x +-1.95 (gold edge 0.16), y from the camera to 35. Gold line pattern, width 0.09, coordinates (x,y); period 12.1 m = two units:
  - unit 1: edge point D0 (+-1.84,4.6), centre E0 (0,4.66), A (+-0.95,6.05), B (+-1.86,7.5), C (+-0.92,8.8), D1 (+-1.84,10.35), E1 (0,10.35). Lines: D0-A, E0-A, A-A', A-B, A-C, B-C, C-C', C-D1, C-E1, D1-E1-D1'.
  - unit 2: F (+-0.88,12.1), G (+-1.84,13.8), H (0,13.5), I (+-0.85,15.0), J (+-1.84,16.6), K (0,16.5). Lines: D1-F, E1-F, F-G, F-I, G-I, F-H, H-I, I-J, I-K, J-K-J'. No cross line at F or I.
- Outside the windows: teal cloud, jagged crags topped by thin needle towers, only in the lowest third of the panes.
- Candle stands x +-2.95, y 5.36 + 1.76 n, 17 a side, pale silver-gold; height 1.5; flames exactly at eye level so all flames form one horizontal line at px y 1240.
- Steps: 5 risers of 0.18 from y 36.5, x +-2.8 with sloping cheeks; dais z 0.9.
- Altar wall (z above floor): gold side panels x 5.1..8.95, z 1.5..6.8, each with a disc radius 1.55 centred (+-7.0,4.0): left = red disc in 3 rings with ivory glyph beads and a black-white toothed rim; right = red field, 5 gold dragons in a ring, grey rim. Red posts 0.5 m at x +-4.75 and +-3.15. Slatted gold strips x 3.4..4.4, 16 horizontal bars. Centre picture x +-2.9, z 1.5..6.2: ochre and white cloud bands, blue sea at the foot with one curling wave at the left, black sun centre (0,4.4) radius 0.72.
  Lintel z 6.9 to 7.5: black with gilt plates (centre one 4 m long with 5 studs, corner pieces fishtail-cut); blue-green carved corbels under it.
- Above: undulating red canopy board, lower edge silver: (x,z) (-9.0,8.75) (-7.4,9.5) (-5.2,8.65) (-4.0,9.0) (-2.9,10.4) (-2.3,10.8) (0,10.8), mirrored; board 0.9 m deep. Small gilt boat-shaped roof x +-2.35 at z 11.6, tips (+-3.4,13.3); gilt disc radius 0.45 at z 12.85.
- Brazier: black carved chest 2.5 wide, z 0.9..2.05, flame to z 3.8, thin double smoke line up to z 11.
- Hanging pierced screen at y 29.6: top z 15.9 (touches the ceiling), x +-9; centre panel bottom z 12.0, side legs bottom z 10.0.

**Fretwork cut-outs (openings in a plate; metal band between them 0.03 to 0.045 of the panel width; each opening has a 0.008 gold bevel on its lower-right edges).** Checked by overlay: `crops/ovf7.jpg`, `crops/ovf6.jpg`. Smooth every polygon with a closed spline; teardrops keep one point.
**p7_side_left (x/panel width 280, origin top-left, y down negative)**

- outline: (0.000,0.000) (1.000,0.000) (1.000,-0.604) (0.929,-0.575) (0.857,-0.593) (0.796,-0.639) (0.750,-0.714) (0.696,-0.786) (0.618,-0.839) (0.536,-0.868) (0.454,-0.893) (0.396,-0.939) (0.364,-1.000) (0.350,-1.064) (0.000,-1.064)
- teardrop_corner: (0.150,-0.043) (0.096,-0.071) (0.064,-0.132) (0.061,-0.214) (0.082,-0.286) (0.129,-0.350) (0.175,-0.404) (0.196,-0.357) (0.232,-0.268) (0.261,-0.179) (0.268,-0.107) (0.246,-0.061) (0.196,-0.039)
- left_edge_belly: (0.032,-0.279) (0.057,-0.339) (0.104,-0.400) (0.154,-0.454) (0.175,-0.511) (0.161,-0.571) (0.107,-0.614) (0.043,-0.632)
- sliver_over_D: (0.207,-0.582) (0.239,-0.661) (0.254,-0.750) (0.243,-0.839) (0.225,-0.768) (0.189,-0.711) (0.143,-0.679) (0.096,-0.664)
- D_corner: (0.029,-0.700) (0.096,-0.714) (0.154,-0.768) (0.182,-0.839) (0.168,-0.918) (0.118,-0.964) (0.061,-0.982) (0.029,-0.946)
- crescent_under_D: (0.239,-0.875) (0.232,-0.929) (0.189,-0.971) (0.136,-1.000) (0.214,-1.000) (0.261,-0.929) (0.268,-0.857)
- small_D: (0.250,-0.607) (0.275,-0.696) (0.296,-0.786) (0.321,-0.811) (0.368,-0.779) (0.389,-0.732) (0.368,-0.679) (0.321,-0.636)
- heart: (0.232,-0.429) (0.268,-0.382) (0.329,-0.371) (0.382,-0.400) (0.418,-0.454) (0.436,-0.554) (0.454,-0.643) (0.429,-0.696) (0.357,-0.643) (0.286,-0.589) (0.239,-0.525)
- arch: (0.236,-0.339) (0.286,-0.232) (0.332,-0.161) (0.393,-0.125) (0.439,-0.150) (0.457,-0.214) (0.439,-0.286) (0.404,-0.350) (0.339,-0.332) (0.275,-0.339)
- crescent_top: (0.300,-0.043) (0.375,-0.029) (0.454,-0.046) (0.489,-0.107) (0.446,-0.096) (0.393,-0.082) (0.321,-0.096)
- top_notch_L: (0.511,-0.036) (0.579,-0.036) (0.561,-0.107) (0.529,-0.161) (0.536,-0.089)
- top_flame: (0.625,-0.032) (0.604,-0.089) (0.604,-0.146) (0.646,-0.146) (0.650,-0.082)
- top_notch_R: (0.671,-0.036) (0.750,-0.036) (0.750,-0.125) (0.732,-0.171) (0.696,-0.154) (0.689,-0.089)
- crescent_top_R: (0.775,-0.143) (0.771,-0.082) (0.811,-0.039) (0.875,-0.032) (0.936,-0.054) (0.875,-0.079) (0.821,-0.107)
- arch_R: (0.839,-0.375) (0.807,-0.268) (0.811,-0.179) (0.857,-0.125) (0.911,-0.125) (0.954,-0.179) (0.968,-0.268) (0.964,-0.339) (0.893,-0.357)
- heart_R: (0.786,-0.571) (0.821,-0.482) (0.864,-0.418) (0.929,-0.389) (0.971,-0.411) (0.971,-0.525) (0.893,-0.529) (0.832,-0.546)
- big_oval_L: (0.446,-0.411) (0.461,-0.321) (0.511,-0.243) (0.571,-0.200) (0.582,-0.286) (0.618,-0.332) (0.554,-0.368) (0.518,-0.429) (0.511,-0.518) (0.536,-0.589) (0.493,-0.643) (0.461,-0.554)
- big_oval_R: (0.682,-0.196) (0.743,-0.214) (0.789,-0.268) (0.807,-0.375) (0.804,-0.464) (0.768,-0.554) (0.746,-0.482) (0.743,-0.411) (0.707,-0.357) (0.661,-0.329)
- centre_slit: (0.604,-0.186) (0.650,-0.186) (0.646,-0.268) (0.629,-0.311) (0.611,-0.261)
- bead1: (0.539,-0.429) (0.561,-0.382) (0.607,-0.364) (0.600,-0.411) (0.571,-0.421)
- bead2: (0.543,-0.571) (0.529,-0.500) (0.554,-0.446) (0.600,-0.436) (0.611,-0.482) (0.607,-0.554) (0.571,-0.571)
- foot1: (0.564,-0.607) (0.607,-0.593) (0.604,-0.732) (0.561,-0.786) (0.579,-0.696)
- foot2: (0.636,-0.589) (0.682,-0.611) (0.693,-0.679) (0.661,-0.732) (0.632,-0.750)
- foot3: (0.496,-0.696) (0.529,-0.643) (0.554,-0.654) (0.564,-0.732) (0.536,-0.779) (0.511,-0.768)

**p7_centre_left_half (x from axis, unit=346 panel width)**

- teardrop: (-0.384,-0.029) (-0.428,-0.043) (-0.460,-0.087) (-0.465,-0.145) (-0.451,-0.202) (-0.413,-0.246) (-0.358,-0.275) (-0.350,-0.217) (-0.321,-0.159) (-0.301,-0.101) (-0.312,-0.058) (-0.344,-0.035)
- edge_wedge: (-0.486,-0.182) (-0.451,-0.231) (-0.408,-0.275) (-0.370,-0.303) (-0.422,-0.332) (-0.486,-0.344)
- D_corner: (-0.486,-0.387) (-0.436,-0.396) (-0.399,-0.425) (-0.384,-0.471) (-0.402,-0.506) (-0.436,-0.526) (-0.486,-0.526)
- leaf1: (-0.408,-0.379) (-0.347,-0.344) (-0.312,-0.390) (-0.292,-0.442) (-0.306,-0.497) (-0.344,-0.526) (-0.384,-0.526) (-0.358,-0.477) (-0.361,-0.434)
- leaf2: (-0.277,-0.390) (-0.220,-0.402) (-0.182,-0.448) (-0.188,-0.491) (-0.211,-0.526) (-0.277,-0.526) (-0.257,-0.477) (-0.260,-0.425)
- leaf3: (-0.176,-0.410) (-0.133,-0.454) (-0.124,-0.491) (-0.139,-0.526) (-0.165,-0.526) (-0.156,-0.471)
- arch: (-0.321,-0.289) (-0.321,-0.217) (-0.292,-0.145) (-0.249,-0.095) (-0.205,-0.087) (-0.162,-0.116) (-0.150,-0.173) (-0.165,-0.269) (-0.220,-0.251) (-0.277,-0.260)
- heart: (-0.306,-0.324) (-0.277,-0.283) (-0.234,-0.269) (-0.182,-0.298) (-0.139,-0.355) (-0.118,-0.434) (-0.162,-0.405) (-0.220,-0.367) (-0.277,-0.355)
- crescent_top: (-0.280,-0.043) (-0.220,-0.026) (-0.156,-0.035) (-0.127,-0.078) (-0.124,-0.116) (-0.162,-0.078) (-0.205,-0.064) (-0.257,-0.072)
- top_notch: (-0.113,-0.026) (-0.035,-0.026) (-0.040,-0.087) (-0.090,-0.107) (-0.095,-0.058)
- apex_flame_half: (0.003,-0.026) (-0.014,-0.081) (0.003,-0.081)
- big_oval: (-0.046,-0.136) (-0.095,-0.159) (-0.130,-0.202) (-0.142,-0.260) (-0.124,-0.347) (-0.095,-0.419) (-0.066,-0.390) (-0.084,-0.318) (-0.078,-0.260) (-0.055,-0.231) (-0.017,-0.211)
- centre_slit_half: (-0.012,-0.118) (0.003,-0.118) (0.003,-0.197)
- bead1: (-0.061,-0.275) (-0.038,-0.249) (-0.012,-0.251) (-0.009,-0.269) (-0.038,-0.269)
- bead2: (-0.066,-0.318) (-0.032,-0.295) (-0.009,-0.309) (-0.023,-0.347) (-0.012,-0.376) (-0.046,-0.396) (-0.061,-0.361)
- foot1: (-0.046,-0.419) (-0.012,-0.405) (-0.012,-0.526) (-0.038,-0.506)
- foot2: (-0.084,-0.462) (-0.066,-0.442) (-0.055,-0.491) (-0.072,-0.526) (-0.092,-0.491)

**p6_door_left_half (x from axis, unit=662 opening width)**

- outline: (-0.500,0.000) (0.000,0.000) (0.000,-0.204) (-0.009,-0.187) (-0.021,-0.169) (-0.039,-0.168) (-0.062,-0.178) (-0.092,-0.192) (-0.130,-0.196) (-0.165,-0.189) (-0.187,-0.169) (-0.208,-0.145) (-0.233,-0.136) (-0.258,-0.139) (-0.281,-0.151) (-0.307,-0.177) (-0.331,-0.195) (-0.353,-0.198) (-0.364,-0.210) (-0.382,-0.237) (-0.409,-0.260) (-0.446,-0.275) (-0.464,-0.298) (-0.476,-0.319) (-0.500,-0.322)
- leaf_upper: (-0.412,-0.033) (-0.440,-0.023) (-0.465,-0.033) (-0.479,-0.059) (-0.477,-0.086) (-0.462,-0.106) (-0.440,-0.113) (-0.379,-0.113) (-0.326,-0.109) (-0.296,-0.101) (-0.273,-0.094) (-0.296,-0.071) (-0.319,-0.048) (-0.341,-0.044) (-0.364,-0.056) (-0.375,-0.056) (-0.387,-0.033) (-0.391,-0.048) (-0.409,-0.056) (-0.424,-0.048)
- leaf_lower: (-0.477,-0.166) (-0.470,-0.147) (-0.447,-0.133) (-0.409,-0.128) (-0.356,-0.133) (-0.311,-0.128) (-0.289,-0.119) (-0.296,-0.144) (-0.319,-0.169) (-0.341,-0.177) (-0.346,-0.160) (-0.364,-0.157) (-0.379,-0.169) (-0.382,-0.184) (-0.406,-0.196) (-0.440,-0.198) (-0.464,-0.187)
- wedge: (-0.482,-0.202) (-0.458,-0.215) (-0.427,-0.219) (-0.390,-0.207) (-0.397,-0.230) (-0.421,-0.245) (-0.452,-0.249) (-0.482,-0.245)
- tiny: (-0.486,-0.260) (-0.467,-0.263) (-0.482,-0.290)
- top_field: (-0.341,-0.020) (-0.258,-0.020) (-0.252,-0.041) (-0.236,-0.048) (-0.221,-0.033) (-0.221,-0.048) (-0.236,-0.066) (-0.258,-0.080) (-0.281,-0.071) (-0.304,-0.048)
- top_field2: (-0.210,-0.018) (-0.145,-0.015) (-0.171,-0.033) (-0.195,-0.056) (-0.205,-0.082) (-0.231,-0.083) (-0.210,-0.056) (-0.205,-0.033)
- lens: (-0.258,-0.109) (-0.240,-0.098) (-0.213,-0.097) (-0.193,-0.109) (-0.205,-0.119) (-0.236,-0.118)
- crescent_big: (-0.183,-0.086) (-0.175,-0.056) (-0.153,-0.036) (-0.115,-0.026) (-0.085,-0.030) (-0.115,-0.041) (-0.140,-0.060) (-0.148,-0.076) (-0.175,-0.095)
- arch: (-0.136,-0.091) (-0.134,-0.063) (-0.110,-0.048) (-0.077,-0.045) (-0.047,-0.060) (-0.032,-0.083) (-0.077,-0.082) (-0.115,-0.085)
- eye: (-0.131,-0.110) (-0.104,-0.098) (-0.069,-0.094) (-0.042,-0.103) (-0.042,-0.116) (-0.077,-0.124) (-0.107,-0.119)
- boat: (-0.134,-0.131) (-0.107,-0.139) (-0.069,-0.137) (-0.041,-0.128) (-0.033,-0.136) (-0.050,-0.154) (-0.085,-0.165) (-0.119,-0.157)
- crescent_low: (-0.145,-0.128) (-0.160,-0.142) (-0.157,-0.166) (-0.134,-0.175) (-0.095,-0.175) (-0.125,-0.169) (-0.144,-0.151)
- chip: (-0.183,-0.128) (-0.175,-0.116) (-0.165,-0.124) (-0.171,-0.147)
- slit: (-0.027,-0.103) (-0.020,-0.116) (-0.024,-0.128) (-0.030,-0.116)
- diamond_half: (0.000,-0.063) (-0.014,-0.094) (-0.008,-0.116) (-0.012,-0.133) (0.000,-0.156)
- top_field3: (-0.080,-0.018) (-0.024,-0.018) (-0.009,-0.048) (-0.021,-0.063) (-0.039,-0.041) (-0.062,-0.029)

  In the side panel mirror bead1 and bead2 about x 0.625. The right side panel is the mirror of the left.

### 6.5 Candle stand (4, 5, 7) lathe profile (r,z) m, total 1.5
(0.19,0) (0.19,0.03) (0.12,0.07) (0.06,0.09) (0.03,0.13) (0.027,0.55) (0.05,0.60) (0.04,0.63); cage of 4 to 6 flat ribs from (0.05,0.64) bulging to (0.15,0.78) back to (0.05,0.88); (0.04,0.93) (0.125,1.02) (0.115,1.04); candle r 0.031 z 1.02 to 1.26; flame r 0.034 z 1.29 to 1.50.

## 7. Colour and light

Patch averages from the originals (sRGB hex | linear RGB). They already contain the painted light: use the lit value as (albedo x key), not as albedo.
- **2**: moon bright #E6DAAF (0.791, 0.701, 0.429); moon maria #AFAB80 (0.429, 0.407, 0.216); moon haze rim #697F72 (0.141, 0.212, 0.168); sky, left middle #0B2330 (0.003, 0.017, 0.030); sky, corner blue #1B313B (0.011, 0.031, 0.044); sky, right low #235956 (0.017, 0.100, 0.093); aurora green #235546 (0.017, 0.091, 0.061); cloud light #4C7369 (0.072, 0.171, 0.141); cloud mid #32625B (0.032, 0.122, 0.105); roof tile lit #333423 (0.033, 0.034, 0.017); roof silhouette #212118 (0.015, 0.015, 0.009); rim gold edge #85784E (0.235, 0.188, 0.076); corner tower lit #60533B (0.117, 0.087, 0.044); wall shadow #0A0C0F (0.003, 0.004, 0.005); rock shadow #0B0F12 (0.003, 0.005, 0.006); rock face blue #182229 (0.009, 0.016, 0.022); rock brown lit #2F3130 (0.028, 0.031, 0.030); rock top lit #25251E (0.019, 0.019, 0.013); obelisk granite #4E4B3B (0.076, 0.070, 0.044); red pyramid in shade #312C27 (0.031, 0.025, 0.020)
- **3**: sky teal #2A888F (0.023, 0.246, 0.275); sky teal top #2A868E (0.023, 0.238, 0.270); aurora emerald #479B78 (0.063, 0.328, 0.188); aurora dark #2B6B58 (0.024, 0.147, 0.098); gold, brightest #BBAB64 (0.497, 0.407, 0.127); gold roof lit #AE9651 (0.423, 0.305, 0.082); gold roof mid #967B38 (0.305, 0.198, 0.040); gold shaft lit #8F7936 (0.275, 0.191, 0.037); gold bracket face #675B2C (0.136, 0.105, 0.025); gold plaster, lit #745F30 (0.175, 0.114, 0.030); gold gate body #695424 (0.141, 0.089, 0.018); gold plaster, shade #2E2B21 (0.027, 0.024, 0.015); roof tile wall #796C3A (0.191, 0.150, 0.042); court stone #CBC7BC (0.597, 0.571, 0.503); court warm #D2CFB9 (0.644, 0.624, 0.485); court stone shadow #6B7883 (0.147, 0.188, 0.227); court north cool #727D84 (0.168, 0.205, 0.231); red line band #973A39 (0.309, 0.042, 0.041); red line EW #9F4542 (0.347, 0.060, 0.054); violet rock, lit #3E5699 (0.048, 0.093, 0.319); violet boulder lit #4D577F (0.074, 0.095, 0.212); violet boulder mid #343D67 (0.034, 0.047, 0.136); violet boulder shadow #161A29 (0.008, 0.010, 0.022); forest dark #0A1414 (0.003, 0.007, 0.007); great wall #656647 (0.130, 0.133, 0.063); path white #B5AC8F (0.462, 0.413, 0.275); grey wall top #BDC5BB (0.509, 0.558, 0.497); grey wall lit #C3CAC0 (0.546, 0.591, 0.527); grey wall face #656C6C (0.130, 0.150, 0.150); dirt mauve #A89E95 (0.392, 0.342, 0.301); dirt olive #AAA890 (0.402, 0.392, 0.279); west rock lit #978F6C (0.309, 0.275, 0.150); west rock shadow #373D48 (0.038, 0.047, 0.065); river #449991 (0.058, 0.319, 0.283); river foam #E0F1ED (0.745, 0.880, 0.847); waterfall #6DAEA5 (0.153, 0.423, 0.376); lake deep #1D3843 (0.012, 0.040, 0.056); lake olive #2D4E4D (0.026, 0.076, 0.074); lake shallow #6F8C71 (0.159, 0.262, 0.165); beach #E7E7D5 (0.799, 0.799, 0.665); pav roof blue #273E51 (0.020, 0.048, 0.082); kirin black #22272B (0.016, 0.020, 0.024); dais stone #C7C7B8 (0.571, 0.571, 0.479); altar black #383642 (0.040, 0.037, 0.054); altar red #932F30 (0.292, 0.028, 0.030); phoenix red lit #8F2923 (0.275, 0.022, 0.017); phoenix red dark #0D0E11 (0.004, 0.004, 0.006); terrace floor #A49086 (0.371, 0.279, 0.238); cliff lit #626253 (0.122, 0.122, 0.087); cliff violet lit #2C3840 (0.025, 0.040, 0.051)
- **4**: grotto glow #7EC6B2 (0.209, 0.565, 0.445); glow mid #6BAF9A (0.147, 0.429, 0.323); back teal #38776E (0.040, 0.184, 0.156); grotto teal #2F605E (0.028, 0.117, 0.112); rock violet lit #26334F (0.019, 0.033, 0.078); rock violet mid #1A2137 (0.010, 0.015, 0.038); rock dark #172134 (0.009, 0.015, 0.034); giant column, lit #553029 (0.091, 0.030, 0.022); pillar red lit #4A2923 (0.068, 0.022, 0.017); beam red dark #18110E (0.009, 0.006, 0.004); pavilion red, lit #965041 (0.305, 0.080, 0.053); pavilion red, mid #2F1814 (0.028, 0.009, 0.007); roof tile #33332A (0.033, 0.033, 0.023); plaster white #574C3E (0.095, 0.072, 0.048); water brown #504227 (0.080, 0.054, 0.020); water dark #292922 (0.022, 0.022, 0.016); water gold glint #8B6D38 (0.258, 0.153, 0.040); sand lit #BDBBB1 (0.509, 0.497, 0.440); sand cool #D1CDBB (0.638, 0.610, 0.497); fall water #5E888E (0.112, 0.246, 0.270); stream #537A83 (0.087, 0.195, 0.227); candle flame #E4AF45 (0.776, 0.429, 0.060); plants #2B342E (0.024, 0.034, 0.027)
- **5**: carpet red lit #D43B2C (0.658, 0.044, 0.025); carpet red near #A82E1E (0.392, 0.027, 0.013); carpet red far #BB5446 (0.497, 0.089, 0.061); web pink #C37D71 (0.546, 0.205, 0.165); idol blue lit #2A3B49 (0.023, 0.044, 0.067); idol black #090D10 (0.003, 0.004, 0.005); halo gold bright #958153 (0.301, 0.220, 0.087); halo gold #594F34 (0.100, 0.078, 0.034); halo ring red #461B16 (0.061, 0.011, 0.008); mural flame #A34C2C (0.366, 0.072, 0.025); mural orange #A84929 (0.392, 0.067, 0.022); window green #54755F (0.089, 0.178, 0.114); light shaft #25352E (0.019, 0.036, 0.027); column red, lit #662A1F (0.133, 0.023, 0.014); beam lit #431F1D (0.056, 0.014, 0.012); coffer beam #211714 (0.015, 0.009, 0.007); coffer dark #1E1512 (0.013, 0.007, 0.006); stone col lit #333937 (0.033, 0.041, 0.038); stone dark #1B221D (0.011, 0.016, 0.012); gold border #694E32 (0.141, 0.076, 0.032); dais top red #A03E38 (0.352, 0.048, 0.040); dais black #1B282D (0.011, 0.021, 0.026); smoke #726965 (0.168, 0.141, 0.130)
- **6**: carpet far #833E50 (0.227, 0.048, 0.080); carpet red #3D1516 (0.047, 0.007, 0.008); carpet near #231011 (0.017, 0.005, 0.006); floor wood #080708 (0.002, 0.002, 0.002); floor sheen #292024 (0.022, 0.014, 0.018); column lit #4A241F (0.068, 0.018, 0.014); column dark #080603 (0.002, 0.002, 0.001); coffer beam #1E0D0E (0.013, 0.004, 0.004); coffer panel #100707 (0.005, 0.002, 0.002); fret gold #595739 (0.100, 0.095, 0.041); aurora green #48966A (0.065, 0.305, 0.144); aurora yellow #5A9978 (0.102, 0.319, 0.188); sky low #339086 (0.033, 0.279, 0.238); far wall #415F64 (0.053, 0.114, 0.127); rocks lit #3E5C71 (0.048, 0.107, 0.165); rocks #304655 (0.030, 0.061, 0.091); court stone #C4C6B9 (0.552, 0.565, 0.485); kirin mid #38473F (0.040, 0.063, 0.050); kirin lit #1D2728 (0.012, 0.020, 0.021); pedestal #243541 (0.018, 0.036, 0.053); flame #F5C058 (0.913, 0.527, 0.098)
- **7**: carpet red #711213 (0.165, 0.006, 0.007); carpet gold #855C2B (0.235, 0.107, 0.024); floor, window reflection #141C17 (0.007, 0.012, 0.009); column red #40120F (0.051, 0.006, 0.005); coffer beam #3F0F0C (0.050, 0.005, 0.004); coffer panel #1B0705 (0.011, 0.002, 0.002); sky green top #153528 (0.007, 0.036, 0.021); sky mid #296954 (0.022, 0.141, 0.089); sky teal low #377563 (0.038, 0.178, 0.125); sky bright #358861 (0.036, 0.246, 0.120); window jamb #274A3D (0.020, 0.068, 0.047); gold panel #998138 (0.319, 0.220, 0.040); disc red #652014 (0.130, 0.014, 0.007); pict white #B2B7B4 (0.445, 0.474, 0.456); pict sea #386E6A (0.040, 0.156, 0.144); pict gold #77642B (0.184, 0.127, 0.024); fire #B76B32 (0.474, 0.147, 0.032); fret gold #7F6039 (0.212, 0.117, 0.041); fret dark #1A150A (0.010, 0.007, 0.003); stand, lit #9A7F5C (0.323, 0.212, 0.107); stand silver #746E51 (0.175, 0.156, 0.082); candle wax #9C8E64 (0.332, 0.270, 0.127); flame #F3E48C (0.896, 0.776, 0.262)

**Value structure** (8-bit luma percentiles 2/10/25/50/75/90/98): 2: 6 12 29 61 109 175 225. 3: 16 31 56 87 117 162 210. 4: 6 11 19 37 65 113 187. 5: 2 6 12 30 67 87 135. 6: 1 2 6 14 28 68 142. 7: 2 4 7 15 37 77 127. Match these after tone mapping (view transform Standard, not a filmic roll-off).

**Light**
| Painting | Key | Fill | Notes |
|---|---|---|---|
| 2 | moon from behind (disc centre px (1149,645), radius 570 = 39.8 deg wide), warm cream (0.79,0.70,0.43); rims only | cool blue-teal from the upper right front, about 1/25 of the moon | halo to 1.13 R, yellow-green, fading by 1.25 R. Buildings are near black (luma 10 to 40) with 0.3 m gold rim lines; tower faces turned to the moon are warm brown |
| 3 | from the WEST, elevation 36 to 40 deg, neutral-warm white (1,0.96,0.86), hard: the pyramid's shadow falls due east, 8.2 m for 6 m height; the west wall shades a 15 m strip of the court | blue-violet sky (0.35,0.42,0.6), 1/4 to 1/5 | the only bright painting; shadows of paving are blue-grey #6B7883; east faces of violet rock almost black |
| 4 | green-teal glow through the roof hole (0.21,0.57,0.45), shafts slanting down-left at 55 to 60 deg | faint violet-blue | candles warm (0.78,0.43,0.06), reach about 1 m, golden glitter on the water at px (1330,1390) |
| 5 | green window shafts from both clerestories, crossing the nave downward at 30 to 35 deg | carpet looks self-lit vermilion; red bounce on the underside of everything | smoke luminous cream; floor falls off to black in the aisles |
| 6 | the doorway: teal daylight; floor sheen, front edges of columns | almost none; coffers fade to black toward the viewer | interior luma under 15 except column edges, carpet and flames |
| 7 | teal windows from both sides: thin grey-teal edges, floor mirror | dim red ambient | altar wall is the only warm lit area; candle glow radius 0.25 m |

**Sky**: teal-blue base with broad brushed emerald vortices. 3: two large spirals centred px (530,235) and (2010,150) plus a pair at the bottom corners (380,1400) and (2420,1230); star specks fewer than 60, tiny, clustered. 2: corners near-black blue, ragged clouds rim-lit on the side facing the moon, stars fewer than 40.
**Fog**: 3 none on the island (great wall only 10 percent veil). 2: mist per section 4. 4: teal haze behind the giant frame, extinction about 0.02 per m beyond 45 m. 5 and 7: only the shafts and smoke.
**Surface style**: flat gouache facets in 2 to 3 values per material, dark contour in creases, light line on convex edges. Low-frequency brush variation; no photographic noise, no glossy PBR except gold hips, phoenix lacquer and the floors of 6 and 7.

## 8. Checklist (most important first; pass = visible at 1600 px)

1. Palace is one unbroken gold pyramid: 2 big concave roofs, then 3 small ones on a tapering shaft; no dark storeys. Eave widths 100 : 66 : 38 : 24 : 18 (+-6).
2. Four horn blades at the lowest corners, dipping below the eave and rising 30 m; tip-to-tip width 1.45 to 1.5 times the eave.
3. Four S-brackets with two volutes, a square-shouldered hook and tall needles ending between R5 and the ring roof.
4. Court wall is a cross/T: narrow lower court, wide upper court, right-angled shoulders at y 39.5.
5. Violet boulder mound, wider than the roof, with one straight stair on the axis.
6. Painting 2: full moon concentric with the palace, radius 0.33 of the picture height, finial inside the disc.
7. Painting 2: island nearly fills the width (px 163 to 2139) with a single central lowest point at px (1161,1711).
8. Court empty and pale, with the red line drawing exactly as 1.3.
9. Kirin seated, frontal, dark, with antlers, on a square block on a three-level pale dais on the axis.
10. Phoenix altar: lyre of red-black claws on a black stepped altar in front of the gate, ring around it.
11. White crescent beach on the EAST side of a dark lake, thickest in the middle.
12. White angular retaining walls in the west with only straight segments and sharp corners.
13. Turquoise S-river from the waterfall to the lake, at least three bends.
14. Great dark wall with two battered towers across the back, its top just below the horizon line.
15. Ultramarine round-headed mountains, left group taller than the right, tops above the great wall.
16. Three red pavilions with blue-black roofs on stilts, two joined to the court wall by red bridges.
17. Gatehouse with two roofs, red gallery and red door, its ridge horns pointing up.
18. Four black truncated obelisks with red ribs at the corners of the terrace.
19. Red lattice pyramid at (35.6,-43.7), only on the east.
20. White zigzag path from the north-west gate to the west gate.
21. Gable dormers centred on R1 and R2, with leaf finials.
22. Roof surfaces visibly ribbed, with bright hip rolls and a dotted eave edge.
23. Underside in big tapering overlapping buttresses, flank slope 40 to 45 deg, brown and slate-blue facets.
24. Two corner towers with corbelled balconies and five roof spikes in painting 2; two more, lower and smaller, at the far left and right.
25. Painting 2 skyline: pagoda right of the palace, tall granite obelisk and brown crag left, red pyramid right.
26. Painting 3 key from the west, hard shadows to the east; camera level with shift, verticals upright.
27. Terrace parapet: two setbacks west, one east, diagonal cuts to the stair.
28. Kirin of 6: V-shaped belly plates, two shoulder flame blades a side, antlers lyre-shaped, head at 53 to 70 percent.
29. Painting 7: 6-wide red coffer grid, pierced screen of three panels with two legs, black sun over a white cloud on the axis.
30. Painting 7: flames on one horizontal line at eye level; carpet pattern alternates hexagon unit and X unit.
31. Painting 5: camera at the left third, vanishing point px (765,1125), idol right of it at px x 1120.
32. Painting 5: spider-web lines, 11 radials, concave rings, pale pink on vermilion.
33. Painting 5: oval gold halo with three red rings, flames around it, two fire murals.
34. Painting 5: idol crouches, beak on breast, wings folded down with raised wrists, red edges.
35. Painting 5: pit with 4 corner step blocks and 4 broad smoke ribbons in S-curves.
36. Painting 5: green slatted clerestory with crossing light shafts.
37. Painting 6: door frames sky, wall with two towers, kirin exactly on the axis; antler tips at px y 923.
38. Painting 6: gold-edged black valance with the pointed centre drop; side valances rectilinear with tassels.
39. Painting 6: six candle pairs, crimson carpet, dark polished boards, interior luma median about 14.
40. Painting 4: giant square red columns and arches crop the frame; pavilion no taller than 0.4 of them.
41. Painting 4: two-storey pavilion plus cross-gabled porch, galleries leaving left and right, all on piles with double tie beams.
42. Painting 4: interlace panels symmetrical about a ladder-like glyph.
43. Painting 4: upper fall, S-stream, lower fall on the right; green glow top right.
44. Painting 4: seven candle stands on a white scalloped shore, olive-brown water with golden glitter.
45. Four small black altars with red trays where thin red lines meet.
46. Sunken blue-grey square with a red rim at (37,52), no twin in the west.
47. Violet boulders along the outer foot of the golden wall.
48. 17 red posts under the main eave and a vermilion door above the stair.
49. Finial: crescent with a needle; ring roof with four small needles.
50. Dark cypress forest between the palace and the great wall; the palace silhouette stays clear of it by value.
51. Cliffs brown in the west, violet-black in the east, vegetation over the east rim.
52. Sky: teal with emerald spirals (3), near-black corners with moonlit clouds (2); few stars.
53. Luma percentiles within 15 percent of section 7.
54. No extra buildings, lanterns, trees or lawns inside the golden wall.

## 9. How far to trust this
- Overlay of the idealised model on 3 is within about 12 px for walls, palace, court lines and terrace, and about 10 to 20 px on 2 with the stated offsets (judged by eye on the overlays).
- Interior dimensions (columns, beams, stands, carpet edges, halo, web radials, shoreline, giant frame) were redrawn over paintings 4 to 7: `crops/chk4.jpg` to `crops/chk7.jpg`. After that check the candle rows and pit of 5, columns of 7 and frame columns of 4 were corrected; the overlay images show the values BEFORE correction.
- Everything behind y 240, the rim there, and the depth of mountains and great wall is chosen; only their image positions are measured.
- Heights inside 5 depend on assumed depths (idol 15.75, wall 18.55); positions in the picture are right, thickness in depth is not measurable.
- The four sides of the palace are assumed equal; only the south is painted.
- No render was made against this specification.
