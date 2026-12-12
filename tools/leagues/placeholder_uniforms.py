#!/usr/bin/env python3
"""Placeholder uniforms: recolour each team's design-kit templates in its school colours, in the design handoff layout.

usage: tools/leagues/placeholder_uniforms.py --league cfp --kit build/league_pak_design_kit/cfp \
           --out build/placeholder_handoff/cfp [--sheet build/playoff_evidence/app/placeholder_uniforms_sheet.png]

For every team in the league config (tools/leagues/<name>.json: "primary", "secondary", "initials", "nickname") it
reads <kit>/<ID>/templates/<part>_<home|away>.png and writes, in the layout make_league_pak.py --uniforms reads:
  <out>/<ID>/<part>_home.png, <part>_away.png      home = primary-dominant, away = white with primary trim
  <out>/<ID>/alternates/alt1/<part>.png + set.json  one alternate, secondary-dominant (drawn on the home templates)
  <out>/<ID>/uniform_sets.json                       home/away/"alternates_delivered"
Each template's fold shading is kept (the pixel's brightness relative to its colour group is added onto the new colour),
its alpha mask is copied pixel for pixel, and a part never gains colours (so the 16-colour parts stay within 16).
The base NFL helmet decal is replaced by the school's initials. Real art replaces these files one for one."""
import argparse
import colorsys
import json
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

PARTS = ["helmet_side", "helmet_stripe_front", "helmet_stripe_back", "facemask", "shoulder", "jersey", "pant_stripe",
         "pants", "socks", "numbers"]
LIMIT16 = {"facemask", "shoulder", "jersey", "pant_stripe", "pants", "socks", "numbers"}
WHITE, OFFWHITE = (255, 255, 255), (238, 238, 238)


def hexrgb(h):
    h = h.lstrip("#")
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def luma(c):
    return 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]


def shade(c, f):
    return tuple(int(v * f) for v in c)


def lift(c, floor=34):
    """A very dark target keeps room for its darker fold steps."""
    return tuple(max(v, floor) for v in c)


def clamp(c):
    return tuple(max(0, min(255, int(round(v)))) for v in c)


def pixels(img):
    return img.get_flattened_data() if hasattr(img, "get_flattened_data") else img.getdata()


def group_of(c):
    """Colour -> ("c", hue) for chromatic colours, ("w",) light neutral, ("d",) dark neutral."""
    h, s, v = colorsys.rgb_to_hsv(*(x / 255 for x in c))
    if s < 0.25 or v < 0.15:
        return ("w",) if luma(c) > 110 else ("d",)
    return ("c", h * 360)


def cluster(colours):
    """{rgb: count} -> {rgb: group id}; chromatic colours within 28 degrees of a cluster centre share one."""
    centres, out = [], {}
    for c, n in sorted(colours.items(), key=lambda kv: -kv[1]):
        g = group_of(c)
        if g[0] != "c":
            out[c] = g[0]
            continue
        for i, hc in enumerate(centres):
            d = abs(g[1] - hc)
            if min(d, 360 - d) < 28:
                out[c] = f"c{i}"
                break
        else:
            centres.append(g[1])
            out[c] = f"c{len(centres) - 1}"
    return out


def recolour(img, roles):
    """img: RGBA template; roles: body/white/dark colours and a list of trims -> a new RGBA image, same alpha mask."""
    px = img.load()
    w, h = img.size
    counts = {}
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a >= 128:
                counts[(r, g, b)] = counts.get((r, g, b), 0) + 1
    out = Image.new("RGBA", img.size, (0, 0, 0, 0))
    if not counts:
        return out
    gid = cluster(counts)
    size, lsum = {}, {}
    for c, n in counts.items():
        size[gid[c]] = size.get(gid[c], 0) + n
        lsum[gid[c]] = lsum.get(gid[c], 0) + n * luma(c)
    body = max(size, key=size.get)
    chrom = [g for g in sorted(size, key=lambda g: -size[g]) if g.startswith("c") and g != body]
    target = {body: roles["body"]}
    for i, g in enumerate(chrom):
        target[g] = roles["trims"][min(i, len(roles["trims"]) - 1)]
    target.setdefault("w", roles["white"])
    target.setdefault("d", roles["dark"])
    new = {c: clamp(tuple(v + luma(c) - lsum[gid[c]] / size[gid[c]] for v in lift(target[gid[c]]))) for c in counts}
    po = out.load()
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a >= 128:
                po[x, y] = new[(r, g, b)] + (255,)
    return out


def variants(P, S):
    """Per variant: the colour each role of the template becomes."""
    Pd = shade(P, 0.4)
    grey = (150, 150, 150)
    return {
        "home": {"body": dict(body=P, trims=[S, shade(P, 0.6)], white=WHITE, dark=shade(P, 0.35)),
                 "pants": dict(body=WHITE, trims=[P, S], white=WHITE, dark=shade(P, 0.75)),
                 "numbers": (WHITE, S), "mask": S if luma(S) > 40 else grey},
        "away": {"body": dict(body=OFFWHITE, trims=[P, S], white=WHITE, dark=Pd),
                 "pants": dict(body=WHITE, trims=[P, S], white=WHITE, dark=shade(P, 0.5)),
                 "numbers": (P, S), "mask": P if luma(P) > 40 else grey},
        "alt1": {"body": dict(body=S, trims=[P, WHITE], white=WHITE, dark=shade(S, 0.4)),
                 "pants": dict(body=P, trims=[S, WHITE], white=WHITE, dark=shade(P, 0.75)),
                 "numbers": (P, WHITE), "mask": P if luma(P) > 40 else grey},
    }


def numbers(img, fill, outline):
    """The digits' two opaque colours: the brighter is the face, the other the outline."""
    px = img.load()
    cols = {px[x, y][:3] for y in range(img.height) for x in range(img.width) if px[x, y][3] >= 128}
    face = max(cols, key=luma) if cols else None
    out = Image.new("RGBA", img.size, (0, 0, 0, 0))
    po = out.load()
    for y in range(img.height):
        for x in range(img.width):
            r, g, b, a = px[x, y]
            if a >= 128:
                po[x, y] = (fill if (r, g, b) == face else outline) + (255,)
    return out


def load_font(size):
    for p in ("/System/Library/Fonts/Supplemental/Arial Bold.ttf", "/System/Library/Fonts/Helvetica.ttc",
              "/Library/Fonts/Arial Bold.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"):
        try:
            return ImageFont.truetype(p, size)
        except OSError:
            continue
    return ImageFont.load_default(size)


def helmet_side(tpl, roles, initials, letter):
    """A flat shell colour with the school's initials in rows 14-29, identical on both 16-px halves (lettering).
    The base NFL logo's detail is dropped."""
    out = recolour(tpl, roles)
    px = out.load()
    mean = lift(roles["body"])  # the shell is the variant's body colour (the template's base logo is not wanted)
    for y in range(32):
        for x in range(32):
            px[x, y] = mean + (255,)
    half = Image.new("L", (16, 16), 0)
    d = ImageDraw.Draw(half)
    text = initials[:2].upper()
    f = load_font(13 if len(text) == 1 else 10)
    bb = d.textbbox((0, 0), text, font=f)
    d.text(((16 - (bb[2] - bb[0])) // 2 - bb[0], (16 - (bb[3] - bb[1])) // 2 - bb[1]), text, fill=255, font=f)
    for hx in (0, 16):
        for y in range(16):
            for x in range(16):
                if half.getpixel((x, y)) >= 128:
                    px[hx + x, 14 + y] = letter + (255,)
    return out


def contrast_letter(body, P, S):
    """Initials colour: the first of secondary, primary, white, near-black that clearly differs from the shell."""
    for c in (S, P, WHITE, (20, 20, 20)):
        if abs(luma(c) - luma(body)) > 90:
            return c
    return WHITE


def build_team(kit, out, ct):
    tid = ct["id"]
    P, S = hexrgb(ct["primary"]), hexrgb(ct["secondary"])
    initials = ct.get("initials", ct["abbr"])
    var = variants(P, S)
    tdir = out / tid
    sets = {}
    for vname, side in (("home", "home"), ("away", "away"), ("alt1", "home")):
        v = var[vname]
        folder = tdir / "alternates" / "alt1" if vname == "alt1" else tdir
        folder.mkdir(parents=True, exist_ok=True)
        files = {}
        for part in PARTS:
            tpl = Image.open(kit / tid / "templates" / f"{part}_{side}.png").convert("RGBA")
            if part == "pants":
                img = recolour(tpl, v["pants"])
            elif part == "numbers":
                img = numbers(tpl, *v["numbers"])
            elif part == "facemask":
                img = recolour(tpl, dict(body=v["mask"], trims=[v["mask"]], white=v["mask"], dark=shade(v["mask"], 0.5)))
            elif part == "helmet_side":
                img = helmet_side(tpl, v["body"], initials, contrast_letter(v["body"]["body"], P, S))
            else:
                img = recolour(tpl, v["body"])
            if img.getchannel("A").tobytes() != tpl.getchannel("A").point(lambda a: 255 if a >= 128 else 0).tobytes():
                raise SystemExit(f"{tid} {vname} {part}: alpha mask changed")
            if part in LIMIT16:
                px = list(pixels(img))
                n = len({p for p in px if p[3]}) + (1 if any(p[3] == 0 for p in px) else 0)
                if n > 16:
                    q = img.convert("RGB").quantize(colors=15, dither=Image.Dither.NONE).convert("RGB")
                    img = Image.merge("RGBA", (*q.split(), img.getchannel("A")))
            img.save(folder / (f"{part}_{vname}.png" if vname != "alt1" else f"{part}.png"))
            files[part] = img
        sets[vname] = files
    dark = lambda c: luma(c) < 128
    alt_name = f"{ct['nickname']} Alt"[:31]
    meta = {
        "team_id": tid,
        "home": {"name": "Home", "dark": dark(P), "helmet_logo": "lettering"},
        "away": {"name": "Away", "dark": False, "helmet_logo": "lettering"},
        "alternates_delivered": [{"set_id": "alt1", "name": alt_name, "dark": dark(S), "template_basis": "home",
                                  "directory": "alternates/alt1", "helmet_logo": "lettering"}],
        "clash_suggestions": [],
        "_doc": "PLACEHOLDER uniforms: tools/leagues/placeholder_uniforms.py recoloured the kit's templates",
    }
    (tdir / "uniform_sets.json").write_text(json.dumps(meta, indent=1) + "\n")
    (tdir / "alternates" / "alt1" / "set.json").write_text(
        json.dumps({"set_id": "alt1", "name": alt_name, "template_side": "home"}, indent=1) + "\n")
    return sets


def sheet(allsets, ids, path, scale=3):
    cols = [("helmet_side", 32, 32), ("helmet_stripe_front", 32, 8), ("shoulder", 32, 16), ("jersey", 40, 40),
            ("pants", 32, 32), ("socks", 8, 2), ("numbers", 128, 16)]
    cellw = sum(w for _, w, _ in cols) * scale + 8 * len(cols) + 16
    rowh = 40 * scale + 12
    img = Image.new("RGBA", (cellw * 3 + 90, rowh * len(ids) + 24), (96, 100, 108, 255))
    d = ImageDraw.Draw(img)
    f = load_font(14)
    for c, v in enumerate(("home", "away", "alt1")):
        d.text((90 + c * cellw, 4), v, fill=(255, 255, 255), font=f)
    for r, tid in enumerate(ids):
        y0 = 24 + r * rowh
        d.text((6, y0 + 50), tid, fill=(255, 255, 255), font=f)
        for c, v in enumerate(("home", "away", "alt1")):
            x = 90 + c * cellw
            for part, w, h in cols:
                im = allsets[tid][v][part].resize((w * scale, h * scale), Image.NEAREST)
                img.alpha_composite(im, (x, y0 + (40 * scale - h * scale) // 2))
                x += w * scale + 8
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    img.convert("RGB").save(path)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--league", required=True, help="tools/leagues/<name>.json or a path")
    ap.add_argument("--kit", required=True, help="the league's design-kit folder (<ID>/templates/<part>_<side>.png)")
    ap.add_argument("--out", required=True, help="the handoff folder to write (<ID>/...)")
    ap.add_argument("--sheet", help="a contact sheet PNG of the result")
    a = ap.parse_args()
    lp = Path(a.league)
    if not lp.exists():
        lp = Path(__file__).resolve().parent / f"{a.league}.json"
    cfg = json.loads(lp.read_text())
    kit, out = Path(a.kit), Path(a.out)
    allsets = {ct["id"]: build_team(kit, out, ct) for ct in cfg["teams"]}
    print(len(allsets), "teams ->", out)
    if a.sheet:
        sheet(allsets, [t["id"] for t in cfg["teams"]], a.sheet)
        print("sheet", a.sheet)


if __name__ == "__main__":
    main()
