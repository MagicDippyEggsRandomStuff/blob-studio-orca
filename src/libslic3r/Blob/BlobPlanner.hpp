#pragma once

// Blob Studio's planner: turns the outlines of each layer into blobs, the dots
// of plastic a blob print is made of. Each blob is extruded in place, so the
// print is a stack of rings (and, for floors and solid fills, hexagonal grids)
// of blobs rather than lines.
//
// Standard C++ only (no libslic3r types), so it can be checked on its own; the
// caller converts slices to Loops in millimetres.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Slic3r::Blob {

using Vec2 = std::array<double, 2>;
using Loop = std::vector<Vec2>; // closed, any orientation; holes are loops too

enum class Fill { Shell, Rings, Solid };

struct PlannerSettings
{
    double      width        = 3.0;  // blob width, mm
    double      spacing      = 2.6;  // distance between blob centres, mm
    Fill        fill         = Fill::Shell;
    int         rings        = 1;    // inner rings for Fill::Rings
    int         floor_layers = 1;    // bottom layers filled with blobs
    std::string size_expr    = "1";  // plastic multiplier per blob
    double      size_jitter  = 0.;   // random size, percent
    double      pos_jitter   = 0.;   // random position, mm
    bool        stagger      = true; // half a blob shift on every other layer
    double      max_step     = 60.;  // overhang warning, percent of a blob width
    uint32_t    seed         = 1;
};

struct LayerInput
{
    std::vector<Loop> loops; // the layer's outlines, mm
    double            z = 0.; // bottom of the layer, mm (the formula's z)
};

struct Blob
{
    Vec2   pos;
    double mult        = 1.;    // plastic multiplier (0.1 .. 4)
    bool   fill        = false; // floor or fill blob (not on an outline)
    bool   unsupported = false; // nothing close enough in the layer below
};

struct PlanResult
{
    std::vector<std::vector<Blob>> layers; // blobs per layer, in print order
    std::string                    error;  // set when the plan can't be made
    size_t count() const;
    size_t unsupported() const;
};

// Variables a size formula may use, in the order the planner passes them.
const std::vector<std::string> &size_variables();

// `center` is the point theta is measured around; R and H are the formula's
// R and H (half the object's width and its height, mm).
PlanResult plan(const std::vector<LayerInput> &layers, const PlannerSettings &s, Vec2 center, double R, double H);

// ---- loop helpers, also used by the shape builder ----
Loop                clean_loop(const Loop &loop, double min_step = 0.05);
double              loop_length(const Loop &loop);
std::vector<Vec2>   resample_loop(const Loop &loop, double spacing, double phase);
std::vector<Vec2>   hex_fill(const std::vector<Loop> &loops, double spacing, double dmin, double dmax, double shift);
bool                inside(const Vec2 &p, const std::vector<Loop> &loops);
double              distance_to_loops(const Vec2 &p, const std::vector<Loop> &loops);

} // namespace Slic3r::Blob
