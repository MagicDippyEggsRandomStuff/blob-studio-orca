<div align="center">

<img alt="Blob Studio logo" src="resources/images/OrcaSlicer.png" width="15%">

# Blob Studio

</div>

Design and slice **blob prints**: every object is printed as separate blobs of plastic, each extruded
in place, instead of lines. Blob Studio is built on [OrcaSlicer](https://github.com/OrcaSlicer/OrcaSlicer),
so it has Orca's printer profiles, plate, preview and printer connections.

It only makes blob prints. For ordinary prints, use OrcaSlicer.

## What it does

- **Shape builder** (*File > Add blob shape…*, or right-click the plate): vases, pots, bowls and
  lampshades from a side profile you drag, a cross-section, ripples and twist, or your own radius formula
- **Any model**: import an STL, 3MF or STEP file and it is sliced into blobs too
- **Fill**: hollow shell, shell with inner rings, or solid, with solid floor layers
- **Blob look**: size, spacing, fullness, a size formula, random size and position, brick stagger, spikes
- **Motion**: extrusion rate, rise, pause, lift and speeds
- Every travel between blobs stays above what is already printed
- Blobs with too little under them are shown as overhangs in the preview

Settings that make no sense for blobs, such as infill, supports, rafts, brims and prime towers, are off.

## Download

Every push builds the app for Linux (AppImage) and Windows (installer and portable). Open the newest
passing run under [Actions](../../actions/workflows/blob_build.yml) and pick a file under *Artifacts*
(GitHub asks you to sign in).

Blob Studio keeps its settings in its own `BlobStudio` folder, so it can be installed beside OrcaSlicer.

## Building

The build is OrcaSlicer's: see its
[build guide](https://www.orcaslicer.com/wiki/developer_reference/how_to_build.html). On Linux:

```bash
./build_linux.sh -dsi
```

The blob code is in `src/libslic3r/Blob/`, and [docs/HLSD/blob-printing.md](docs/HLSD/blob-printing.md)
explains how it fits into the slicer. `tests/blob/blob_slice_check.py` slices a cylinder with a built app
and checks that the G-code is a safe blob print.

## Credits

Blob Studio stands on the work of [OrcaSlicer](https://github.com/OrcaSlicer/OrcaSlicer),
[Bambu Studio](https://github.com/bambulab/BambuStudio),
[PrusaSlicer](https://github.com/prusa3d/PrusaSlicer) and
[Slic3r](https://github.com/Slic3r/Slic3r). It is not made or endorsed by any of them; please don't
report Blob Studio's problems to them.

# License

- **Blob Studio** is a modified version of OrcaSlicer. Like OrcaSlicer, it is licensed under the GNU Affero General Public License, version 3.
- The **GNU Affero General Public License**, version 3 ensures that if you use any part of this software in any way (even behind a web server), your software must be released under the same license.
- Blob Studio, through OrcaSlicer, includes a **pressure advance calibration pattern test** adapted from Andrew Ellis' generator, which is licensed under GNU General Public License, version 3. Ellis' generator is itself adapted from a generator developed by Sineos for Marlin, which is licensed under GNU General Public License, version 3.
- The **Bambu networking plugin** is based on non-free libraries from BambuLab. It is optional to Blob Studio and provides extended functionalities for Bambulab printer users.
