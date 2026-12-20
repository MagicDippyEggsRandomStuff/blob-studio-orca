#!/usr/bin/env python3
"""Blob Studio slice check.

Slices a test cylinder with the built app from the command line and checks the
G-code the way Blob Studio checks its own:

  * the slice succeeds and every layer is a row of blobs (the right number of
    blobs, give or take, for a 50 mm wide, 60 mm tall cylinder);
  * each blob is printed in place: the nozzle comes down, extrudes while
    rising, and lifts again, with no sideways move while extruding;
  * every sideways move between blobs is at least 0.5 mm above the tallest
    blob printed so far, so the nozzle never drags through the print;
  * nothing goes off the bed or above the printer's height.

Usage: blob_slice_check.py <path to orca-slicer> <source checkout>
"""

import json
import math
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

PRINTER = ("machine", "Bambu Lab X1 Carbon 0.4 nozzle")
PROCESS = ("process", "0.20mm Standard @BBL X1C")
FILAMENT = ("filament", "Bambu PLA Basic @BBL X1C")
BED = (256.0, 256.0)
MAX_Z = 250.0

# 60 mm is 37.5 rows of 1.6 mm. A model file gets the 37 rows that fit, where
# the Python app's shape builder rounds up to 38 (2570 blobs); one row of this
# cylinder is 2*pi*25/2.6 = 60 blobs, so 2510 is the same plan one row shorter.
RADIUS, HEIGHT = 25.0, 60.0
EXPECTED_LAYERS = 37
EXPECTED_BLOBS, TOLERANCE = 2510, 0.01


def flatten(vendor_dir: Path, kind: str, name: str) -> dict:
    """The preset with everything it inherits merged in, as one flat file."""
    chain = []
    while name:
        path = vendor_dir / kind / f"{name}.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        chain.append(data)
        name = data.get("inherits", "")
    flat = {}
    for data in reversed(chain):
        flat.update(data)
    flat.pop("inherits", None)
    flat["name"] = chain[0]["name"]
    flat["from"] = "User"
    return flat


def write_cylinder(path: Path, radius: float, height: float, segments: int = 180) -> None:
    def facet(a, b, c):
        return ("facet normal 0 0 0\n outer loop\n"
                + "".join(f"  vertex {p[0]:.6f} {p[1]:.6f} {p[2]:.6f}\n" for p in (a, b, c))
                + " endloop\nendfacet\n")

    ring = [(radius * math.cos(2 * math.pi * i / segments), radius * math.sin(2 * math.pi * i / segments))
            for i in range(segments)]
    out = ["solid cylinder\n"]
    for i in range(segments):
        (x0, y0), (x1, y1) = ring[i], ring[(i + 1) % segments]
        out.append(facet((x0, y0, 0), (x1, y1, 0), (x1, y1, height)))
        out.append(facet((x0, y0, 0), (x1, y1, height), (x0, y0, height)))
        out.append(facet((0, 0, 0), (x1, y1, 0), (x0, y0, 0)))
        out.append(facet((0, 0, height), (x0, y0, height), (x1, y1, height)))
    out.append("endsolid cylinder\n")
    path.write_text("".join(out), encoding="ascii")


MOVE = re.compile(r"^G[01]\b")
WORD = re.compile(r"([XYZEF])(-?\d*\.?\d+)")


def check_gcode(text: str, bed=((0.0, 0.0), BED), max_z=MAX_Z) -> tuple[int, int, list[str]]:
    """Returns (blobs, layers, problems). `bed` is the area the nozzle may move in, as two corners."""
    problems = []
    pos = {"X": 0.0, "Y": 0.0, "Z": 0.0}
    absolute = True
    # the config block at the end says which; M82/M83 in the G-code overrides it
    relative_e = re.search(r"^; use_relative_e_distances = 1", text, re.M) is not None
    moves = []  # (line number, old pos, new pos, e, has_xy, has_z)
    layers = 0
    for number, raw in enumerate(text.splitlines(), 1):
        if raw.startswith("; CHANGE_LAYER") or raw.startswith(";LAYER_CHANGE"):
            layers += 1
        code = raw.split(";", 1)[0].strip()
        if not code:
            continue
        if code.startswith("G90"):
            absolute = True
        elif code.startswith("G91"):
            absolute = False
        elif code.startswith("M83"):
            relative_e = True
        elif code.startswith("M82"):
            relative_e = False
        if not MOVE.match(code) or not absolute:
            continue
        words = dict(WORD.findall(code))
        new = dict(pos)
        for axis in "XYZ":
            if axis in words:
                new[axis] = float(words[axis])
        e = float(words["E"]) if "E" in words and relative_e else 0.0
        has_xy = (new["X"], new["Y"]) != (pos["X"], pos["Y"])
        moves.append((number, pos, new, e, has_xy, "Z" in words))
        pos = new
        if new["Z"] > max_z + 0.01:
            problems.append(f"line {number}: Z{new['Z']:.2f} is above the printer's height")

    if not relative_e:
        problems.append("the check expects relative extrusion (M83), the printer profile uses absolute")
    blob_moves = [i for i, m in enumerate(moves) if m[3] > 0 and m[5] and not m[4]]
    if not blob_moves:
        problems.append("no blobs in the G-code (no extrusion that only moves Z)")
        return 0, layers, problems
    first, last = blob_moves[0], blob_moves[-1]

    blobs, top = 0, 0.0
    for i in range(first, last + 1):
        number, old, new, e, has_xy, has_z = moves[i]
        if e > 0 and has_xy:
            problems.append(f"line {number}: extrudes while moving sideways")
        if e > 0 and has_z:
            if new["Z"] <= old["Z"]:
                problems.append(f"line {number}: extrudes without rising")
            # a blob's body (a spike, if any, follows straight on without a sideways move)
            if i == first or not (moves[i - 1][3] > 0 and moves[i - 1][5]):
                blobs += 1
            top = max(top, new["Z"])
        if has_xy:
            if top and new["Z"] < top + 0.5 - 1e-6:
                problems.append(f"line {number}: sideways move only {new['Z'] - top:.2f} mm above the print")
            if not (bed[0][0] <= new["X"] <= bed[1][0] and bed[0][1] <= new["Y"] <= bed[1][1]):
                problems.append(f"line {number}: move off the bed ({new['X']:.1f}, {new['Y']:.1f})")
        if len(problems) > 20:
            break
    return blobs, layers, problems


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    orca, source = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    vendor = source / "resources" / "profiles" / "BBL"
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        files = {}
        for kind, name in (PRINTER, PROCESS, FILAMENT):
            files[kind] = tmp / f"{kind}.json"
            files[kind].write_text(json.dumps(flatten(vendor, kind, name), indent=1), encoding="utf-8")
        model = tmp / "cylinder.stl"
        write_cylinder(model, RADIUS, HEIGHT)
        out = tmp / "out"
        out.mkdir()
        env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}
        args = [str(orca), "--datadir", str(tmp / "datadir"), "--outputdir", str(out),
                "--load-settings", f"{files['machine']};{files['process']}",
                "--load-filaments", str(files["filament"]),
                "--slice", "0", str(model)]
        print("running:", " ".join(args), flush=True)
        proc = subprocess.run(args, capture_output=True, text=True, timeout=600, env=env)
        if proc.returncode != 0:
            print(proc.stdout[-4000:])
            print(proc.stderr[-4000:])
            result = out / "result.json"
            if result.exists():
                print(result.read_text())
            print(f"FAIL: the slice exited with code {proc.returncode}")
            return 1
        gcodes = sorted(out.rglob("*.gcode"))
        if not gcodes:
            print(f"FAIL: no G-code written; output folder has {[p.name for p in out.rglob('*')]}")
            return 1
        text = gcodes[0].read_text(encoding="utf-8", errors="replace")

    blobs, layers, problems = check_gcode(text)
    print(f"{gcodes[0].name}: {blobs} blobs on {layers} layers, {len(text.splitlines())} lines")
    low, high = EXPECTED_BLOBS * (1 - TOLERANCE), EXPECTED_BLOBS * (1 + TOLERANCE)
    if not low <= blobs <= high:
        problems.append(f"{blobs} blobs, expected about {EXPECTED_BLOBS} ({low:.0f} to {high:.0f})")
    if layers != EXPECTED_LAYERS:
        problems.append(f"{layers} layers, expected {EXPECTED_LAYERS}")
    if problems:
        print("FAIL:")
        for p in problems:
            print("  " + p)
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
