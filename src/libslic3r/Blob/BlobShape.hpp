#pragma once

// Blob Studio's shape builder: a vase, pot or bowl made from a side profile,
// a cross-section pattern and ripples, or from a radius formula, turned into a
// closed mesh that the slicer cuts like any other model.
//
// Standard C++ only; the GUI converts the mesh to a TriangleMesh.

#include <array>
#include <string>
#include <vector>

namespace Slic3r::Blob {

enum class Section { Round, Polygon, Star, Flower, Wavy, Gear };

struct ShapeSettings
{
    bool        use_formula   = false;   // false: the builder below; true: r_expr
    // side profile: (height fraction 0..1, radius mm) points
    std::vector<std::array<double, 2>> profile{{0, 26}, {0.4, 34}, {0.85, 24}, {1, 27}};
    Section     section        = Section::Round;
    int         section_n      = 5;      // sides / points
    double      section_depth  = 12.;    // pattern depth, percent
    double      pattern_spiral = 0.;     // degrees the pattern turns bottom to top
    int         ripples        = 0;      // bands up the side
    double      ripple_depth   = 5.;     // percent
    std::string r_expr         = "profile(t, 0,26, 0.4,34, 0.85,24, 1,27)";
    double      R              = 25.;    // R in the formula, mm
    double      height         = 80.;    // mm
    double      twist          = 0.;     // degrees per layer
    double      layer_height   = 1.6;    // the blob layer height the shape is made for
    double      min_radius     = 1.5;    // the radius is never less than this (half a blob)
};

struct ShapeMesh
{
    std::vector<std::array<float, 3>> vertices;
    std::vector<std::array<int, 3>>   faces;    // counter-clockwise seen from outside
    std::string                       error;    // set when no mesh could be made
    std::string                       warning;  // e.g. the radius was pushed out somewhere
};

// Variables a radius formula may use, in the order the builder passes them.
const std::vector<std::string> &shape_variables();

// Sorted profile points from 0 to 1, merging near duplicates.
std::vector<std::array<double, 2>> clean_profile(std::vector<std::array<double, 2>> points);

// The builder's settings written as a radius formula ("Edit as formula").
std::string builder_formula(const ShapeSettings &s);

// The mesh. Its rings sit exactly at the middle of each blob layer, where the
// slicer cuts, so every layer's outline is exactly the formula's.
ShapeMesh build_shape(const ShapeSettings &s);

} // namespace Slic3r::Blob
