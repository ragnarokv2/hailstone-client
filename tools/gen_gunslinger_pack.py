#!/usr/bin/env python3
"""Build original cosmetic assets. Python 3.10+, standard library only."""
import argparse
import binascii
import json
import math
from pathlib import Path
import random
import struct
import wave
import zlib

MODELS = ("revolver", "long_barrel", "sawed_off", "bullet")
PALETTE = {
    "steel": ((71, 85, 101), .85, .32),
    "dark": ((30, 35, 49), .82, .48),
    "brass": ((190, 133, 65), .78, .28),
    "wood": ((105, 57, 44), .0, .67),
    "copper": ((184, 94, 57), .72, .34),
}


def png(path, width, height, rgb, channels=3):
    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data
                + struct.pack(">I", binascii.crc32(tag + data)))
    rows = b"".join(b"\x00" + rgb[y:y+width*channels] for y in range(0, len(rgb), width*channels))
    path.write_bytes(b"\x89PNG\r\n\x1a\n"
                     + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6 if channels == 4 else 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


class Mesh:
    def __init__(self):
        self.faces = {}

    def face(self, material, *points):
        a, b, c = points[:3]
        u, v = [[p[i] - a[i] for i in range(3)] for p in (b, c)]
        n = [u[i-2]*v[i-1] - u[i-1]*v[i-2] for i in range(3)]
        length = math.sqrt(sum(x*x for x in n))
        if length > 1e-9:
            normal = tuple(x / length for x in n)
            self.faces.setdefault(material, []).extend(
                (p, normal) for j in range(1, len(points)-1) for p in (a, points[j], points[j+1]))

    def box(self, material, x, y, z, dx, dy, dz, rake=0):
        pts = [(x+i*dx/2+j*rake, y+j*dy/2, z+k*dz/2)
               for k in (-1, 1) for j in (-1, 1) for i in (-1, 1)]
        for f in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4),
                  (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
            self.face(material, *(pts[i] for i in f))

    def lathe(self, material, profile, y=0, z=0, sides=10, caps=True):
        rings = [[(x, y+r*math.cos(i*math.tau/sides), z+r*math.sin(i*math.tau/sides))
                  for i in range(sides)] for x, r in profile]
        for a, b in zip(rings, rings[1:]):
            for i in range(sides):
                j = (i+1) % sides
                self.face(material, a[i], a[j], b[j], b[i])
        if caps:
            self.face(material, *reversed(rings[0]))
            self.face(material, *rings[-1])

    def glb(self, path):
        data, views, accessors, primitives, materials, images = bytearray(), [], [], [], [], []

        def accessor(values, kind):
            offset = len(data)
            for value in values:
                data.extend(struct.pack("<" + "f"*len(value), *value))
            views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(data)-offset})
            a = {"bufferView": len(views)-1, "componentType": 5126, "count": len(values), "type": kind}
            if kind == "VEC3":
                a.update(min=[min(col) for col in zip(*values)], max=[max(col) for col in zip(*values)])
            accessors.append(a)
            return len(accessors)-1

        for material, vertices in self.faces.items():
            i = len(materials)
            _, metal, rough = PALETTE[material]
            materials.append({"name": material, "pbrMetallicRoughness": {
                "baseColorTexture": {"index": i}, "metallicFactor": metal, "roughnessFactor": rough}})
            images.append({"uri": f"gs_pack_{material}.png"})
            primitives.append({"attributes": {
                "POSITION": accessor([p for p, _ in vertices], "VEC3"),
                "NORMAL": accessor([n for _, n in vertices], "VEC3"),
                "TEXCOORD_0": accessor([(.5, .5)]*len(vertices), "VEC2"),
            }, "material": i})
        obj = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
               "nodes": [{"mesh": 0}], "meshes": [{"primitives": primitives}],
               "materials": materials, "images": images, "textures": [{"source": i} for i in range(len(images))],
               "accessors": accessors, "bufferViews": views, "buffers": [{"byteLength": len(data)}]}
        meta = json.dumps(obj, separators=(",", ":")).encode()
        meta += b" " * (-len(meta) % 4)
        chunks = struct.pack("<I4s", len(meta), b"JSON") + meta + struct.pack("<I4s", len(data), b"BIN\x00") + data
        path.write_bytes(struct.pack("<4sII", b"glTF", 2, 12+len(chunks)) + chunks)


def model(style):
    m = Mesh()
    if style == "bullet":
        m.lathe("brass", [(-.12, .065), (-.095, .065), (-.078, .050), (.045, .050)], sides=8)
        m.lathe("copper", [(.045, .050), (.11, .046), (.16, .030), (.177, .013)], sides=8)
        return m
    length = {"revolver": 1.40, "long_barrel": 1.93, "sawed_off": .93}[style]
    m.box("dark", .10, .16, 0, .65, .22, .26)
    m.box("wood", -.10, -.24, 0, .28, .48, .22, .10)
    m.box("brass", -.21, -.47, 0, .30, .085, .25)
    m.box("dark", -.21, .34, 0, .13, .22, .13, -.055)
    m.box("brass", .15, -.24, 0, .24, .055, .10)
    m.box("brass", .285, -.16, 0, .055, .21, .10)
    m.box("dark", .12, -.14, 0, .06, .16, .07, -.035)
    if style == "sawed_off":
        for z in (-.118, .118):
            m.lathe("steel", [(.24, .12), (length-.09, .12), (length, .135)], .27, z)
            m.lathe("dark", [(length, .079), (length+.003, .079)], .27, z)
        m.box("wood", .60, .092, 0, .48, .16, .38)
    else:
        radius = .087 if style == "long_barrel" else .115
        m.lathe("steel", [(.34, radius), (length-.13, radius), (length, radius*1.18)], .30)
        m.lathe("dark", [(length, radius*.73), (length+.003, radius*.73)], .30)
        m.box("brass", length-.15, .43, 0, .08, .11, .06)
        m.lathe("brass" if style == "long_barrel" else "steel",
               [(-.095, .18), (.0, .21), (.34, .21), (.40, .17)], .27, sides=8)
        for i in range(8):
            a = i*math.tau/8
            m.box("dark", .16, .27+.195*math.cos(a), .195*math.sin(a), .22, .054, .054)
    return m


def poly(points, x, y):
    inside = False
    for (a, b), (c, d) in zip(points, points[1:]+points[:1]):
        if (b > y) != (d > y) and x < (c-a)*(y-b)/(d-b)+a:
            inside = not inside
    return inside


def icon(path, name):
    gold, cool, warm = (244, 189, 106), (124, 211, 221), (247, 116, 76)
    shapes = []

    def polygon(color, *points):
        shapes.append((color, lambda x, y: poly(points, x, y)))

    def disc(color, cx, cy, outer, inner=0):
        shapes.append((color, lambda x, y: inner**2 <= (x-cx)**2+(y-cy)**2 <= outer**2))

    if name in MODELS[:3]:
        end = {"revolver": 50, "long_barrel": 56, "sawed_off": 43}[name]
        polygon(gold, (11, 23), (end, 23), (end, 32), (28, 32), (22, 48), (12, 46), (17, 32), (11, 32))
        polygon(cool, (26, 21), (end, 21), (end, 25), (26, 25))
        if name == "sawed_off":
            polygon(warm, (28, 28), (end, 28), (end, 31), (28, 31))
        else:
            disc(warm, 24, 27, 5)
    elif name in ("bullet", "loaded_to_the_gills"):
        for x, y in ([(32, 0)] if name == "bullet" else [(20, 4), (32, -4), (44, 4)]):
            polygon(gold, (x-5, y+46), (x-5, y+26), (x+5, y+26), (x+5, y+46))
            polygon(warm, (x-5,y+25), (x-3,y+19), (x,y+15), (x+3,y+19), (x+5,y+25))
    elif name in ("class", "dead_eye"):
        disc(gold, 32, 32, 19, 16)
        if name == "class":
            for i in range(6):
                a = i * math.tau/6
                disc(cool, 32+11*math.cos(a), 32+11*math.sin(a), 3)
        else:
            polygon(cool, (29, 11), (35, 11), (35, 53), (29, 53))
            polygon(cool, (11, 29), (53, 29), (53, 35), (11, 35))
        disc(warm, 32, 32, 4)
    elif name == "fan_the_hammer":
        for dx, dy in [(0, 8), (14, -7)]:
            polygon(gold, (12+dx, 34+dy), (39+dx, 20+dy), (34+dx, 31+dy), (43+dx, 31+dy), (20+dx, 43+dy))
        disc(warm, 16, 49, 4)
    else:
        polygon(cool, (8, 45), (30, 25), (54, 38), (52, 43), (31, 33), (12, 50))
        polygon(gold, (31, 12), (34, 22), (43, 23), (36, 29), (39, 39), (31, 34), (23, 39), (25, 29),
                (19, 23), (28, 22))

    rgb = bytearray()
    for y in range(64):
        for x in range(64):
            shade = int(11 * (1 - y/64))
            samples = []
            for dx, dy in ((.25,.25),(.25,.75),(.75,.25),(.75,.75)):
                color = (21+shade, 25+shade, 37+shade)
                if 4 <= x <= 59 and 4 <= y <= 59 and (x in (4,59) or y in (4,59)):
                    color = (81, 99, 113)
                for fill, contains in shapes:
                    if contains(x+dx, y+dy):
                        color = fill
                samples.append(color)
            rgb.extend(sum(c)//4 for c in zip(*samples))
    png(path, 64, 64, rgb)


def sound(path, name):
    rate = 24000
    rng = random.Random("hailstone-procedural-" + name)
    durations = {"gunshot": .38, "hammer_cock": .15, "reload_click": .24, "ricochet": .34, "bullet_impact": .22}
    output = bytearray()
    prev = 0.0
    for i in range(int(rate*durations[name])):
        t = i/rate
        noise = rng.uniform(-1, 1)
        prev = .87*prev + .13*noise

        def hit(delay, decay, hz):
            age = t-delay
            return 0 if age < 0 else math.exp(-age/decay)*(.6*noise+.4*math.sin(math.tau*hz*age))

        if name == "gunshot":
            signal = .64*hit(0,.024,108) + .37*math.exp(-t/.071)*math.sin(math.tau*(86*t-40*t*t)) + .35*prev*math.exp(-t/.10)
        elif name == "hammer_cock":
            signal = .6*hit(.01,.012,1900)+.47*hit(.073,.016,890)
        elif name == "reload_click":
            signal = .63*hit(.018,.024,1100)+.36*hit(.08,.012,2300)+.54*hit(.143,.019,1500)
        elif name == "ricochet":
            signal = .24*hit(0,.012,3400)+.48*math.exp(-t/.10)*math.sin(math.tau*(2100*t-2060*t*t))
        else:
            signal = .56*hit(0,.023,470)+.26*hit(.026,.028,880)
        env = min(1, t/.002, (durations[name]-t)/.025)
        output.extend(struct.pack("<h", round(32000 * env * max(-1, min(1, signal)))))
    if name == "gunshot":
        # A single audio cue with two transients exactly 150 ms apart, aligned with burst.hfx.
        delay = int(rate*.15)
        shot = [x[0] for x in struct.iter_unpack("<h", output)]
        burst = [0]*(len(shot)+delay)
        for i, sample in enumerate(shot):
            burst[i] += sample
            burst[i+delay] += round(sample*.85)
        with wave.open(str(path.with_name("gs_pack_fan_burst.wav")), "wb") as wav:
            wav.setparams((1, 2, rate, 0, "NONE", "not compressed"))
            wav.writeframes(b"".join(struct.pack("<h", max(-32768, min(32767, x))) for x in burst))
    with wave.open(str(path), "wb") as wav:
        wav.setparams((1, 2, rate, 0, "NONE", "not compressed"))
        wav.writeframes(output)


def aimed_shot(folder):
    """The instant ability has no separate precast: the cock leads the shot by 160 ms."""
    with wave.open(str(folder/"gs_pack_hammer_cock.wav"), "rb") as cock:
        rate = cock.getframerate()
        lead = cock.readframes(cock.getnframes())
    lead = lead.ljust(round(rate*.16)*2, b"\x00")
    with wave.open(str(folder/"gs_pack_gunshot.wav"), "rb") as shot:
        assert shot.getframerate() == rate
        fire = shot.readframes(shot.getnframes())
    with wave.open(str(folder/"gs_pack_dead_eye.wav"), "wb") as wav:
        wav.setparams((1, 2, rate, 0, "NONE", "not compressed"))
        wav.writeframes(lead + fire)


def effects(folder, ids, hand, ranged_pairs):
    def texture(name, form):
        rgba = bytearray()
        for y in range(32):
            for x in range(32):
                u, v = (x-15.5)/15.5, (y-15.5)/15.5
                r = math.hypot(u, v)
                if form == "star":
                    a = max(0, 1-r)**2 + .7*max(0, 1-11*min(abs(u), abs(v)))*(1-min(r, 1))**2
                elif form == "trail":
                    a = max(0, 1-abs(v)*2)**2 * max(0, 1-abs(u))**.55
                else:
                    a = max(0, 1-r)**2
                rgba.extend((255, 255, 255, round(255*min(1, a))))
        png(folder/f"gs_pack_{name}.png", 32, 32, rgba, 4)

    for name, form in (("flash", "star"), ("mist", "mist"), ("trail", "trail")):
        texture(name, form)

    def row(kind, tex, delay, life, pos, vel, width, end, length, color):
        return f"{kind} gs_pack_{tex}.png " + " ".join(f"{v:g}" for v in
               (delay, life, *pos, *vel, width, end, length, *color))

    def muzzle(delay):
        return [
            row("glow", "flash", delay, .085, (0,0,0), (0,0,0), 2.2, .45, 0, (1,.63,.2,1)),
            row("alpha", "mist", delay+.02, .46, (0,0,0), (1.7,.4,1.5), .45, 1.9, 0, (.47,.49,.53,.6)),
            row("alpha", "mist", delay+.055, .51, (0,0,0), (.7,-.55,1.1), .37, 1.4, 0, (.36,.39,.44,.5)),
        ]

    def write(name, rows):
        (folder/f"gs_pack_{name}.hfx").write_text(
            "# blend texture delay life x y z vx vy vz width end_width length r g b a\n"
            + "\n".join(rows) + "\n", encoding="ascii", newline="\n")

    write("muzzle", muzzle(0))
    write("burst", muzzle(0)+muzzle(.15))
    write("dead_eye", [row("add", "flash", 0, .16, (0,0,0), (0,0,0), .85, .35, 0, (.46,.84,1,.85))]
          + muzzle(.16))
    write("tracer", [row("streak", "trail", 0, 1, (-1,0,0), (0,0,0), .17, .17, 2.6, (1,.67,.26,.94))])
    write("impact", [row("add", "flash", 0, .14, (0,0,0), (0,0,0), 1.05, .2, 0, (1,.72,.30,1))]
                    + [row("add", "flash", 0, .22, (0,0,0),
                           (3*math.cos(a), 3*math.sin(a), 1.3), .22, .08, 0, (1,.67,.25,.9))
                       for a in (0, 1.25, 2.5, 3.75, 5)])
    write("loaded", [row("add", "mist", 0, 1.2, (0,0,0), (0,0,.45), .55, 1.0, 0, (1,.68,.24,.58)),
                     row("add", "flash", .55, .42, (0,0,0), (0,0,.75), .28, .07, 0, (1,.78,.4,.65))])

    # Separate spell IDs only: optional abilities can be left unbound until the provider confirms their IDs.
    bindings = {
        "ranged": dict(cast_rightweapon_m2model="muzzle", cast_sound="gunshot", impact_chest_m2model="impact",
                       impact_sound="bullet_impact", missile_m2model="tracer"),
        "fan": dict(cast_rightweapon_m2model="burst", cast_sound="fan_burst", impact_chest_m2model="impact",
                    impact_sound="bullet_impact", missile_m2model="tracer"),
        "dead_eye": dict(cast_rightweapon_m2model="dead_eye", cast_sound="dead_eye", impact_chest_m2model="impact",
                         impact_sound="bullet_impact", missile_m2model="tracer"),
        "loaded": dict(cast_sound="reload_click", state_chest_m2model="loaded"),
        "ricochet": dict(cast_sound="ricochet", impact_chest_m2model="impact",
                         impact_sound="bullet_impact", missile_m2model="tracer"),
    }
    overrides, visuals = [], []
    for i, (name, fields) in enumerate(bindings.items(), 1):
        if ids[name] is None:
            continue
        look = 1000000000 + i
        overrides += [f"[spell {ids[name]}]", f"spell_visual = {look}", ""]
        visuals.append(f"[spell_visual {look}]")
        for key, asset in fields.items():
            key = key.replace("rightweapon", hand + "weapon")
            ext = "hfx" if key.endswith("_m2model") else "wav"
            visuals.append(f"{key} = gs_pack_{asset}.{ext}")
            if key.endswith("weapon_m2model"):
                visuals.append(f"{key.removesuffix('_m2model')}_offset = 1.2 0 .3")
        visuals.append("")
    if ranged_pairs:
        effect = 1000000009
        overrides += [f"[effect {effect}]", f"landing_spell_visual = {effect}", ""]
        visuals += [f"[spell_visual {effect}]", f"cast_{hand}weapon_m2model = gs_pack_muzzle.hfx",
                    f"cast_{hand}weapon_offset = 1.2 0 .3", "cast_sound = gs_pack_gunshot.wav", ""]
        (folder/"ranged_launch.txt").write_text(
            "# equipped weapon IT, confirmed projectile IT, effect\n" +
            "".join(f"{w} {p} {effect}\n" for w, p in ranged_pairs), encoding="ascii", newline="\n")
    if overrides:
        (folder/"eqspell_overrides.txt").write_text("\n".join(overrides), encoding="ascii", newline="\n")
        (folder/"spell_visuals.txt").write_text("\n".join(visuals), encoding="ascii", newline="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="texture pack root outside the source tree")
    for name in MODELS:
        parser.add_argument("--"+name.replace("_", "-"), type=int, metavar="IT_NUMBER")
    effects_names = ("ranged", "fan", "dead_eye", "loaded", "ricochet")
    for name in effects_names:
        parser.add_argument("--"+name.replace("_", "-")+"-spell", type=int, metavar="SPELL_ID")
    parser.add_argument("--hand", choices=("left", "right"), default="left", help="attachment used by server wear updates")
    parser.add_argument("--ordinary-shot", action="store_true",
                        help="bind a cosmetic cue to server-confirmed ammo launches instead of a shot spell")
    parser.add_argument("--held-pitch", type=int, default=90, metavar="DEGREES",
                        help="pistol-only rotation about +Y in the hand frame (default: 90)")
    args = parser.parse_args()
    if not -180 <= args.held_pitch <= 180:
        parser.error("held pitch must be between -180 and 180 degrees")
    spell_ids = {n: getattr(args, n+"_spell") for n in effects_names}
    given = [n for n in spell_ids.values() if n is not None]
    if len(set(given)) != len(given) or any(not 1 <= n <= 2147483647 for n in given):
        parser.error("spell IDs must be distinct positive signed 32-bit integers")
    numbers = [getattr(args, name) for name in MODELS]
    bound = [n for n in numbers if n is not None]
    if len(set(bound)) != len(bound) or any(not 1 <= n <= 2147483647 for n in bound):
        parser.error("model numbers must be distinct positive signed 32-bit integers")
    ranged_pairs = []
    if args.ordinary_shot:
        if args.ranged_spell or args.bullet is None or not any(numbers[:3]):
            parser.error("--ordinary-shot needs a mapped pistol and bullet, and cannot be used with --ranged-spell")
        ranged_pairs = [(n, args.bullet) for n in numbers[:3] if n is not None]
    # Never put the resulting assets in a checkout, even when invoked from tools/.
    output = args.output.resolve()
    if any((p / ".git").exists() for p in (output, *output.parents)):
        parser.error("output must be outside any Git checkout")
    if output.exists() and (not output.is_dir() or any(output.iterdir())):
        parser.error("choose a new or empty output folder; existing packs are not overwritten")
    models, materials, icons, sounds, unmapped = [output / p for p in
        ("models/items", "item-materials", "ui/icons", "m2", "unmapped")]
    for folder in (models, materials, icons, sounds, unmapped):
        folder.mkdir(parents=True, exist_ok=True)
    for name, number in zip(MODELS, numbers):
        model(name).glb(models / f"it{number}.glb" if number is not None else unmapped / f"{name}.glb")
    if any(numbers[:3]):
        (models/"held_pitch.txt").write_text("# pistol IT number, grip pitch in degrees\n" +
            "".join(f"{n} {args.held_pitch}\n" for n in numbers[:3] if n is not None),
            encoding="ascii", newline="\n")
    for name, (rgb, _, roughness) in PALETTE.items():
        png(materials / f"gs_pack_{name}.png", 2, 2, bytes(rgb)*4)
        png(materials / f"gs_pack_{name}.r.png", 2, 2, bytes([round(255*roughness)])*12)
    for name in (*MODELS, "class", "fan_the_hammer", "dead_eye", "loaded_to_the_gills", "ricochet"):
        icon(icons / f"gs_pack_{name}.png", name)
    for name in ("gunshot", "hammer_cock", "reload_click", "ricochet", "bullet_impact"):
        sound(sounds / f"gs_pack_{name}.wav", name)
    aimed_shot(sounds)
    effects(sounds, spell_ids, args.hand, ranged_pairs)


if __name__ == "__main__":
    main()
