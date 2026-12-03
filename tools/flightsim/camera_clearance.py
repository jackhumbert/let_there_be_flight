"""Checks that the roof camera (the flight camera's custom view, VehicleFlight.reds EnterCustomCamera) sees past the car
it sits on, for every vanilla car and bike appearance, without the game.

    python -I tools/flightsim/camera_clearance.py [check] [--table <tsv>] [-v]        # ctest runs this
    python -I tools/flightsim/camera_clearance.py prepare [--work <dir>]             # the game's files to <work>
    python -I tools/flightsim/camera_clearance.py bake [--work <dir>] [--only <text>] [--views <dir>] [--parts <json>]
    python tools/flightsim/camera_clearance.py place [--work <dir>] [--only <text>]  # clear the blocked ones, then bake

Where the camera goes comes from LTBF's own sources, never copied here: the default bone (FlightConfiguration.hpp
flightCameraBone), each configuration class's flightCameraBone / flightCameraOffset (the redscript class and the
classes it extends; FlightConfiguration_<appearance> overrides included), the per-appearance placements over them
(src/red4ext/FlightCameraPlacements.inc, used where the class sets no offset of its own), the FPVCameraOffset setting's default and
fpvCameraPitchOffset (FlightSettings.reds). The camera point, in the car's frame, is the CustomFlightCamera slot that
FlightConfiguration.cpp AddSlots puts on that bone of vehicle_slots' rig (the rig's origin when the rig lacks the
bone, as the game does), plus V's head over the seat (HEAD: the first person camera hangs from it) and
FPVCameraOffset; it looks along the car's forward axis, pitched by the pitch offset and V's head (HEAD_PITCH).

prepare unbundles every car and bike entity template vehicle_slots.tsv names, their appearance files and rigs from
the game (WolvenKit CLI, paths.GAME / paths.WOLVENKIT), serializes them, and exports every mesh their visible
components use to glb from paths.DEPOT (LOD 0, one glTF mesh per chunk). About 15 minutes; several GB in <work>.

bake places each appearance's visible mesh components (the template's and the appearance's, through their
parentTransform bindings, chunkMask applied; shadow meshes, glass and the appearance proxy left out), draws them
from the camera point and writes camera_clearance.tsv: per template and group of appearances with the same
geometry, the share of the view the car covers, both regions taken in the car's frame so that the camera's pitch only
decides how much of them is on screen (centre: within CENTRE_DEG of the car's forward axis; ahead: higher than
AHEAD_DEG below the car's horizontal plane, where a hood is not; all: the whole frame), the nearest car surface, the
parts that cover the centre and ahead most, and the camera inputs it was baked with. --views writes each group's view as a png (car parts dark),
--parts the visible components' names of every appearance as json, for the in-game check that hides them.

place finds, for every group whose camera is blocked, the smallest move of its camera that clears it (forward along
the car, then up as far as needed, plus a margin) and writes it per appearance to FlightCameraPlacements.inc, which
IFlightConfiguration::Setup applies; bake again afterwards.

check reads the table and fails when the camera inputs in LTBF's sources are not the ones the table was baked with
(bake again), or when a group's camera is blocked: anything of the car in the centre of the view, more than
MAX_AHEAD of the view ahead covered, the camera within MIN_NEAR of a surface (it clips through), or more than
MAX_ALL of the whole view covered (the camera is inside the car). ALLOW holds what it lets pass, each with its
reason; an entry that matches nothing fails the check until it is removed.
"""

import argparse
import json
import math
import os
import re
import struct
import subprocess
import sys
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))  # tools/, for common
import rig_geometry as rg  # noqa: E402
from thruster_slots import Ltbf, strip_comments  # noqa: E402

REPO = os.path.dirname(os.path.dirname(HERE))
HPP = os.path.join(REPO, "src", "red4ext", "FlightConfiguration.hpp")
PLACEMENTS = os.path.join(REPO, "src", "red4ext", "FlightCameraPlacements.inc")
SETTINGS = os.path.join(REPO, "src", "redscript", "Flight", "FlightSettings.reds")
SLOTS = os.path.join(HERE, "vehicle_slots.tsv")
TABLE = os.path.join(HERE, "camera_clearance.tsv")

# the view: the game's default field of view (80, horizontal at 16:9) and a frame small enough to bake quickly
HFOV_DEG = 80.0
ASPECT = 16.0 / 9.0
WIDTH, HEIGHT = 192, 108
NEAR = 0.02  # m, the near plane parts are clipped at
# The first person camera hangs from V's head, and EnterCustomCamera sets its position from there: the camera ends up
# at the slot plus V's head above the seat plus FPVCameraOffset. The head's height over the seat depends on how V sits
# in each car: 0.69 to 0.79 m measured in game over six cars (Galena G240 the lowest, Alvarado Delegate the highest);
# the median is used (the lowest flagged cars whose view was clear in game).
HEAD = (0.0, 0.0, 0.75)
# The camera also takes V's head's pitch: in game it looked 8 to 10 degrees down from the car's forward axis in most
# readings (level in a few), with the car level and fpvCameraPitchOffset 0. The lowest is used, where the hood and the
# roof's front edge block the most.
HEAD_PITCH = -10.0
CENTRE_DEG = 15.0  # the centre of the view: within this of its axis
AHEAD_DEG = 10.0  # the view ahead: higher than this below the car's horizontal plane (a hood below it is fine)

# what check allows
MAX_CENTRE = 0.02  # a hood edge at the bottom of the centre is fine; the Delegate's front (8%) is not
MAX_AHEAD = 0.03
MAX_ALL = 0.6
MIN_NEAR = 0.08  # m

COLUMNS = ["template", "name", "appearances", "class", "bone", "camera", "centre", "ahead", "all", "near", "parts",
           "inputs"]

# what check lets pass: (template file, appearance or "*") -> reason
ALLOW = {
    ("panam_army_truck.ent", "*"): "the camera (2.3 m up, on roof_border_front) is inside the truck's body, and "
                                   "nothing within PLACE_UP up and PLACE_FORWARD forward clears it (place)",
}

MESH_TYPES = {"entMeshComponent", "entSkinnedMeshComponent", "entPhysicalMeshComponent",
              "entGarmentSkinnedMeshComponent", "entMorphTargetSkinnedMeshComponent", "entPhysicalSkinnedMeshComponent"}
SEE_THROUGH = re.compile(r"shadow|crystaldome|crystal_dome_fx|fx_cutout|glass|window|_decal|holo", re.I)


# ---------------------------------------------------------------- the camera, from LTBF's sources

def vector3(text):
    return tuple(float(v.strip().rstrip("fd")) for v in text.split(","))


class Camera:
    """Where LTBF puts the roof camera: the default bone, each configuration class's bone and offset, the settings."""

    def __init__(self):
        self.ltbf = Ltbf()
        with open(HPP, encoding="utf-8") as f:
            hpp = strip_comments(f.read())
        self.default_bone = re.search(r'CName\s+flightCameraBone\s*=\s*"(\w+)"', hpp).group(1)
        m = re.search(r"Vector3\s+flightCameraOffset\s*=\s*RED4ext::Vector3\(([^)]*)\)", hpp)
        self.default_offset = vector3(m.group(1)) if m else (0.0, 0.0, 0.0)
        with open(SETTINGS, encoding="utf-8") as f:
            settings = strip_comments(f.read())
        m = re.search(r'SetVector3\(\s*"FPVCameraOffset"\s*,([^)]*)\)', settings)
        self.fpv_offset = vector3(m.group(1)) if m else (0.0, 0.0, 0.0)
        m = re.search(r"fpvCameraPitchOffset\s*:\s*Float\s*=\s*(-?[\d.]+)", settings)
        self.pitch = float(m.group(1)) if m else 0.0
        self.placements = {}
        if os.path.exists(PLACEMENTS):
            with open(PLACEMENTS, encoding="utf-8") as f:
                for m in re.finditer(r'LTBF_CAMERA_PLACEMENT\("(\w+)",([^)]*)\)', f.read()):
                    self.placements[m.group(1)] = vector3(m.group(2))

    def class_sets_offset(self, cls):
        """True when the class (or a base) sets flightCameraOffset in OnSetup, which wins over a placement."""
        while cls in self.ltbf.classes:
            if re.search(r"flightCameraOffset\s*=", self.ltbf.classes[cls][1]):
                return True
            cls = self.ltbf.classes[cls][0]
        return False

    def camera_of(self, cls, appearance):
        """(bone, offset) of an appearance's camera: the class's, over the appearance's placement (PLACEMENTS)."""
        if cls == "-":
            return self.default_bone, self.placements.get(appearance, self.default_offset)
        bone, offset = self.of_class(cls)
        if not self.class_sets_offset(cls) and appearance in self.placements:
            offset = self.placements[appearance]
        return bone, offset

    def of_class(self, cls):
        """(bone, offset) a configuration class sets up: its own assignments over its bases'."""
        chain = []
        while cls in self.ltbf.classes:
            chain.append(cls)
            cls = self.ltbf.classes[cls][0]
        bone, offset = self.default_bone, self.default_offset
        for c in reversed(chain):
            body = self.ltbf.classes[c][1]
            m = re.findall(r'flightCameraBone\s*=\s*n"(\w+)"', body)
            bone = m[-1] if m else bone
            m = re.findall(r"flightCameraOffset\s*=\s*new\s+Vector3\(([^)]*)\)", body)
            offset = vector3(m[-1]) if m else offset
        return bone, offset

    def configuration(self, kind, bound, appearance):
        """The class FlightConfiguration.cpp picks: a FlightConfiguration_<appearance> override first."""
        if self.ltbf.override_prefix:
            name = self.ltbf.override_prefix + appearance
            if name in self.ltbf.configurations:
                return name
        return self.ltbf.pick(kind, bound)[0]

    def inputs(self, bone, offset):
        """The camera inputs a table row records, so check can tell a stale table."""
        return f"{bone};{num(offset)};{num(self.fpv_offset)};{num(HEAD)};{self.pitch + HEAD_PITCH:g};{HFOV_DEG:g}"


def num(values):
    return ",".join(f"{v:.3f}".rstrip("0").rstrip(".") if abs(v) >= 5e-4 else "0" for v in values)


# ---------------------------------------------------------------- check

def load_slots(path=SLOTS):
    """{template file: (kind, display name)} for every car and bike vehicle_slots.tsv lists."""
    out = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or "\t" not in line:
                continue
            tpl, kind, name, data = line.rstrip("\n").split("\t")[:4]
            if kind != "T":
                continue
            fields = data.split(" ")
            if len(fields) > 1 and fields[1] in ("car", "bike"):
                out[name] = (fields[1], " ".join(fields[6:]))
    return out


def read_table(path):
    rows = []
    with open(path, encoding="utf-8") as f:
        header = None
        for line in f:
            if line.startswith("#"):
                continue
            cells = line.rstrip("\n").split("\t")
            if header is None:
                header = cells
                continue
            rows.append(dict(zip(header, cells)))
    return rows


def blocked(r):
    """Why a table row's camera is blocked ([] when it is not)."""
    why = []
    if float(r["centre"]) > MAX_CENTRE:
        why.append(f"{float(r['centre']):.1%} of the view's centre covered")
    if float(r["ahead"]) > MAX_AHEAD:
        why.append(f"{float(r['ahead']):.1%} of the view ahead covered")
    if float(r["near"]) < MIN_NEAR:
        why.append(f"a surface {float(r['near']):.2f} m from the camera")
    if float(r["all"]) > MAX_ALL:
        why.append(f"{float(r['all']):.0%} of the view covered (inside the car)")
    return why


def check(args):
    """One line a template whose camera is blocked in any of its appearances: the worst group, the parts in the way,
    and how many of its appearances are blocked (-v lists every group)."""
    cam = Camera()
    rows = read_table(args.table)
    slots = load_slots()
    problems, used, stale = [], set(), []
    by_template = defaultdict(list)
    for r in rows:
        by_template[r["template"]].append(r)
    for name in sorted(set(slots) - set(by_template)):
        problems.append(f"{name}: not in the table (bake again)")
    for name, group in sorted(by_template.items()):
        bad = []
        for r in group:
            apps = r["appearances"].split(",")
            bone, offset = cam.camera_of(r["class"], apps[0])
            if r["inputs"] != cam.inputs(bone, offset):
                stale.append(f"{name} {r['appearances'][:60]}: baked with camera {r['inputs']}, LTBF now has "
                             f"{cam.inputs(bone, offset)}")
                continue
            why = blocked(r)
            if not why:
                continue
            allowed = [k for k in ALLOW if k[0] == name and (k[1] == "*" or k[1] in apps)]
            if allowed:
                used.update(allowed)
                continue
            bad.append((float(r["centre"]) + float(r["ahead"]), len(apps), r, why))
            if args.verbose:
                print(f"  {name} {r['appearances'][:80]}: {'; '.join(why)}; {r['parts']}")
        if bad:
            _, _, r, why = max(bad, key=lambda b: b[0])
            count = sum(b[1] for b in bad)
            total = sum(len(g["appearances"].split(",")) for g in group)
            problems.append(f"{name} [{r['name'] or '?'}] {count} of {total} appearances: {'; '.join(why)}; camera at "
                            f"{r['camera']} on {r['bone']}; in the way: {r['parts']}")
    for k in sorted(set(ALLOW) - used):
        problems.append(f"ALLOW {k} matches nothing any more: remove it")
    if stale:
        problems.insert(0, f"{len(stale)} groups baked with other camera inputs than LTBF's (bake again), e.g. {stale[0]}")
    print(f"{len(by_template)} templates, {len(rows)} template and appearance groups: {len(problems)} problems")
    for p in problems:
        print("  " + p)
    return 1 if problems else 0


# ---------------------------------------------------------------- prepare (needs the game)

class Work:
    def __init__(self, folder):
        from common import paths
        self.paths = paths
        self.folder = folder
        self.raw = os.path.join(folder, "raw")
        self.json = os.path.join(folder, "json")
        self.meshraw = os.path.join(folder, "meshraw")
        self.glb = os.path.join(folder, "glb")

    def wk(self, *args):
        r = subprocess.run([self.paths.WOLVENKIT, *args], capture_output=True, text=True)
        if r.returncode:
            print(f"WolvenKit {args[0]} exited {r.returncode}: {r.stdout[-300:]} {r.stderr[-300:]}")
        return r

    def archives(self):
        pc = os.path.join(self.paths.GAME, "archive", "pc")
        return [os.path.join(pc, "content"), os.path.join(pc, "ep1")]

    def unbundle(self, depot_paths, out):
        todo = sorted({p for p in depot_paths if p and not os.path.exists(os.path.join(out, p))})
        for i in range(0, len(todo), 60):
            rx = "^(" + "|".join(re.escape(p) for p in todo[i:i + 60]) + ")$"
            self.wk("unbundle", *self.archives(), "-o", out, "-r", rx)

    def serialize(self, depot_paths):
        by_dir = defaultdict(list)
        for p in depot_paths:
            if os.path.exists(os.path.join(self.raw, p)) and not os.path.exists(self.json_of(p)):
                by_dir[os.path.dirname(p)].append(os.path.join(self.raw, p))
        for d, files in by_dir.items():
            os.makedirs(os.path.join(self.json, d), exist_ok=True)
            for i in range(0, len(files), 60):
                self.wk("cr2w", "-s", *files[i:i + 60], "-o", os.path.join(self.json, d))

    def json_of(self, depot_path):
        return os.path.join(self.json, depot_path + ".json")

    def load(self, depot_path):
        return rg.load_json(self.json_of(depot_path))

    def glb_of(self, depot_path):
        return os.path.join(self.glb, os.path.splitext(depot_path)[0] + ".glb")


def depot(ref):
    """A ResourcePath's depot path, "" when it is a bare hash or empty."""
    if not isinstance(ref, dict):
        return ""
    dp = ref.get("DepotPath", ref)
    return dp.get("$value", "") if isinstance(dp, dict) and dp.get("$storage") == "string" else ""


def unwrap(c):
    return c.get("Data", c) if isinstance(c, dict) and "HandleId" in c else c


def prepare(args):
    work = Work(args.work)
    os.makedirs(args.work, exist_ok=True)
    names = {n.lower() for n in load_slots()}
    listing = work.wk("archive", *work.archives(), "-l", "-r", r"(?i)\.ent$").stdout
    ents = sorted({p.strip() for p in listing.splitlines() if p.strip().lower().endswith(".ent")
                   and rg.basename(p.strip()).lower() in names})
    print(f"{len(ents)} entity templates")
    work.unbundle(ents, work.raw)
    work.serialize(ents)
    apps, rigs = set(), set()
    for e in ents:
        r = work.load(e)["Data"]["RootChunk"]
        apps.update(depot(a["appearanceResource"]) for a in r.get("appearances", []))
        rigs.update(depot(c["rig"]) for c in r["components"] if "rig" in c)
    apps.discard("")
    rigs.discard("")
    print(f"{len(apps)} appearance files, {len(rigs)} rigs")
    work.unbundle(apps | rigs, work.raw)
    work.serialize(sorted(apps | rigs))
    meshes = set()
    for e in ents:
        meshes.update(depot(c.get("mesh")) for c in work.load(e)["Data"]["RootChunk"]["components"]
                      if c.get("$type") in MESH_TYPES)
    for a in apps:
        for ap in work.load(a)["Data"]["RootChunk"]["appearances"]:
            meshes.update(depot(unwrap(c).get("mesh")) for c in unwrap(ap).get("components", [])
                          if unwrap(c).get("$type") in MESH_TYPES)
    meshes.discard("")
    print(f"{len(meshes)} meshes")
    missing = []
    for m in sorted(meshes):
        src = os.path.join(work.paths.DEPOT, m)
        dst = os.path.join(work.meshraw, m)
        if os.path.exists(dst) or os.path.exists(work.glb_of(m)):
            continue
        if os.path.exists(src):
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(src, "rb") as fi, open(dst, "wb") as fo:
                fo.write(fi.read())
        else:
            missing.append(m)
    work.unbundle(missing, work.meshraw)
    os.makedirs(work.glb, exist_ok=True)
    work.wk("export", work.meshraw, "-o", work.glb)
    with open(os.path.join(args.work, "templates.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(ents) + "\n")
    print(f"done: {args.work}")


# ---------------------------------------------------------------- bake

def read_glb(path):
    """{chunk index: (vertices Nx3 in the game's model frame, triangles Mx3)} of a WolvenKit glb export."""
    import numpy as np
    with open(path, "rb") as f:
        data = f.read()
    n = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + n])
    binary = data[20 + n + 8:]
    types = {5121: np.uint8, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
    widths = {"SCALAR": 1, "VEC3": 3}

    def accessor(i):
        a = doc["accessors"][i]
        view = doc["bufferViews"][a["bufferView"]]
        dt = np.dtype(types[a["componentType"]])
        width = widths[a["type"]]
        start = view.get("byteOffset", 0) + a.get("byteOffset", 0)
        stride = view.get("byteStride", dt.itemsize * width)
        raw = np.frombuffer(binary, dtype=np.uint8, count=stride * (a["count"] - 1) + dt.itemsize * width, offset=start)
        rows = np.lib.stride_tricks.as_strided(raw, shape=(a["count"], dt.itemsize * width), strides=(stride, 1))
        return np.ascontiguousarray(rows).view(dt).reshape(a["count"], width)

    out = {}
    for mesh in doc["meshes"]:
        m = re.match(r"submesh_(\d+)_LOD_1$", mesh.get("name", ""))
        if not m:
            continue
        for prim in mesh["primitives"]:
            v = accessor(prim["attributes"]["POSITION"]).astype(np.float64)
            # glTF is +Y up; the game is +Z up, +Y forward: (x, y, z) game = (x, -z, y) glTF
            v = np.stack([v[:, 0], -v[:, 2], v[:, 1]], axis=1)
            t = accessor(prim["indices"]).reshape(-1, 3).astype(np.int64)
            out[int(m.group(1))] = (v, t)
    return out


class Appearance(rg.Template):
    """An entity template with one appearance's components added, placed through their bindings."""

    def __init__(self, template, app_root, app_name):
        self.__dict__.update({k: v for k, v in template.__dict__.items()})
        self.components = dict(template.components)
        self.handles = dict(template.handles)
        self.placed, self.posed = {}, dict(template.posed)
        self.visible = []
        if app_root is None:
            return
        handles = {}

        def walk(o):
            if isinstance(o, dict):
                if "HandleId" in o:
                    handles[o["HandleId"]] = o.get("Data")
                for v in o.values():
                    walk(v)
            elif isinstance(o, list):
                for v in o:
                    walk(v)
        walk(app_root)
        for a in app_root["Data"]["RootChunk"]["appearances"]:
            a = unwrap(a)
            if a["name"]["$value"] != app_name:
                continue
            for c in a.get("components", []):
                c = unwrap(c)
                if isinstance(c, dict) and "name" in c:
                    c["_app"] = True  # its handle references are the appearance file's
                    self.components[c["name"]["$value"]] = c
        self.app_handles = handles

    def binding(self, c):
        p = c.get("parentTransform")
        if not p:
            return None
        if "HandleRefId" in p:
            b = getattr(self, "app_handles", {}).get(p["HandleRefId"]) if c.get("_app") else None
            b = b or self.handles.get(p["HandleRefId"])
        else:
            b = p.get("Data")
        return b if b and b.get("$type") == "entHardTransformBinding" else None


def visible_parts(t):
    """(component name, mesh depot path, chunk mask, placement, scale) of the components that draw the car."""
    out = []
    for name, c in t.components.items():
        if c.get("$type") not in MESH_TYPES or not c.get("isEnabled", 1):
            continue
        mesh = depot(c.get("mesh"))
        if not mesh or SEE_THROUGH.search(name) or SEE_THROUGH.search(rg.basename(mesh)):
            continue
        mask = int(c.get("chunkMask", "18446744073709551615"))
        s = c.get("visualScale") or {"X": 1, "Y": 1, "Z": 1}
        out.append((name, mesh, mask, t.place(name), (s["X"], s["Y"], s["Z"])))
    return sorted(out)


def camera_point(t, bone, offset, fpv):
    """The camera point in the car's frame: the CustomFlightCamera slot on vehicle_slots' rig, plus V's head over the
    seat (HEAD) and FPVCameraOffset."""
    vs = t.components.get("vehicle_slots")
    b = t.binding(vs) if vs else None
    rig_name = b["bindName"]["$value"] if b else t.slot_rig()
    pose = (t.rig_of(rig_name) or {}).get(bone)
    found = pose is not None
    slot = rg.compose(rg.compose(t.place(rig_name), pose or rg.IDENTITY), (tuple(offset), (0.0, 0.0, 0.0, 1.0)))
    return tuple(p + o + h for p, o, h in zip(slot[0], fpv, HEAD)), found


class Renderer:
    def __init__(self, work):
        self.work, self.cache = work, {}

    def mesh(self, depot_path):
        if depot_path not in self.cache:
            path = self.work.glb_of(depot_path)
            self.cache[depot_path] = read_glb(path) if os.path.exists(path) else None
        return self.cache[depot_path]

    def view(self, parts, eye, pitch_deg):
        """The id image (0 = sky, i + 1 = parts[i]) and the nearest surface, seen from eye along +Y."""
        import numpy as np
        from PIL import Image, ImageDraw
        p = math.radians(pitch_deg)
        fwd = np.array([0.0, math.cos(p), math.sin(p)])
        up = np.array([0.0, -math.sin(p), math.cos(p)])
        right = np.array([1.0, 0.0, 0.0])
        tx = math.tan(math.radians(HFOV_DEG) / 2)
        ty = tx / ASPECT
        eye = np.array(eye)
        tris, ids, depths, nearest, missing = [], [], [], 1e9, []
        for i, (name, mesh, mask, (pos, q), scale) in enumerate(parts):
            chunks = self.mesh(mesh)
            if chunks is None:
                missing.append(mesh)
                continue
            for k, (v, t) in chunks.items():
                if k < 64 and not mask >> k & 1:
                    continue
                w = v * np.array(scale)
                w = rotate(q, w) + np.array(pos) - eye
                d = np.sqrt((w ** 2).sum(1))
                if not len(d):
                    continue
                nearest = min(nearest, float(d.min()))
                c = np.stack([w @ right, w @ fwd, w @ up], axis=1)  # x right, y depth, z up
                tri = c[t]
                keep = (tri[:, :, 1] > NEAR).any(1) & (np.abs(tri).max((1, 2)) < 50)
                tri = tri[keep]
                if len(tri):
                    tris.append(tri)
                    ids.append(np.full(len(tri), i + 1))
                    depths.append(tri[:, :, 1].mean(1))
        img = Image.new("I", (WIDTH, HEIGHT), 0)
        if tris:
            tris, ids, depths = np.concatenate(tris), np.concatenate(ids), np.concatenate(depths)
            order = np.argsort(-depths)  # far to near: the nearest part keeps the pixel
            tris, ids = tris[order], ids[order]
            # projected to pixels, every vertex at once; only triangles crossing the near plane are clipped one by one
            front = (tris[:, :, 1] >= NEAR).all(1)
            y = np.where(tris[:, :, 1] >= NEAR, tris[:, :, 1], NEAR)
            px = (tris[:, :, 0] / (y * tx) + 1) * WIDTH / 2
            py = (1 - tris[:, :, 2] / (y * ty)) * HEIGHT / 2
            inside = ~((px < 0).all(1) | (px > WIDTH).all(1) | (py < 0).all(1) | (py > HEIGHT).all(1))
            draw = ImageDraw.Draw(img)
            points = np.stack([px, py], axis=2).tolist()
            for j in np.nonzero(inside | ~front)[0]:
                if front[j]:
                    draw.polygon([tuple(v) for v in points[j]], fill=int(ids[j]))
                    continue
                poly = clip_near(tris[j])
                if len(poly) >= 3:
                    draw.polygon([((x / (yy * tx) + 1) * WIDTH / 2, (1 - z / (yy * ty)) * HEIGHT / 2) for x, yy, z in poly],
                                 fill=int(ids[j]))
        return np.array(img, dtype=np.int32), nearest, missing


def rotate(q, v):
    import numpy as np
    x, y, z, w = q
    u = np.array([x, y, z])
    t = 2 * np.cross(u, v)
    return v + w * t + np.cross(u, t)


def clip_near(tri):
    """A triangle (camera frame, y depth) clipped to y >= NEAR, as a polygon."""
    out = []
    for a, b in zip(tri, list(tri[1:]) + [tri[0]]):
        ina, inb = a[1] >= NEAR, b[1] >= NEAR
        if ina:
            out.append(a)
        if ina != inb:
            s = (NEAR - a[1]) / (b[1] - a[1])
            out.append(a + (b - a) * s)
    return out


def masks(pitch_deg):
    """The centre and ahead regions of the frame, for a camera pitched pitch_deg from the car's forward axis: each
    pixel's direction in the car's frame (x right, y forward, z up)."""
    import numpy as np
    tx = math.tan(math.radians(HFOV_DEG) / 2)
    ty = tx / ASPECT
    xs = ((np.arange(WIDTH) + 0.5) / WIDTH * 2 - 1) * tx
    ys = (1 - (np.arange(HEIGHT) + 0.5) / HEIGHT * 2) * ty
    gx, gz = np.meshgrid(xs, ys)
    p = math.radians(pitch_deg)
    fy, fz = math.cos(p), math.sin(p)  # forward
    uy, uz = -math.sin(p), math.cos(p)  # up
    dx, dy, dz = gx, fy + gz * uy, fz + gz * uz
    length = np.sqrt(dx ** 2 + dy ** 2 + dz ** 2)
    centre = np.degrees(np.arccos(np.clip(dy / length, -1, 1))) <= CENTRE_DEG
    ahead = np.degrees(np.arcsin(dz / length)) >= -AHEAD_DEG
    return centre, ahead


def groups(work, cam, only=None):
    """Every template's appearances, grouped by what the camera sees (same class, camera point and visible parts):
    (template, display name, members), members [(appearance, Appearance, parts, class, bone, offset, eye, found)]."""
    slots = load_slots()
    rigs = FlatRigs(work)
    with open(os.path.join(work.folder, "templates.txt"), encoding="utf-8") as f:
        ents = [line.strip() for line in f if line.strip()]
    for e in ents:
        name = rg.basename(e)
        if name not in slots or (only and only.lower() not in (name + " " + slots[name][1]).lower()):
            continue
        kind, display = slots[name]
        t = rg.Template(work.json_of(e), rigs)
        apps = dict(sorted(t.appearances.items()))  # appearance name -> (app file, appearance name in it)
        app_paths = {depot(a["appearanceResource"]): None for a in work.load(e)["Data"]["RootChunk"].get("appearances", [])}
        roots = {rg.basename(p): (work.load(p) if os.path.exists(work.json_of(p)) else None) for p in app_paths if p}
        found_groups = defaultdict(list)
        if not apps:
            apps = {"None": (None, None)}
        for full, (app_file, app_name) in apps.items():
            a = Appearance(t, roots.get(app_file), app_name)
            parts = visible_parts(a)
            bound = {s for _, c in a.components.items() if (b := a.binding(c))
                     for s in [b.get("slotName", {}).get("$value", "None")]}
            cls = cam.configuration(kind, bound, full) or "-"
            bone, offset = cam.camera_of(cls, full)
            eye, found = camera_point(a, bone, offset, cam.fpv_offset)
            key = (cls, bone, tuple(round(v, 4) for v in eye),
                   tuple((n, m, k, tuple(round(x, 4) for x in pl[0]), tuple(round(x, 4) for x in pl[1]), s)
                         for n, m, k, pl, s in parts))
            found_groups[key].append((full, a, parts, cls, bone, offset, eye, found))
        for members in found_groups.values():
            yield name, display, members


def look(renderer, parts, eye, pitch, centre, ahead):
    """What the camera at eye sees of the car: (ids, centre, ahead, all, nearest, missing meshes)."""
    ids, nearest, missing = renderer.view(parts, eye, pitch)
    covered = ids > 0
    return ids, float(covered[centre].mean()), float(covered[ahead].mean()), float(covered.mean()), nearest, missing


def clear(c, a, w, near):
    return not blocked({"centre": c, "ahead": a, "all": w, "near": min(near, 9.99)})


def bake(args):
    import numpy as np
    work = Work(args.work)
    cam = Camera()
    renderer = Renderer(work)
    pitch = cam.pitch + HEAD_PITCH
    centre, ahead = masks(pitch)
    rows, part_names = [], {}
    if args.views:
        os.makedirs(args.views, exist_ok=True)
    for name, display, members in groups(work, cam, args.only):
        for m in members:
            part_names[m[0]] = [n for n, *_ in m[2]]
        full, a, parts, cls, bone, offset, eye, found = members[0]
        ids, c, ah, w, nearest, missing = look(renderer, parts, eye, pitch, centre, ahead)
        covered = ids > 0
        seen = ahead | centre  # where the car may not be: the parts there, by their share of it
        counts = np.bincount(ids[covered & seen].ravel(), minlength=len(parts) + 1)
        top = [f"{parts[i - 1][0]}:{counts[i] / seen.sum():.3f}" for i in np.argsort(-counts)[:3] if i and counts[i]]
        row = {"template": name, "name": display, "appearances": ",".join(sorted(m[0] for m in members)),
               "class": cls, "bone": bone + ("" if found else " (missing)"), "camera": num(eye),
               "centre": f"{c:.4f}", "ahead": f"{ah:.4f}", "all": f"{w:.4f}", "near": f"{min(nearest, 9.99):.3f}",
               "parts": ",".join(top) or "-", "inputs": cam.inputs(bone, offset)}
        rows.append(row)
        flag = "BLOCKED" if blocked(row) else "ok"
        print(f"{flag:7} {name} [{display}] {len(members)} app(s): centre {row['centre']} ahead {row['ahead']} "
              f"near {row['near']} {row['parts']}" + (f" ({len(missing)} meshes missing)" if missing else ""))
        if args.views:
            save_view(ids, centre, ahead, os.path.join(args.views, f"{flag}_{name}_{members[0][0]}.png"))
    if args.parts:
        with open(args.parts, "w", encoding="utf-8", newline="\n") as f:
            json.dump(part_names, f, indent=0, sort_keys=True)
    if args.only:
        print(f"{len(rows)} groups (--only: table not written)")
        return 0
    with open(args.table, "w", encoding="utf-8", newline="\n") as f:
        f.write("# generated by tools/flightsim/camera_clearance.py bake from the game's vehicle templates, appearances, "
                "rigs and meshes; columns in its docstring\n")
        f.write("\t".join(COLUMNS) + "\n")
        for r in sorted(rows, key=lambda r: (r["template"], r["appearances"])):
            f.write("\t".join(r[c] for c in COLUMNS) + "\n")
    print(f"{len(rows)} groups to {args.table}")
    return 0


# the moves place tries, in the car's frame (m): forward along the car (+Y), and up as far as needed (binary search)
PLACE_FORWARD = (0.0, 0.2, 0.4, 0.6, 0.8, 1.0)
PLACE_UP = 1.0  # the most it lifts a camera on its roof bone
PLACE_UP_NO_BONE = 4.5  # from the rig's origin, when the rig has no roof bone: a coach's roof is about 3.5 m up
PLACE_STEP = 0.02  # m, the search's resolution
PLACE_MARGIN = 0.05  # m added above the lowest clear point, for the gap between the offline view and the game's


def place(args):
    """For every group whose camera is blocked, the smallest move (forward, then up as far as needed) that clears it,
    written as flightCameraOffset per appearance to PLACEMENTS. Run from the placements LTBF has now, so a run adds
    to them; a group it cannot clear is left out and reported (ALLOW it, with the reason)."""
    import numpy as np
    work = Work(args.work)
    cam = Camera()
    renderer = Renderer(work)
    pitch = cam.pitch + HEAD_PITCH
    centre, ahead = masks(pitch)
    placements = dict(cam.placements)
    unsolved, moved = [], 0
    for name, display, members in groups(work, cam, args.only):
        full, a, parts, cls, bone, offset, eye, found = members[0]
        if cam.class_sets_offset(cls):
            continue  # the class places its camera itself (OnSetup runs after the placement)
        _, c, ah, w, nearest, _ = look(renderer, parts, eye, pitch, centre, ahead)
        if clear(c, ah, w, nearest):
            continue
        # the slot's offset is in the bone's frame: eye(offset) is affine, so a move in the car's frame maps back
        base = np.array(camera_point(a, bone, (0.0, 0.0, 0.0), cam.fpv_offset)[0])
        m = np.array([np.array(camera_point(a, bone, tuple(e), cam.fpv_offset)[0]) - base for e in np.eye(3)]).T
        top = PLACE_UP if found else PLACE_UP_NO_BONE

        def ok(dy, dz):
            r = look(renderer, parts, tuple(np.array(eye) + (0.0, dy, dz)), pitch, centre, ahead)
            return clear(*r[1:5])

        best = None
        for dy in PLACE_FORWARD:
            if best and dy >= math.hypot(*best):
                break  # nothing further forward can be a smaller move
            if not ok(dy, top):
                continue
            lo, hi = 0.0, top  # lo blocked (or untried), hi clear
            if ok(dy, 0.0):
                hi = 0.0
            while hi - lo > PLACE_STEP:
                mid = (lo + hi) / 2
                lo, hi = (lo, mid) if ok(dy, mid) else (mid, hi)
            dz = hi + (PLACE_MARGIN if hi else 0.0)
            if not best or math.hypot(dy, dz) < math.hypot(*best):
                best = (dy, dz)
        label = f"{name} [{display}] {len(members)} app(s)"
        if not best:
            unsolved.append(f"{label}: nothing up to {top:g} m up and {PLACE_FORWARD[-1]:g} m forward clears it")
            print("UNSOLVED " + unsolved[-1])
            continue
        new = tuple(np.array(offset) + np.linalg.solve(m, (0.0, best[0], best[1])))
        moved += 1
        print(f"moved   {label}: {best[0]:.2f} m forward, {best[1]:.2f} m up (centre {c:.3f} ahead {ah:.3f})")
        for full, *_ in members:
            old = placements.get(full)
            # one appearance in several templates: the largest move clears them all (check confirms)
            if old is None or math.hypot(*old) < math.hypot(*new):
                placements[full] = new
    if args.only:
        print(f"{moved} groups moved, {len(unsolved)} unsolved (--only: placements not written)")
        return 0
    write_placements(placements)
    print(f"{moved} groups moved, {len(placements)} appearances placed, to {PLACEMENTS}; {len(unsolved)} unsolved:")
    for u in unsolved:
        print("  " + u)
    return 0


def write_placements(placements):
    with open(PLACEMENTS, "w", encoding="utf-8", newline="\n") as f:
        f.write("// generated by tools/flightsim/camera_clearance.py place: the roof camera's flightCameraOffset for the\n"
                "// vanilla appearances whose view of the road the car blocks from the default (FlightConfiguration.hpp).\n"
                "// IFlightConfiguration::Setup applies it before OnSetup, so a configuration class still overrides it.\n"
                "// appearance, offset (m, in the camera bone's frame; the rig's origin when the rig lacks the bone)\n")
        for app in sorted(placements):
            x, y, z = placements[app]
            f.write(f'LTBF_CAMERA_PLACEMENT("{app}", {x:.3f}f, {y:.3f}f, {z:.3f}f)\n')


def save_view(ids, centre, ahead, path):
    import numpy as np
    from PIL import Image
    img = np.full(ids.shape + (3,), (150, 190, 230), np.uint8)
    img[~ahead] = (120, 160, 200)
    shade = (40 + (ids * 53) % 120).astype(np.uint8)
    img[ids > 0] = np.stack([shade, shade // 2, shade // 3], -1)[ids > 0]
    edge = centre ^ np.roll(centre, 1, 1)
    img[edge] = (255, 255, 0)
    Image.fromarray(img).resize((WIDTH * 4, HEIGHT * 4), Image.NEAREST).save(path)


class FlatRigs(rg.Rigs):
    """rig_geometry's Rigs over prepare's work folder (the rigs under their depot paths)."""

    def __init__(self, work):
        super().__init__(work.json)
        self.work = work

    def locals(self, depot_path):
        if depot_path not in self.cache:
            path = self.work.json_of(depot_path)
            bones = None
            if os.path.exists(path):
                r = rg.load_json(path)["Data"]["RootChunk"]
                bones = []
                for name, parent, t in zip(r["boneNames"], r["boneParentIndexes"], r["boneTransforms"]):
                    p, q = t["Translation"], t["Rotation"]
                    bones.append((name["$value"], parent, ((p["X"], p["Y"], p["Z"]), (q["i"], q["j"], q["k"], q["r"]))))
            self.cache[depot_path] = bones
        return self.cache[depot_path]


def main():
    global HEAD_PITCH
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("action", nargs="?", default="check", choices=["check", "prepare", "bake", "place"])
    ap.add_argument("--table", default=TABLE)
    ap.add_argument("--work", help="prepare's folder (default <paths.WORK>/flightsim/camera)")
    ap.add_argument("--only", help="bake only the templates whose file or display name contains this")
    ap.add_argument("--views", help="bake: write each group's view as a png here")
    ap.add_argument("--parts", help="bake: write {appearance: [visible component names]} here")
    ap.add_argument("--head-pitch", type=float, help=f"the head's pitch in degrees (default {HEAD_PITCH:g}), to try "
                    "another camera; with --table elsewhere, as check then reads the same")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    if args.head_pitch is not None:
        HEAD_PITCH = args.head_pitch
    if args.action == "check":
        return check(args)
    if not args.work:
        from common import paths
        args.work = os.path.join(paths.WORK, "flightsim", "camera")
    return {"prepare": prepare, "bake": bake, "place": place}[args.action](args)


if __name__ == "__main__":
    sys.exit(main())
