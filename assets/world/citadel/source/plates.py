"""Compose editorial preview plates for Meiro Citadel matching Kaido / Mori / Machi style.

Run via offline uv with Pillow:
    uv run --offline --with pillow==13.0.0 python assets/world/citadel/source/plates.py
"""

from pathlib import Path
from PIL import Image, ImageDraw, ImageFont, ImageOps

KIT = Path(__file__).resolve().parents[1]
BUILD = KIT.parents[2] / "build/citadel"
PREV = KIT / "previews"
PREV.mkdir(parents=True, exist_ok=True)

BG = (242, 241, 235)
INK = (34, 38, 40)
MUTED = (96, 104, 106)
RULE = (206, 204, 196)


def font(size: int, serif: bool = False):
    candidates = (
        ["/System/Library/Fonts/Supplemental/Georgia.ttf", "/System/Library/Fonts/Times.ttc"]
        if serif
        else ["/System/Library/Fonts/HelveticaNeue.ttc", "/System/Library/Fonts/Helvetica.ttc"]
    )
    for p in candidates:
        if Path(p).exists():
            try:
                return ImageFont.truetype(p, size)
            except Exception:
                pass
    return ImageFont.load_default()


def header(draw: ImageDraw.ImageDraw, width: int, subtitle: str, code: str):
    draw.text((48, 28), "Citadel", fill=INK, font=font(44, serif=True))
    draw.text((228, 44), f"MEIRO  /  {subtitle}", fill=MUTED, font=font(18))
    right = f"ISLAND MEGASTRUCTURE  /  STUDIES  {code}"
    rw = draw.textlength(right, font=font(16))
    draw.text((width - 48 - rw, 46), right, fill=MUTED, font=font(16))
    draw.line((48, 86, width - 48, 86), fill=RULE, width=2)


def make_island_plate():
    w, h = 2160, 1660
    canvas = Image.new("RGB", (w, h), BG)
    draw = ImageDraw.Draw(canvas)
    header(draw, w, "18-ZONE CONCENTRIC ISLAND MASTER & VULKAN 1.3 VERIFICATION", "01")
    f_t = font(22, serif=True)
    f_s = font(16)

    gap = 28
    # Top row: Hero Elevation Vista (left 62%) + Top-Down 18-Zone Map Match (right 38%)
    y0, h0 = 108, 740
    wl = 1280
    wr = w - 96 - gap - wl

    im_hero = ImageOps.fit(Image.open(BUILD / "citadel_hero_vista.png").convert("RGB"), (wl, h0), Image.Resampling.LANCZOS)
    canvas.paste(im_hero, (48, y0))
    draw.text((48, y0 + h0 + 10), "01  Harbor Approach & Hero Elevation", fill=INK, font=f_t)
    draw.text((48, y0 + h0 + 38), "Twin-spire tower · Guardian grand stair · Waterfall · Red Crown Palace · Floating karst · Snow spine", fill=MUTED, font=f_s)

    im_map = ImageOps.pad(Image.open(BUILD / "citadel_topdown_map.png").convert("RGB"), (wr, h0), method=Image.Resampling.LANCZOS, color=(20, 86, 128))
    rx = 48 + wl + gap
    canvas.paste(im_map, (rx, y0))
    draw.text((rx, y0 + h0 + 10), "02  Top-Down 18-Zone Master Map (North Up)", fill=INK, font=f_t)
    draw.text((rx, y0 + h0 + 38), "Plains & NW Bridge · 3-Ring Citadel · Harbor · Underground Ocean & SE Truss Bridge", fill=MUTED, font=f_s)

    # Bottom row: East Underground Ocean + Zone 05 Sole Breach (left 58%) + SAGE·Lab Vulkan 1.3 Capture (right 42%)
    y1, h1 = y0 + h0 + 76, 630
    wbl = 1180
    wbr = w - 96 - gap - wbl

    im_east = ImageOps.fit(Image.open(BUILD / "citadel_east_breach_vista.png").convert("RGB"), (wbl, h1), Image.Resampling.LANCZOS)
    canvas.paste(im_east, (48, y1))
    draw.text((48, y1 + h1 + 10), "03  East Curtain: Underground Ocean Portal & Zone 05 Sole Ruin", fill=INK, font=f_t)
    draw.text((48, y1 + h1 + 38), "Vaulted tidal cavern under Z06 · Localized fractured breach strictly confined to Zone 05 (17/18 zones pristine)", fill=MUTED, font=f_s)

    im_vk = ImageOps.fit(Image.open(BUILD / "sagelab_verify/sagelab_bundle/import_scene.png").convert("RGB"), (wbr, h1), Image.Resampling.LANCZOS)
    rbx = 48 + wbl + gap
    canvas.paste(im_vk, (rbx, y1))
    draw.text((rbx, y1 + h1 + 10), "04  SAGE·Lab Vulkan 1.3 Capture", fill=INK, font=f_t)
    draw.text((rbx, y1 + h1 + 38), "Apple M4 Pro · 41 nodes · 11 materials · 0 errors · 0 warnings", fill=MUTED, font=f_s)

    out = PREV / "island_master.jpg"
    canvas.save(out, quality=92)
    print(f"Saved {out} ({w}x{h})")


def make_grid_plate(out_name: str, subtitle: str, code: str, items, cols: int, cell_w: int, cell_h: int):
    rows = (len(items) + cols - 1) // cols
    gap = 28
    cap_h = 46
    w = 48 * 2 + cols * cell_w + (cols - 1) * gap
    h = 108 + rows * (cell_h + cap_h) + (rows - 1) * gap + 36
    canvas = Image.new("RGB", (w, h), BG)
    draw = ImageDraw.Draw(canvas)
    header(draw, w, subtitle, code)
    f_num = font(18)
    f_title = font(20, serif=True)
    f_sub = font(15)

    for idx, (img_path, num, title, meta) in enumerate(items):
        r, c = divmod(idx, cols)
        x = 48 + c * (cell_w + gap)
        y = 108 + r * (cell_h + cap_h + gap)
        im = ImageOps.fit(Image.open(img_path).convert("RGB"), (cell_w, cell_h), Image.Resampling.LANCZOS)
        canvas.paste(im, (x, y))
        cy = y + cell_h + 12
        draw.text((x, cy + 2), num, fill=MUTED, font=f_num)
        draw.text((x + 36, cy), title, fill=INK, font=f_title)
        mw = draw.textlength(meta, font=f_sub)
        draw.text((x + cell_w - mw, cy + 3), meta, fill=MUTED, font=f_sub)

    out = PREV / out_name
    canvas.save(out, quality=92)
    print(f"Saved {out} ({w}x{h})")


def main():
    make_island_plate()

    make_grid_plate(
        "modules.jpg",
        "8 PLAYER-SCALE MODULAR MEGASTRUCTURE MODULES (LOD0-LOD3 + JOLT COL_)",
        "02",
        [
            (BUILD / "citadel_curtain_wall.png",       "01", "Curtain Wall Bay",        "32x12x24 m · -8 m skirt"),
            (BUILD / "citadel_corner_bastion.png",     "02", "Corner Bastion",          "24x24x32 m · NW/NE/SW/SE"),
            (BUILD / "citadel_twin_spire_tower.png",   "03", "Twin-Spire Watchtower",   "16x16x38 m · West flank"),
            (BUILD / "citadel_crown_palace.png",       "04", "Red Crown Palace",        "32x32x48 m · Zone 17"),
            (BUILD / "citadel_grand_stair.png",        "05", "Guardian Grand Stair",    "16x40x18 m · 2 Sentinels"),
            (BUILD / "citadel_harbor_gate.png",        "06", "Harbor Gate & Piers",     "32x18x22 m · Zone 18"),
            (BUILD / "citadel_underground_portal.png", "07", "Underground Ocean Arch",  "28x20x26 m · Zone 06"),
            (BUILD / "citadel_damaged_wing.png",       "08", "Zone 05 Breached Wing",   "28x14x22 m · Sole ruin"),
        ],
        cols=4, cell_w=480, cell_h=480,
    )

    make_grid_plate(
        "sculta_hero.jpg",
        "SCULTA STRICT-MANIFOLD HERO ARCHITECTURAL SCULPTS",
        "03",
        [
            (BUILD / "sculta/guardian_sentinel.png",  "S1", "Guardian Sentinel",  "Colossal stair sentinel"),
            (BUILD / "sculta/twin_spire_crown.png",   "S2", "Twin-Spire Crown",   "Soaring twin horn spires"),
            (BUILD / "sculta/citadel_finial.png",     "S3", "Summit Finial",      "Gilded bronze ganjira"),
            (BUILD / "sculta/sea_cavern_arch.png",    "S4", "Sea-Cavern Portal",  "Underground ocean arch"),
            (BUILD / "sculta/prayer_banner_mast.png", "S5", "Banner Overlook",    "Ceremonial harbor mast"),
            (BUILD / "sculta/breach_rubble_core.png", "S6", "Zone 05 Breach",     "Collapsed masonry core"),
        ],
        cols=3, cell_w=540, cell_h=540,
    )


if __name__ == "__main__":
    main()
