#pragma once

// Small, safe maths expressions for Blob Studio: blob size and shape radius
// formulas such as "R*(1 + 0.12*cos(5*theta))". Only numbers, the variables the
// caller names, arithmetic and a fixed list of functions are allowed, so a typed
// formula can't do anything but compute a number.
//
// Standard C++ only, so the planner can be tested without the rest of libslic3r.

#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace Slic3r::Blob {

class ExprError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

class Expr
{
public:
    struct Node;

    // Parses text; throws ExprError naming the problem. `variables` lists the
    // names the formula may use (pi, tau and e are always there).
    Expr(const std::string &text, const std::vector<std::string> &variables);
    ~Expr();
    Expr(Expr &&) noexcept;
    Expr &operator=(Expr &&) noexcept;

    // Value for one set of variables, in the order given to the constructor.
    double eval(const double *values) const;
    double eval(const std::vector<double> &values) const { return eval(values.data()); }

    // Help text listing the variables, functions and examples.
    static const char *help();

private:
    std::unique_ptr<Node> m_root;
};

// Smooth curve through (t, value) points, as the shape builder's side profile:
// cosine eased between points, flat outside them. `pairs` is t0, v0, t1, v1, ...
double profile_curve(double t, const double *pairs, size_t count);

} // namespace Slic3r::Blob
