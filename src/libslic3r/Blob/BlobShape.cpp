#include "BlobShape.hpp"

#include "BlobExpr.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

namespace Slic3r::Blob {

namespace {

constexpr double PI = 3.14159265358979323846;
constexpr int    SEGMENTS = 720; // points around each ring

// Like Python's "%.6g" / ":g": short, exact enough, no trailing zeros.
std::string g(double v, int digits = 6)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*g", digits, v);
    return buf;
}

} // namespace

const std::vector<std::string> &shape_variables()
{
    static const std::vector<std::string> v{"theta", "t", "z", "n", "R", "H"};
    return v;
}

std::vector<std::array<double, 2>> clean_profile(std::vector<std::array<double, 2>> points)
{
    if (points.empty())
        points = {{0, 25}, {1, 25}};
    for (auto &p : points) {
        p[0] = std::clamp(p[0], 0., 1.);
        p[1] = std::clamp(p[1], 1., 150.);
    }
    std::sort(points.begin(), points.end());
    std::vector<std::array<double, 2>> out;
    for (const auto &p : points) {
        if (!out.empty() && p[0] - out.back()[0] < 0.01) // two dots at (almost) one height: merge
            out.back()[1] = (out.back()[1] + p[1]) / 2;
        else
            out.push_back(p);
    }
    if (out.front()[0] > 0)
        out.insert(out.begin(), {0., out.front()[1]});
    if (out.back()[0] < 1)
        out.push_back({1., out.back()[1]});
    out.front()[0] = 0.;
    out.back()[0] = 1.;
    return out;
}

std::string builder_formula(const ShapeSettings &s)
{
    auto pts = clean_profile(s.profile);
    std::string base;
    if (pts.size() == 1)
        base = g(pts[0][1]);
    else {
        base = "profile(t";
        for (const auto &p : pts)
            base += ", " + g(p[0]) + "," + g(p[1]);
        base += ")";
    }
    std::vector<std::string> parts{base};
    const std::string k = std::to_string(s.section_n);
    const std::string d = g(s.section_depth / 100, 4);
    const std::string a = s.pattern_spiral == 0. ? "theta" :
        "(theta - " + g(s.pattern_spiral * PI / 180., 4) + "*t)";
    switch (s.section) {
    case Section::Polygon: parts.push_back("cos(pi/" + k + ")/cos(mod(" + a + ", 2*pi/" + k + ") - pi/" + k + ")"); break;
    case Section::Star:    parts.push_back("(1 + " + d + "*cos(" + k + "*" + a + "))"); break;
    case Section::Flower:  parts.push_back("(1 + " + d + "*(2*abs(cos(" + k + "*" + a + "/2)) - 1))"); break;
    case Section::Wavy:    parts.push_back("(1 + " + d + "*sin(" + k + "*" + a + "))"); break;
    case Section::Gear:    parts.push_back("(1 + " + d + "*square(" + k + "*" + a + "))"); break;
    case Section::Round:   break;
    }
    if (s.ripples)
        parts.push_back("(1 + " + g(s.ripple_depth / 100, 4) + "*sin(2*pi*" + std::to_string(s.ripples) + "*t))");
    std::string out;
    for (const std::string &p : parts)
        out += (out.empty() ? "" : "*") + p;
    return out;
}

ShapeMesh build_shape(const ShapeSettings &s)
{
    ShapeMesh mesh;
    const double h = s.layer_height;
    if (!(h > 0.) || !(s.height >= h)) {
        mesh.error = "The shape must be at least one layer tall.";
        return mesh;
    }
    std::unique_ptr<Expr> f;
    try {
        f = std::make_unique<Expr>(s.use_formula ? s.r_expr : builder_formula(s), shape_variables());
    } catch (const ExprError &e) {
        mesh.error = std::string("Radius formula: ") + e.what();
        return mesh;
    }
    const int nl = std::max(int(std::lround(s.height / h)), 1);
    const double H = s.height;
    // Rings: the bottom, the middle of every layer, the top. Layer n is cut at
    // (n + 0.5) * h and gets the formula's value for layer n.
    std::vector<double> ring_z{0.};
    std::vector<int>    ring_layer{0};
    for (int n = 0; n < nl; ++n) {
        ring_z.push_back((n + 0.5) * h);
        ring_layer.push_back(n);
    }
    ring_z.push_back(nl * h);
    ring_layer.push_back(nl - 1);

    bool clipped = false;
    for (size_t j = 0; j < ring_z.size(); ++j) {
        const int n = ring_layer[j];
        const double t = double(n) / double(std::max(nl - 1, 1));
        const double twist = s.twist * PI / 180. * n;
        double vars[6] = {0., t, n * h, double(n), s.R, H};
        for (int i = 0; i < SEGMENTS; ++i) {
            const double theta = 2 * PI * i / SEGMENTS;
            vars[0] = theta;
            double r = f->eval(vars);
            if (!std::isfinite(r)) {
                mesh.error = "Radius formula gives an invalid number at layer " + std::to_string(n + 1);
                mesh.vertices.clear();
                return mesh;
            }
            if (r < s.min_radius) {
                clipped = true;
                r = s.min_radius;
            }
            const double a = theta + twist;
            mesh.vertices.push_back({float(r * std::cos(a)), float(r * std::sin(a)), float(ring_z[j])});
        }
    }
    const int rings = int(ring_z.size());
    for (int j = 0; j + 1 < rings; ++j)
        for (int i = 0; i < SEGMENTS; ++i) {
            const int i2 = (i + 1) % SEGMENTS;
            const int a = j * SEGMENTS + i, b = j * SEGMENTS + i2;
            const int c = (j + 1) * SEGMENTS + i2, d = (j + 1) * SEGMENTS + i;
            mesh.faces.push_back({a, b, c});
            mesh.faces.push_back({a, c, d});
        }
    const int bottom = int(mesh.vertices.size());
    mesh.vertices.push_back({0.f, 0.f, 0.f});
    const int top = int(mesh.vertices.size());
    mesh.vertices.push_back({0.f, 0.f, float(ring_z.back())});
    for (int i = 0; i < SEGMENTS; ++i) {
        const int i2 = (i + 1) % SEGMENTS;
        mesh.faces.push_back({bottom, i2, i});
        mesh.faces.push_back({top, (rings - 1) * SEGMENTS + i, (rings - 1) * SEGMENTS + i2});
    }
    if (clipped)
        mesh.warning = "The radius went below half a blob width somewhere; those spots were pushed out to fit.";
    return mesh;
}

} // namespace Slic3r::Blob
