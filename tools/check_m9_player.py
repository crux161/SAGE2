#!/usr/bin/env python3
"""Verify the M9 world field bus in the SDL3 player: clouds over a coast, the sea, a river, one meadow through calm, a blast, mist, storm, rain and snow."""
import argparse
import json
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--player", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()

failures: list[str] = []


def expect(ok: bool, message: str) -> None:
    if not ok:
        failures.append(message)


args.output.mkdir(parents=True, exist_ok=True)
names = [f"m9_{n}.ppm" for n in ("cliff", "cliff_off", "mirror", "mirror_only", "mirror_off", "lantern", "lantern_off", "clouds", "overcast", "sea_calm", "sea_storm", "sea_beach", "river", "river_wake", "river_wade", "pool_calm", "pool_wade", "pool_after", "pool_flood", "poured_before", "poured", "poured_after", "splash_before", "splash_early", "splash", "splash_late", "splash_after", "splash_blast", "banner_calm", "banner_body", "banner_after", "banner_blast", "banner_rested", "banner_wind", "banner_city", "calm", "fields_off", "blast", "scorched", "mist", "mist_parted", "mist_closed", "mist_alone", "mist_again", "mist_wake", "storm", "rain", "snow", "trail")]
result_json = args.output / "m9_player_result.json"
for stale in [result_json, *(args.output / n for n in names)]:
    stale.unlink(missing_ok=True)  # evidence must come from this run

res = subprocess.run([str(args.player), "--m9-self-test", "--capture-dir", str(args.output)], capture_output=True, text=True, check=False)
print(res.stdout)
if res.stderr:
    print(res.stderr)
if res.returncode != 0:
    raise SystemExit(f"M9 SDL3 player failed with exit {res.returncode}")

for name in names:
    path = args.output / name
    if not path.is_file() or path.stat().st_size < 1024:
        expect(False, f"missing or empty capture {name}")
        continue
    magic, size, depth, pixels = path.read_bytes().split(b"\n", 3)
    width, height = map(int, size.split())
    expect(magic == b"P6" and depth == b"255" and len(pixels) == width * height * 3, f"malformed capture {name}")
    sample = sorted(pixels[::97])
    expect(sample[len(sample) * 95 // 100] - sample[len(sample) * 5 // 100] >= 40, f"{name} is nearly flat")

data = json.loads(result_json.read_text())
steps = data["steps"]
wind, cost, blast, mist, storm, rain, snow = (steps[k] for k in ("probe_against_sample", "cost", "blast", "mist", "storm", "rain", "snow"))
expect(data["settle_timeouts"] == 0, f"{data['settle_timeouts']} times streaming did not go idle within its limit")
expect(data["validation_enabled"], "validation layers were not active, so 0 messages prove nothing")
expect(data["validation_errors"] == 0 and data["validation_warnings"] == 0, f"validation errors/warnings {data['validation_errors']}/{data['validation_warnings']}")

relief, bloom = steps["relief"], steps["bloom"]
relief_ms = relief["ms_with"] - relief["ms_without"]
expect(relief["rmse"] > 0.008 and relief["rmse"] > 4.0 * relief["again_rmse"], f"the relief of the rocks does not show: {relief}")
expect(0.0 < relief["ms_with"] and relief_ms < 0.5, f"the relief takes {relief_ms:.3f} ms")
expect(bloom["shining"] > 200, f"the lantern's paper does not shine: {bloom}")
expect(bloom["rmse"] > 4.0 * bloom["again_rmse"] and bloom["lighter"] > 2000, f"the lantern does not bloom: {bloom}")
expect(0.0 < bloom["ms_with"] < 1.0 and bloom["ms_without"] == 0.0, f"bloom takes {bloom['ms_with']:.3f} ms, and {bloom['ms_without']:.3f} when it is off")

streams = steps["streams"]
expect(streams["solved_at_the_river"] and not streams["solved_on_dry_land"], f"the water around the player is not solved where it is, or is where there is none: {streams}")
expect(streams["moved_rmse"] > 0.008, f"the river stands still: {streams['moved_rmse']:.4f}")
expect(streams["crate_went_m"] > 4.0 and streams["crate_off_m"] < 0.4 and streams["river_depth_m"] > 0.4, f"the river does not carry the crate: {streams}")
expect(streams["brown_wade"] > streams["brown_calm"] + 0.05 and streams["brown_after"] - streams["brown_calm"] < 0.5 * (streams["brown_wade"] - streams["brown_calm"]), f"whoever wades stirs up no mud, or it stays: {streams}")
expect(streams["brown_flood"] > streams["brown_calm"] + 0.15, f"a downpour does not cloud the river: {streams}")
expect(streams["poured_rmse"] > 5.0 * streams["dry_again_rmse"] and streams["ran_off_rmse"] > 3.0 * streams["dry_again_rmse"], f"poured water does not show, or does not run off: {streams}")

splash = steps["splashes"]
expect(splash["splash_rmse"] > 2.0 * splash["calm_rmse"], f"a crate that falls into the river throws up no water: {splash}")
expect(splash["after_rmse"] < 0.6 * splash["splash_rmse"], f"the water thrown up does not come down again: {splash}")
expect(splash["blast_rmse"] > 2.0 * splash["calm_rmse"], f"a blast in the river does not show: {splash}")
expect(splash["river_moves_from_above"] and not splash["solved_from_above"], f"parcels are solved with nobody near, or the river stopped: {splash}")

cloth = steps["banners"]
expect(cloth["asleep"] and cloth["awake"] and cloth["asleep_again"], f"cloth does not sleep in calm air, or does not wake in the wind: {cloth}")
expect(cloth["body_rmse"] > 2.0 * cloth["calm_rmse"] and cloth["after_body_rmse"] < 0.6 * cloth["body_rmse"], f"the curtain does not give way to what passes, or stays pushed aside: {cloth}")
expect(cloth["blast_rmse"] > 2.0 * cloth["calm_rmse"] and cloth["rested_rmse"] < 0.6 * cloth["blast_rmse"], f"a blast does not lift the curtain, or it does not fall back: {cloth}")
expect(cloth["flies_rmse"] > 1.4 * cloth["calm_rmse"], f"the curtain hangs still in the wind: {cloth}")

mirrors = steps["mirrors"]
expect(mirrors["at_water"] and mirrors["back"], f"calm water does not get its mirrored view: {mirrors}")
expect(not (mirrors["switched_off"] or mirrors["with_rays"] or mirrors["looking_up"]), f"the mirrored view is drawn where nobody sees it: {mirrors}")
expect(mirrors["likeness"] > 0.5 and mirrors["likeness"] > mirrors["likeness_off"] + 0.25, f"the water does not show what stands behind it: {mirrors}")
expect(mirrors["at_water_ms"] < 4.0, f"the mirrored view takes {mirrors['at_water_ms']:.2f} ms")

sea = steps["sea"]
expect(sea["solved_at_sea"] and not sea["solved_from_afar"], f"the waves are not solved where they are seen, or are where they are not: {sea}")
expect(sea["moved_rmse"] > 0.01, f"the sea stands still: {sea['moved_rmse']:.4f}")
expect(0.2 < sea["swing_calm"] < 1.5 and sea["swing_storm"] > 2.0 * sea["swing_calm"], f"the waves do not grow with the wind: {sea['swing_calm']:.2f} to {sea['swing_storm']:.2f} m")
expect(sea["white_storm"] > 0.004 and sea["white_storm"] > 3.0 * sea["white_calm"], f"no whitecaps in a gale: {sea['white_calm']:.4f} to {sea['white_storm']:.4f}")
expect(sea["under_red_to_green"] < 0.6, f"water does not take the red out of the light: {sea['under_red_to_green']:.2f}")

clouds = steps["clouds"]
# Which passes run, not how long they take: on MoltenVK their timestamps read about 0.01 ms. m9.clouds times whole submissions.
expect({p for p in clouds["passes_clouds"] if p.startswith("WorldCloud")} >= {"WorldCloudShadow", "WorldCloudSky", "WorldCloudDome", "WorldCloudView"}, "a cloud pass did not run")
expect(not any(p in clouds["passes_clear"] for p in ("WorldCloudShadow", "WorldCloudDome", "WorldCloudView")), "clouds are drawn under a clear sky")
expect(clouds["again_rmse"] < 0.01, f"two pictures of the same clear sky differ by {clouds['again_rmse']:.4f}, so the next lines mean nothing")
expect(clouds["clouds_rmse"] > 0.05 and clouds["drift_rmse"] > 0.02, f"clouds do not show or do not move: {clouds['clouds_rmse']:.4f}, {clouds['drift_rmse']:.4f}")
expect(clouds["hidden_rmse"] < 0.015, f"a sky set to clear still differs from one without clouds: {clouds['hidden_rmse']:.4f}")
expect(clouds["land_shaded"] > 0.1 and clouds["land_sunny"] > 0.05, f"the clouds cast no single shadows: {clouds['land_shaded']:.2f} of the land shaded, {clouds['land_sunny']:.2f} sunny")
expect(clouds["land_closed"] < 0.85 * clouds["land_clear"], f"the land does not darken under a closed cover: {clouds['land_clear']:.0f} to {clouds['land_closed']:.0f}")

# Plants see the wind through metre cells, gameplay evaluates the function: the difference is what the cells smooth away.
expect(wind["points"] >= 100 and wind["mean_speed_mps"] > 5.0, "the wind was not compared")
expect(wind["mean_gap_mps"] < 0.04 * wind["mean_speed_mps"], f"drawn and authoritative wind differ by {wind['mean_gap_mps']:.2f} m/s on average")
expect(wind["worst_gap_mps"] < 0.12 * wind["mean_speed_mps"], f"drawn and authoritative wind differ by up to {wind['worst_gap_mps']:.2f} m/s")

passes = cost["passes"]
field_ms = sum(passes[p]["p50"] for p in ("WorldFieldWind", "WorldFieldMarks") if p in passes)
expect("WorldFieldWind" in passes and "WorldFieldMarks" in passes and 0.0 < field_ms < 1.0, f"the field passes take {field_ms:.3f} ms")
expect(not cost["probe_when_off"], "the probe still reports with the cosmetic fields off")

expect(blast["probe_push_mps"] > 3.0, f"the blast moved the air at the camera by only {blast['probe_push_mps']:.1f} m/s")
expect(blast["probe_heat"] > 0.02 and blast["probe_heat_after_10s"] < 0.02, "the heat of the blast did not come and go")
expect(blast["push_after_10s_mps"] < 0.5, f"{blast['push_after_10s_mps']:.2f} m/s of the blast are left after ten seconds")
expect(blast["scorch_rmse"] > 0.01, "the blast left no mark")
expect(blast["weather_unchanged"], "a cosmetic impulse reached the authoritative weather")

fog = {p: mist["passes"][p]["p50"] for p in ("WorldFogScatter", "WorldFogIntegrate") if p in mist["passes"]}
fog_ms = sum(fog.values())
expect(len(fog) == 2 and 0.0 < fog_ms < 2.0, f"the fog passes take {fog_ms:.3f} ms")
expect(mist["plain_haze_again_rmse"] < 0.004, f"two pictures of the same haze differ by {mist['plain_haze_again_rmse']:.4f}, so the next line means nothing")
expect(mist["volume_against_plain_haze_rmse"] < 0.02, f"without mist the volume does not look like plain haze: {mist['volume_against_plain_haze_rmse']:.4f}")
air = {p: mist["passes"][p]["p50"] for p in ("WorldAirMove", "WorldAirPressure", "WorldAirSettle") if p in mist["passes"]}
air_ms = sum(air.values())
expect(len(air) == 3 and 0.0 < air_ms < 2.0, f"the air grid takes {air_ms:.3f} ms")
expect(not any(p.startswith("WorldAir") for p in passes), "the air grid runs without mist")
expect(mist["wake_rmse"] > 0.005 and mist["wake_rmse"] > 3.0 * mist["no_wake_rmse"],
       f"someone running through the mist leaves no wake: {mist['wake_rmse']:.4f}, and {mist['no_wake_rmse']:.4f} without anyone")
expect(mist["veil_rmse"] > 0.05, "mist does not show")
expect(mist["parted_rmse"] > 0.03 and mist["closed_rmse"] < 0.5 * mist["parted_rmse"], f"the blast did not part the mist for a while: {mist['parted_rmse']:.4f}, then {mist['closed_rmse']:.4f}")

expect(storm["storm_psnr_db"] < storm["calm_again_psnr_db"] - 1.0, "a storm looks like a calm day")
expect(rain["wetness"] > 0.95 and rain["standing_water"] > 0.5 and rain["friction"] < 0.75, f"three minutes of rain: {rain}")
expect(abs(rain["probe_wetness"] - rain["wetness"]) < 0.05, f"the ground marks do not follow the rain: {rain['probe_wetness']:.2f}")
expect(0.2 < snow["snow_depth_m"] < 0.4 and abs(snow["probe_snow_m"] - snow["snow_depth_m"]) < 0.02, f"snow on the ground: {snow}")
expect(snow["friction"] < 0.5, "snow is not slippery")
expect(snow["trail_rmse"] > 0.004, "walking through snow left no trail")
expect(snow["dropped"] == 0, f"{snow['dropped']} impulses were dropped")

if failures:
    raise SystemExit("m9.player-fields failed:\n  " + "\n  ".join(failures))
print(f"OK m9.player-fields: relief={relief['rmse']:.4f}/{relief['again_rmse']:.4f} {relief_ms:+.3f}ms bloom={bloom['rmse']:.4f}/{bloom['again_rmse']:.4f} {bloom['ms_with']:.3f}ms clouds={clouds['clouds_rmse']:.3f}/{clouds['again_rmse']:.4f} shaded={clouds['land_shaded']:.2f} sea={sea['swing_calm']:.2f}/{sea['swing_storm']:.2f}m white={sea['white_storm']:.3f} river={streams['moved_rmse']:.3f} crate={streams['crate_went_m']:.1f}m poured={streams['poured_rmse']:.3f}/{streams['dry_again_rmse']:.4f} device={data['device']} build={data['build_type']} wind_gap={wind['mean_gap_mps']:.2f}/{wind['worst_gap_mps']:.2f}m/s "
      f"of {wind['mean_speed_mps']:.1f} fields={field_ms:.3f}ms gpu={cost['gpu_ms_on']:.2f}/{cost['gpu_ms_off']:.2f}ms on/off "
      f"fog={fog_ms:.3f}ms air={air_ms:.3f}ms wake={mist['wake_rmse']:.4f} parted={mist['parted_rmse']:.3f}/{mist['closed_rmse']:.3f} haze={mist['volume_against_plain_haze_rmse']:.4f} push={blast['probe_push_mps']:.1f}m/s storm={storm['storm_psnr_db']:.1f}dB (calm {storm['calm_again_psnr_db']:.1f}) wet={rain['probe_wetness']:.2f} "
      f"snow={snow['probe_snow_m']:.2f}m trail={snow['trail_rmse']:.4f} validation=0/0")
