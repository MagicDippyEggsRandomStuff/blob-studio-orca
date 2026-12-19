#include "BlobPlanner.hpp"

#include "BlobExpr.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <random>
#include <unordered_map>

namespace Slic3r::Blob {

namespace {

constexpr double PI = 3.14159265358979323846;

double signed_area(const Loop &l)
{
    double a = 0.;
    for (size_t i = 0, n = l.size(); i < n; ++i) {
        const Vec2 &p = l[i], &q = l[(i + 1) % n];
        a += p[0] * q[1] - q[0] * p[1];
    }
    return 0.5 * a;
}

double dist(const Vec2 &a, const Vec2 &b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }

double seg_dist(const Vec2 &p, const Vec2 &a, const Vec2 &b)
{
    double abx = b[0] - a[0], aby = b[1] - a[1];
    double ab2 = std::max(abx * abx + aby * aby, 1e-12);
    double t = std::clamp(((p[0] - a[0]) * abx + (p[1] - a[1]) * aby) / ab2, 0., 1.);
    return std::hypot(p[0] - (a[0] + t * abx), p[1] - (a[1] + t * aby));
}

// Rotate the point order so the loop starts nearest `angle` around `center`,
// preferring the outermost point there. Keeps blobs lined up layer to layer.
Loop start_at_angle(const Loop &loop, const Vec2 &center, double angle = 0.)
{
    size_t best = 0;
    double best_score = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < loop.size(); ++i) {
        double dx = loop[i][0] - center[0], dy = loop[i][1] - center[1];
        double a = std::atan2(dy, dx);
        double diff = std::abs(std::fmod(std::fmod(a - angle + PI, 2 * PI) + 2 * PI, 2 * PI) - PI);
        double score = diff - 1e-3 * std::hypot(dx, dy);
        if (score < best_score) {
            best_score = score;
            best = i;
        }
    }
    Loop out(loop.begin() + best, loop.end());
    out.insert(out.end(), loop.begin(), loop.begin() + best);
    return out;
}

// Points bucketed on a grid, to answer "is any point within r of p" quickly.
class PointGrid
{
public:
    PointGrid(const std::vector<Vec2> &pts, double cell) : m_cell(std::max(cell, 1e-3))
    {
        for (const Vec2 &p : pts)
            m_cells[key(cell_of(p[0]), cell_of(p[1]))].push_back(p);
    }
    double nearest_within(const Vec2 &p, double r) const
    {
        double best = std::numeric_limits<double>::infinity();
        int64_t cx = cell_of(p[0]), cy = cell_of(p[1]);
        int64_t k = int64_t(std::ceil(r / m_cell));
        for (int64_t i = cx - k; i <= cx + k; ++i)
            for (int64_t j = cy - k; j <= cy + k; ++j) {
                auto it = m_cells.find(key(i, j));
                if (it != m_cells.end())
                    for (const Vec2 &q : it->second)
                        best = std::min(best, dist(p, q));
            }
        return best;
    }

private:
    double m_cell;
    std::unordered_map<int64_t, std::vector<Vec2>> m_cells;
    int64_t cell_of(double v) const { return int64_t(std::floor(v / m_cell)); }
    static int64_t key(int64_t i, int64_t j) { return (i << 32) ^ (j & 0xffffffff); }
};

} // namespace

size_t PlanResult::count() const
{
    size_t n = 0;
    for (const auto &l : layers)
        n += l.size();
    return n;
}

size_t PlanResult::unsupported() const
{
    size_t n = 0;
    for (const auto &l : layers)
        for (const Blob &b : l)
            n += b.unsupported;
    return n;
}

const std::vector<std::string> &size_variables()
{
    static const std::vector<std::string> v{"theta", "t", "z", "n", "R", "H", "rnd"};
    return v;
}

Loop clean_loop(const Loop &loop, double min_step)
{
    Loop out;
    for (const Vec2 &p : loop)
        if (out.empty() || dist(p, out.back()) >= min_step)
            out.push_back(p);
    if (out.size() > 2 && dist(out.front(), out.back()) < min_step)
        out.pop_back();
    if (out.size() >= 3 && signed_area(out) < 0)
        std::reverse(out.begin(), out.end());
    return out;
}

double loop_length(const Loop &loop)
{
    double len = 0.;
    for (size_t i = 0, n = loop.size(); i < n; ++i)
        len += dist(loop[i], loop[(i + 1) % n]);
    return len;
}

std::vector<Vec2> resample_loop(const Loop &loop, double spacing, double phase)
{
    std::vector<Vec2> out;
    if (loop.size() < 2)
        return out;
    std::vector<double> cum{0.};
    for (size_t i = 0, n = loop.size(); i < n; ++i)
        cum.push_back(cum.back() + dist(loop[i], loop[(i + 1) % n]));
    double total = cum.back();
    if (total <= 0)
        return out;
    size_t n = size_t(std::max(std::nearbyint(total / spacing), 3.));
    size_t seg = 0;
    for (size_t i = 0; i < n; ++i) {
        double s = (double(i) + phase) * total / double(n);
        while (seg + 1 < loop.size() && cum[seg + 1] < s)
            ++seg;
        const Vec2 &a = loop[seg], &b = loop[(seg + 1) % loop.size()];
        double len = cum[seg + 1] - cum[seg];
        double u = len > 0 ? std::clamp((s - cum[seg]) / len, 0., 1.) : 0.;
        out.push_back({a[0] + (b[0] - a[0]) * u, a[1] + (b[1] - a[1]) * u});
    }
    return out;
}

bool inside(const Vec2 &p, const std::vector<Loop> &loops)
{
    bool in = false;
    for (const Loop &l : loops)
        for (size_t i = 0, n = l.size(); i < n; ++i) {
            const Vec2 &a = l[i], &b = l[(i + 1) % n];
            if ((a[1] > p[1]) != (b[1] > p[1])) {
                double xc = a[0] + (p[1] - a[1]) * (b[0] - a[0]) / (b[1] - a[1]);
                if (p[0] < xc)
                    in = !in;
            }
        }
    return in;
}

double distance_to_loops(const Vec2 &p, const std::vector<Loop> &loops)
{
    double best = std::numeric_limits<double>::infinity();
    for (const Loop &l : loops)
        for (size_t i = 0, n = l.size(); i < n; ++i)
            best = std::min(best, seg_dist(p, l[i], l[(i + 1) % n]));
    return best;
}

std::vector<Vec2> hex_fill(const std::vector<Loop> &loops, double spacing, double dmin, double dmax, double shift)
{
    std::vector<Vec2> out;
    double x0 = std::numeric_limits<double>::infinity(), y0 = x0, x1 = -x0, y1 = -x0;
    for (const Loop &l : loops)
        for (const Vec2 &p : l) {
            x0 = std::min(x0, p[0]); y0 = std::min(y0, p[1]);
            x1 = std::max(x1, p[0]); y1 = std::max(y1, p[1]);
        }
    if (loops.empty() || !(x1 > x0))
        return out;
    double dy = spacing * std::sqrt(3.) / 2.;
    size_t rows = 0;
    int k = 0;
    for (double y = y0 + dy / 2.; y < y1; y = y0 + dy / 2. + dy * ++k) {
        double off = (k % 2 ? spacing / 2. : 0.) + shift * spacing;
        std::vector<Vec2> row;
        for (double x = x0 + off; x < x1 + spacing; x += spacing) {
            Vec2 p{x, y};
            if (!inside(p, loops))
                continue;
            double d = distance_to_loops(p, loops);
            if (d >= dmin && d <= dmax)
                row.push_back(p);
        }
        if (row.empty())
            continue;
        if (rows++ % 2)
            std::reverse(row.begin(), row.end());
        out.insert(out.end(), row.begin(), row.end());
    }
    return out;
}

PlanResult plan(const std::vector<LayerInput> &input, const PlannerSettings &s, Vec2 center, double R, double H)
{
    PlanResult res;
    std::unique_ptr<Expr> size_f;
    try {
        size_f = std::make_unique<Expr>(s.size_expr, size_variables());
    } catch (const ExprError &e) {
        res.error = std::string("Blob size formula: ") + e.what();
        return res;
    }
    const double w = s.width, sp = s.spacing;
    const size_t nl = input.size();
    std::mt19937_64 rng(s.seed);
    std::normal_distribution<double> normal(0., std::max(s.pos_jitter / 2., 1e-12));
    std::uniform_real_distribution<double> unit(0., 1.);

    std::vector<Vec2> prev;
    std::vector<Loop> prev_loops;
    // Fill under the next layer: 0 none, < 0 solid, > 0 a band this wide inside the walls
    double prev_solid = 0.;
    res.layers.resize(nl);
    for (size_t n = 0; n < nl; ++n) {
        std::vector<Loop> loops;
        for (const Loop &l : input[n].loops) {
            Loop c = clean_loop(l);
            if (c.size() >= 3 && loop_length(c) >= sp)
                loops.push_back(std::move(c));
        }
        const double phase = s.stagger ? 0.5 * double(n % 2) : 0.;
        const bool   solid = int(n) < s.floor_layers || s.fill == Fill::Solid;
        std::vector<Vec2> inner;
        if (solid)
            inner = hex_fill(loops, sp, 0.7 * sp, std::numeric_limits<double>::infinity(), phase);
        else if (s.fill == Fill::Rings)
            inner = hex_fill(loops, sp, 0.7 * sp, (s.rings + 0.7) * sp, phase);
        std::vector<Vec2> xy = inner;
        for (const Loop &l : loops) {
            std::vector<Vec2> ring = resample_loop(start_at_angle(l, center), sp, phase);
            xy.insert(xy.end(), ring.begin(), ring.end());
        }
        const size_t k = xy.size();
        if (s.pos_jitter > 0)
            for (Vec2 &p : xy)
                for (double &c : p)
                    c += std::clamp(normal(rng), -1., 1.) * s.pos_jitter;

        std::vector<Blob> &blobs = res.layers[n];
        blobs.resize(k);
        const double t = double(n) / double(std::max<size_t>(nl, 2) - 1);
        double vars[7] = {0., t, input[n].z, double(n), R, H, 0.};
        for (size_t i = 0; i < k; ++i) {
            Blob &b = blobs[i];
            b.pos = xy[i];
            b.fill = i < inner.size();
            vars[0] = std::fmod(std::atan2(xy[i][1] - center[1], xy[i][0] - center[0]) + 2 * PI, 2 * PI);
            vars[6] = unit(rng);
            double m = size_f->eval(vars);
            if (!std::isfinite(m)) {
                res.error = "Blob size formula gives an invalid number";
                res.layers.clear();
                return res;
            }
            b.mult = m;
        }
        if (s.size_jitter != 0.)
            for (Blob &b : blobs)
                b.mult *= 1. + s.size_jitter / 100. * (2. * unit(rng) - 1.);
        for (Blob &b : blobs)
            b.mult = std::clamp(b.mult, 0.1, 4.0);

        // How far each blob hangs out past the layer below: distance to the
        // wall line the blobs below sit on (so it doesn't matter whether a blob
        // lands on one blob or between two), or to the nearest blob below.
        const double limit = s.max_step / 100. * w;
        if (n > 0) {
            PointGrid grid(prev, std::max(limit, sp));
            for (Blob &b : blobs) {
                bool ok = !prev.empty() && grid.nearest_within(b.pos, limit) <= limit;
                if (!ok && !prev_loops.empty())
                    ok = distance_to_loops(b.pos, prev_loops) <= limit;
                // anything above a filled area of the layer below rests on it
                if (!ok && prev_solid != 0. && !prev_loops.empty() && inside(b.pos, prev_loops))
                    ok = prev_solid < 0. || distance_to_loops(b.pos, prev_loops) <= prev_solid;
                b.unsupported = !ok;
            }
        }
        prev = std::move(xy);
        prev_loops = std::move(loops);
        prev_solid = solid ? -1. : s.fill == Fill::Rings ? (s.rings + 0.7) * sp : 0.;
    }
    if (res.count() == 0)
        res.error = "No blobs: the shape is too small for this blob spacing.";
    return res;
}

} // namespace Slic3r::Blob
