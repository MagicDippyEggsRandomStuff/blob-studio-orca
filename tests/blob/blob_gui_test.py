#!/usr/bin/env python3
"""Blob Studio window test.

Starts the built app on a private Xvfb display and uses it as a person would:
opens the shape builder, makes every preset, slices it, looks at the preview
and exports the G-code, which must pass blob_slice_check's rules. Also prints
a spiky and a smooth object side by side, opens the settings pages and the
About box, saves and reopens a project, and opens a G-code file from
OrcaSlicer. Screenshots of it all go to the output folder.

Usage: blob_gui_test.py <path to the app> <output folder>
Needs Xvfb and Openbox. It never uses the machine's own screen or graphics card.
"""

import json
import os
import re
import subprocess
import sys
import time
import traceback
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools" / "mcp"), str(Path(__file__).resolve().parent)]

import orca_mcp  # noqa: E402
from blob_slice_check import check_gcode  # noqa: E402

HARNESS = str(ROOT / "tools" / "mcp" / "orca_mcp.py")
PRINTER = "Bambu Lab A1@0.4"
# The A1's own timelapse and purge moves leave the plate at the sides, down to X-48.2.
A1_AREA, A1_HEIGHT = ((-50.0, -5.0), (300.0, 265.0)), 256.0
SHAPE_DIALOG = "Add blob shape"


class Test:
    def __init__(self, client, out: Path):
        self.client, self.out, self.failures = client, out, []

    def call(self, tool, **args):
        return self.client.call(tool, _timeout=180, **args)

    def shot(self, name, target="main"):
        time.sleep(0.7)  # a page or dialog that just opened has yet to lay itself out and paint
        self.call("window_screenshot", target=target, save_path=str(self.out / f"{name}.png"),
                  overwrite=True, include_image=False)

    def run(self, name, step):
        start = time.time()
        try:
            note = step() or ""
            print(f"ok    {name} ({time.time() - start:.1f}s) {note}", flush=True)
        except Exception as e:  # each step stands alone; the rest still run
            print(f"FAIL  {name} ({time.time() - start:.1f}s): {str(e)[:1500]}", flush=True)
            if not isinstance(e, (AssertionError, orca_mcp.McpError)):
                traceback.print_exc()
            self.failures.append(name)
            try:
                self.shot("FAIL-" + re.sub(r"\W+", "-", name))
                self.close_dialogs()
            except Exception as again:
                print(f"      and then: {str(again)[:300]}", flush=True)

    def close_dialogs(self):
        for _ in range(4):
            if not self.call("app_state").get("dialogs"):
                return
            self.call("dialog_answer", button="cancel")

    def new_project(self):
        self.call("project_new", silent=True, discard_changes=True)
        self.call("view_set", tab="prepare")

    def add_shape(self, preset, shot=None, height=None):
        self.call("widget_click", target={"menu": "File>Add blob shape..."})
        self.call("app_wait", **{"for": "dialog", "timeout_s": 20})
        self.call("widget_set_value", target={"label": "Preset", "within": SHAPE_DIALOG}, value=preset)
        if height is not None:
            self.call("widget_set_value", target={"label": "Height", "within": SHAPE_DIALOG}, value=str(height))
        if shot:
            self.shot(shot, "dialog")
        self.call("dialog_answer", button="OK")

    def slice_and_check(self, name):
        result = self.call("plate_slice")
        outcome = [p.get("outcome") for p in result.get("plates", [])]
        assert result.get("status") == "done" and outcome == ["ok"], json.dumps(result)[:1500]
        path = self.out / f"{name}.gcode"
        self.call("project_export", format="gcode", path=str(path), overwrite=True)
        text = path.read_text(encoding="utf-8", errors="replace")
        self.call("view_set", tab="preview", camera="iso")
        self.shot(name + "-preview")
        self.call("view_set", look_at=[128, 128, 30], zoom=9)
        self.shot(name + "-close", "canvas")
        blobs, layers, problems = check_gcode(text, A1_AREA, A1_HEIGHT)
        assert not problems, f"{blobs} blobs on {layers} layers: " + "; ".join(problems[:4])
        return text, f"{blobs} blobs on {layers} layers"


def preset_names():
    source = (ROOT / "src/slic3r/GUI/BlobShapeDialog.cpp").read_text(encoding="utf-8")
    names = re.findall(r'p\.push_back\(\{L\("([^"]+)"\)', source)
    assert len(names) >= 10, "could not read the presets from BlobShapeDialog.cpp"
    return names


def steps(t: Test):
    def start_page():
        t.shot("home")

    def menu_entry():
        # The desktop takes the windows' icon from this entry, which has to name the AppImage that runs.
        share = Path(os.environ["XDG_DATA_HOME"])
        entry = (share / "applications" / "com.blobstudio.BlobStudio.desktop").read_text(encoding="utf-8")
        lines = dict(line.split("=", 1) for line in entry.splitlines() if "=" in line)
        assert lines["Exec"] == f'"{os.environ["APPIMAGE"]}" %F', entry
        assert lines["StartupWMClass"] == "com.blobstudio.BlobStudio", entry
        assert Path(lines["Icon"]).read_bytes().startswith(b"\x89PNG"), entry

    def plugin():
        fixture = ROOT / "tools/mcp/tests/plugins/mcp_web_fixture/mcp_web_fixture.py"
        t.call("plugin_install_local", path=str(fixture), overwrite=True)
        plugins = t.call("plugin_list")["plugins"]
        mine = [p for p in plugins if p["name"] == "MCP Web Fixture"]
        assert mine, json.dumps(plugins)[:800]
        if not mine[0]["enabled"]:
            t.call("plugin_enable", plugin=mine[0]["key"], enabled=True)
        assert list((t.out / "data" / "orca_plugins").rglob("mcp_web_fixture.py")), "not in the app's own folder"
        t.call("view_set", tab="plugin.mcp_web_fixture.MCP web fixture page")
        t.shot("plugin-tab")
        assert t.call("app_state")["tab"].startswith("plugin."), "the plugin's tab is not shown"
        t.call("plugin_uninstall", plugin=mine[0]["key"])

    def toolbar_button():
        t.new_project()
        t.call("widget_click", target={"gltoolbar": "blobshape"})
        t.call("app_wait", **{"for": "dialog", "timeout_s": 20})
        dialogs = t.call("app_state").get("dialogs")
        assert dialogs and dialogs[0]["title"] == SHAPE_DIALOG, json.dumps(dialogs)[:400]
        t.close_dialogs()

    def settings_pages():
        t.new_project()
        for page in ("Blobs", "Fill", "Motion"):
            t.call("widget_click", target={"label": page, "kind": "button"})
            t.shot("settings-" + page.lower())

    def about():
        t.call("window_open", window="about")
        t.call("app_wait", **{"for": "dialog", "timeout_s": 20})
        t.shot("about", "dialog")
        box = t.call("window_list")["items"][-1]
        assert box["width"] > 400 and box["height"] > 200, "the box is collapsed: " + json.dumps(box)[:400]
        t.close_dialogs()

    def preset(index, name):
        def step():
            t.new_project()
            slug = f"{index:02}-" + re.sub(r"\W+", "-", name.lower()).strip("-")
            t.add_shape(name, slug + "-dialog")
            return t.slice_and_check(slug)[1]
        return step

    def too_tall():
        # The layers fit under the A1's 256 mm, the nozzle's lift over the last one does not.
        t.new_project()
        t.add_shape("Cylinder", "too-tall-dialog", height=255)
        try:
            said = json.dumps(t.call("plate_slice"))
        except orca_mcp.McpError as e:
            said = str(e)
        assert "leaves no room above it" in said, "not refused: " + said[:1000]

    def mixed_plate():
        t.new_project()
        t.add_shape("Small test ring")
        t.add_shape("Spiky cactus pot")
        t.call("object_arrange")
        text, note = t.slice_and_check("mixed-plate")
        assert len(set(re.findall(r"^; printing object (.*)$", text, re.M))) == 2, "expected both objects in the G-code"
        return note

    def reopen_project():
        path = str(t.out / "mixed-plate.3mf")
        t.call("project_export", format="3mf", path=path, overwrite=True)
        t.new_project()
        t.call("project_open", path=path, discard_changes=True)
        return t.slice_and_check("reopened")[1]

    def orca_gcode():
        # only the header differs from what Blob Studio writes
        text = (t.out / "01-small-test-ring.gcode").read_text(encoding="utf-8", errors="replace")
        text = re.sub(r"; generated by Blob Studio (\S+) on", r"; generated by OrcaSlicer \1 on", text)
        text = re.sub(r"^; based on OrcaSlicer.*\n", "", text, flags=re.M)
        path = t.out / "from-orcaslicer.gcode"
        path.write_text(text, encoding="utf-8")
        t.new_project()
        t.call("project_open", path=str(path), discard_changes=True)
        t.shot("orca-gcode")
        dialogs = t.call("app_state").get("dialogs")
        assert not dialogs, "the app showed: " + json.dumps(dialogs)[:400]

    yield "start page", start_page
    yield "desktop menu entry", menu_entry
    yield "toolbar button", toolbar_button
    yield "settings pages", settings_pages
    yield "about box", about
    for i, name in enumerate(preset_names()):
        yield f"preset: {name}", preset(i, name)
    yield "spiky and smooth objects together", mixed_plate
    yield "save and reopen a project", reopen_project
    yield "too tall an object is refused", too_tall
    yield "a plugin with its own tab", plugin
    yield "open G-code from OrcaSlicer", orca_gcode


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    app, out = os.path.abspath(sys.argv[1]), Path(sys.argv[2]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    datadir = out / "data"
    # As the AppImage's runtime would set it; the path has a space as folders often do.
    os.environ["APPIMAGE"] = str(out / "my apps" / "BlobStudio.AppImage")
    os.environ["XDG_DATA_HOME"] = str(out / "share")
    subprocess.run([sys.executable, HARNESS, "launch", "--xvfb", "--bin", app, "--datadir", str(datadir),
                    "--vendor", "BBL", "--printer", PRINTER, "--width", "1600", "--height", "1000",
                    "--timeout", "240"], check=True, stdout=subprocess.DEVNULL)
    try:
        t = Test(orca_mcp.OrcaMcp.from_datadir(str(datadir)), out)
        t.call("dialog_auto_answer", rules=[{"match": "unsaved changes", "button": "no"}])
        for name, step in steps(t):
            t.run(name, step)
    finally:
        subprocess.run([sys.executable, HARNESS, "stop"], check=False)
    print(f"{len(t.failures)} failed: {', '.join(t.failures)}" if t.failures else "all passed")
    return 1 if t.failures else 0


if __name__ == "__main__":
    sys.exit(main())
