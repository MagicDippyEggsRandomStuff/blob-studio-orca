# Blob printing

Blob Studio prints every object as separate blobs of plastic. The nozzle goes to a point, extrudes a blob
while rising a little, waits, lifts clear and moves to the next one. Nothing is extruded while moving
sideways.

## From model to G-code

1. **Slicing.** Objects are sliced at `blob_layer_height`; the ordinary layer height plays no part.
2. **Planning.** `PrintObject::make_blobs` passes each layer's outlines, in millimetres, to
   `Blob::plan` (`src/libslic3r/Blob/BlobPlanner`). It spaces blobs along the outlines, adds inner rings,
   floors and solid fills, applies the size formula and the random offsets, and marks blobs with nothing
   close enough below.
3. **Storage.** Each blob is an `ExtrusionPath` in the layer region's perimeters, so ordering, statistics
   and multi-part handling work as for other extrusions. Unsupported blobs have the overhang role.
4. **Emission.** `GCode::extrude_blob` writes one blob: travel at a safe height, lower, unretract, extrude
   while rising, optional spike, retract, pause, lift.

The planner uses only standard C++, so it can be built and checked without the slicer.

## Constraints

- **Sideways moves stay above the print.** The travel height is the top of the layer, plus the
  tallest `blob_spike_height` of any object on the plate, plus `blob_lift`. Anything that adds its own Z moves, such as Orca's Z hop on layer change, must not run
  inside a blob.
- **Nothing but blobs.** Supports, rafts, skirts, brims, infill and prime towers are disabled in the print
  objects themselves, not only hidden in the settings, because an imported project can still contain them.
- **Same seed, same print.** Random sizes and positions come from `blob_seed`.

## Shape builder

`Blob/BlobShape` turns a side profile, a cross-section, ripples, a twist or a radius formula into a mesh.
`BlobShapeDialog` edits it and adds the mesh as an ordinary object; a preset's blob settings are stored on
that object, not in the process preset. Formulas are parsed by `Blob/BlobExpr`, which knows only
arithmetic, a fixed set of functions and the variables it is given.

## Names

The app is called Blob Studio and keeps its data in a `BlobStudio` folder, but `SLIC3R_APP_KEY` is still
`OrcaSlicer`: resource file names, the 3MF application tag and the build scripts depend on it. G-code
headers also name OrcaSlicer, so tools that look for it still recognise the file.
