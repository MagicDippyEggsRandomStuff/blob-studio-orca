// Blob Studio: plan the blobs of a PrintObject from its slices.
//
// Blob Studio prints every object as blobs instead of lines. The slicer still
// cuts each object into layers (at the blob layer height), but instead of walls
// and infill each layer gets one collection of blob "paths": a path per blob,
// at the blob's centre, whose mm3_per_mm holds the blob's volume. The G-code
// generator recognises them (GCode::extrude_blobs) and prints each one in place.

#include "BlobPlanner.hpp"
#include "BlobPrint.hpp"

#include "../ExPolygon.hpp"
#include "../Exception.hpp"
#include "../ExtrusionEntity.hpp"
#include "../ExtrusionEntityCollection.hpp"
#include "../I18N.hpp"
#include "../Layer.hpp"
#include "../Print.hpp"
#include "../format.hpp"

#include <boost/log/trivial.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace Slic3r {

namespace {

Blob::Loop to_loop(const Polygon &poly)
{
    Blob::Loop loop;
    loop.reserve(poly.points.size());
    for (const Point &p : poly.points)
        loop.push_back({unscale<double>(p.x()), unscale<double>(p.y())});
    return loop;
}

} // namespace

Blob::PlannerSettings blob_planner_settings(const PrintObjectConfig &c)
{
    Blob::PlannerSettings s;
    s.width        = c.blob_width.value;
    s.spacing      = c.blob_spacing.value;
    s.fill         = c.blob_fill.value == BlobFill::Solid ? Blob::Fill::Solid :
                     c.blob_fill.value == BlobFill::Rings ? Blob::Fill::Rings : Blob::Fill::Shell;
    s.rings        = c.blob_inner_rings.value;
    s.floor_layers = c.blob_floor_layers.value;
    s.size_expr    = c.blob_size_formula.value;
    s.size_jitter  = c.blob_size_jitter.value;
    s.pos_jitter   = c.blob_position_jitter.value;
    s.stagger      = c.blob_stagger.value;
    s.max_step     = c.blob_overhang_warning.value;
    s.seed         = uint32_t(std::max(c.blob_seed.value, 0));
    return s;
}

double blob_volume(const PrintObjectConfig &c, double layer_height)
{
    return c.blob_fullness.value * 3.14159265358979323846 / 4. * c.blob_width.value * c.blob_width.value * layer_height;
}

void PrintObject::make_blobs()
{
    m_print->set_status(15, _u8L("Planning blobs"));
    const PrintObjectConfig &cfg = this->config();

    // The layers' outlines, and the point theta is measured around: the
    // area-weighted centre of all of them, so a star or a vase gets its own
    // middle even when its bounding box is lopsided.
    std::vector<Blob::LayerInput> input(m_layers.size());
    double area_sum = 0., cx = 0., cy = 0.;
    BoundingBox bbox;
    for (size_t i = 0; i < m_layers.size(); ++i) {
        const Layer *layer = m_layers[i];
        input[i].z = layer->bottom_z();
        for (const ExPolygon &expoly : layer->lslices) {
            input[i].loops.push_back(to_loop(expoly.contour));
            for (const Polygon &hole : expoly.holes)
                input[i].loops.push_back(to_loop(hole));
            const double a = std::abs(expoly.contour.area());
            const Point  c = expoly.contour.centroid();
            area_sum += a;
            cx += a * unscale<double>(c.x());
            cy += a * unscale<double>(c.y());
            bbox.merge(get_extents(expoly.contour));
        }
        m_print->throw_if_canceled();
    }
    if (area_sum <= 0.)
        throw Slic3r::SlicingError(_u8L("No blobs: the object has no outline to put blobs on."));
    const Blob::Vec2 center{cx / area_sum, cy / area_sum};
    const Vec2d      size = unscale(bbox.size());
    const double     R    = 0.5 * std::max(size.x(), size.y());
    const double     H    = m_layers.empty() ? 0. : m_layers.back()->print_z;

    Blob::PlanResult plan = Blob::plan(input, blob_planner_settings(cfg), center, R, H);
    if (!plan.error.empty())
        throw Slic3r::SlicingError(plan.error);
    m_print->throw_if_canceled();

    const float width = float(cfg.blob_width.value);
    for (size_t i = 0; i < m_layers.size(); ++i) {
        Layer *layer = m_layers[i];
        for (LayerRegion *layerm : layer->regions())
            if (layerm != nullptr) {
                layerm->perimeters.clear();
                layerm->fills.clear();
                layerm->thin_fills.clear();
            }
        if (layer->regions().empty() || plan.layers[i].empty())
            continue;
        LayerRegion *target = nullptr;
        for (LayerRegion *layerm : layer->regions())
            if (layerm != nullptr) {
                target = layerm;
                break;
            }
        if (target == nullptr)
            continue;
        const double volume = blob_volume(cfg, layer->height);
        // One collection per layer, kept in the planner's order: fill blobs in
        // back-and-forth rows, then each outline in turn.
        ExtrusionEntityCollection blobs;
        blobs.no_sort = true;
        for (const Blob::Blob &b : plan.layers[i]) {
            const ExtrusionRole role = b.unsupported ? erOverhangPerimeter : b.fill ? erInternalInfill : erExternalPerimeter;
            ExtrusionPath path(role, volume * b.mult, width, float(layer->height));
            const Point p(scale_(b.pos[0]), scale_(b.pos[1]));
            // Two points a hair apart: everything downstream expects a path to have a length.
            path.polyline.points = {Point3(p, 0), Point3(Point(p.x() + 1, p.y()), 0)};
            path.set_reverse(); // a blob has no direction
            blobs.append(std::move(path));
        }
        target->perimeters.append(std::move(blobs));
    }

    if (const size_t uns = plan.unsupported())
        this->active_step_add_warning(PrintStateBase::WarningLevel::NON_CRITICAL,
            Slic3r::format(_u8L("%1% blobs of \"%2%\" have nothing under them (shown as overhangs). Gentler overhangs print better."),
                           uns, this->model_object()->name));
    BOOST_LOG_TRIVIAL(info) << "Blob Studio: " << plan.count() << " blobs in " << m_layers.size() << " layers";
}

} // namespace Slic3r
