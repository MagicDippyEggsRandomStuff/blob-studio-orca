#include "BlobExpr.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace Slic3r::Blob {

namespace {

constexpr double PI = 3.14159265358979323846;

double py_mod(double a, double b) { return a - std::floor(a / b) * b; }

double sign_of(double x) { return x > 0 ? 1. : x < 0 ? -1. : x; }

double fn_tri(double x) { return 2. / PI * std::asin(std::sin(x)); }
double fn_square(double x) { return sign_of(std::sin(x)); }
double fn_saw(double x) { return 2. * py_mod(x / (2. * PI), 1.) - 1.; }

double fn_smoothstep(double a, double b, double x)
{
    double u = std::clamp((x - a) / (b - a), 0., 1.);
    return u * u * (3. - 2. * u);
}

double fn_hash(const double *v, size_t n)
{
    double a = 0.;
    for (size_t i = 0; i < n; ++i)
        a += v[i] * (12.9898 + 78.233 * double(i));
    return py_mod(std::sin(a) * 43758.5453, 1.);
}

enum class Fn {
    Sin, Cos, Tan, Asin, Acos, Atan, Atan2, Sqrt, Exp, Log, Abs, Floor, Ceil, Round, Sign,
    Min, Max, Clip, Mod, Profile, Smoothstep, Tri, Square, Saw, Hash
};

struct FnInfo { const char *name; Fn fn; int min_args; int max_args; };

// max_args < 0: any number from min_args up
const FnInfo FUNCS[] = {
    {"sin", Fn::Sin, 1, 1},     {"cos", Fn::Cos, 1, 1},       {"tan", Fn::Tan, 1, 1},
    {"asin", Fn::Asin, 1, 1},   {"acos", Fn::Acos, 1, 1},     {"atan", Fn::Atan, 1, 1},
    {"atan2", Fn::Atan2, 2, 2}, {"sqrt", Fn::Sqrt, 1, 1},     {"exp", Fn::Exp, 1, 1},
    {"log", Fn::Log, 1, 1},     {"abs", Fn::Abs, 1, 1},       {"floor", Fn::Floor, 1, 1},
    {"ceil", Fn::Ceil, 1, 1},   {"round", Fn::Round, 1, 1},   {"sign", Fn::Sign, 1, 1},
    {"min", Fn::Min, 2, 2},     {"max", Fn::Max, 2, 2},       {"clip", Fn::Clip, 3, 3},
    {"mod", Fn::Mod, 2, 2},     {"profile", Fn::Profile, 5, -1},
    {"smoothstep", Fn::Smoothstep, 3, 3},
    {"tri", Fn::Tri, 1, 1},     {"square", Fn::Square, 1, 1}, {"saw", Fn::Saw, 1, 1},
    {"hash", Fn::Hash, 1, -1},
};

} // namespace

struct Expr::Node
{
    enum Kind { Num, Var, Neg, Add, Sub, Mul, Div, Pow, Mod, FloorDiv, Call } kind = Num;
    double value = 0.;
    int var = 0;
    Fn fn = Fn::Sin;
    std::vector<std::unique_ptr<Node>> args;

    double eval(const double *vars) const
    {
        switch (kind) {
        case Num: return value;
        case Var: return vars[var];
        case Neg: return -args[0]->eval(vars);
        default: break;
        }
        if (kind != Call) {
            double a = args[0]->eval(vars), b = args[1]->eval(vars);
            switch (kind) {
            case Add: return a + b;
            case Sub: return a - b;
            case Mul: return a * b;
            case Div: return a / b;
            case Pow: return std::pow(a, b);
            case Mod: return py_mod(a, b);
            case FloorDiv: return std::floor(a / b);
            default: return 0.;
            }
        }
        double small[8];
        std::vector<double> big;
        double *v = small;
        if (args.size() > 8) {
            big.resize(args.size());
            v = big.data();
        }
        for (size_t i = 0; i < args.size(); ++i)
            v[i] = args[i]->eval(vars);
        switch (fn) {
        case Fn::Sin: return std::sin(v[0]);
        case Fn::Cos: return std::cos(v[0]);
        case Fn::Tan: return std::tan(v[0]);
        case Fn::Asin: return std::asin(v[0]);
        case Fn::Acos: return std::acos(v[0]);
        case Fn::Atan: return std::atan(v[0]);
        case Fn::Atan2: return std::atan2(v[0], v[1]);
        case Fn::Sqrt: return std::sqrt(v[0]);
        case Fn::Exp: return std::exp(v[0]);
        case Fn::Log: return std::log(v[0]);
        case Fn::Abs: return std::abs(v[0]);
        case Fn::Floor: return std::floor(v[0]);
        case Fn::Ceil: return std::ceil(v[0]);
        case Fn::Round: return std::nearbyint(v[0]); // half to even, like numpy
        case Fn::Sign: return sign_of(v[0]);
        case Fn::Min: return std::min(v[0], v[1]);
        case Fn::Max: return std::max(v[0], v[1]);
        case Fn::Clip: return std::min(std::max(v[0], v[1]), v[2]);
        case Fn::Mod: return py_mod(v[0], v[1]);
        case Fn::Profile: return profile_curve(v[0], v + 1, args.size() - 1);
        case Fn::Smoothstep: return fn_smoothstep(v[0], v[1], v[2]);
        case Fn::Tri: return fn_tri(v[0]);
        case Fn::Square: return fn_square(v[0]);
        case Fn::Saw: return fn_saw(v[0]);
        case Fn::Hash: return fn_hash(v, args.size());
        }
        return 0.;
    }
};

namespace {

using NodePtr = std::unique_ptr<Expr::Node>;

class Parser
{
public:
    Parser(const std::string &text, const std::vector<std::string> &vars) : s(text), vars(vars) {}

    NodePtr parse()
    {
        skip();
        if (pos >= s.size())
            throw ExprError("expression is empty");
        NodePtr n = sum();
        skip();
        if (pos < s.size())
            fail(std::string("unexpected '") + s[pos] + "'");
        return n;
    }

private:
    const std::string &s;
    const std::vector<std::string> &vars;
    size_t pos = 0;

    [[noreturn]] void fail(const std::string &what) const
    {
        throw ExprError("can't read expression: " + what + " at character " + std::to_string(pos + 1));
    }
    void skip() { while (pos < s.size() && std::isspace((unsigned char)s[pos])) ++pos; }
    bool eat(const char *tok)
    {
        skip();
        size_t n = std::char_traits<char>::length(tok);
        if (s.compare(pos, n, tok) == 0) {
            pos += n;
            return true;
        }
        return false;
    }
    static NodePtr bin(Expr::Node::Kind k, NodePtr a, NodePtr b)
    {
        auto n = std::make_unique<Expr::Node>();
        n->kind = k;
        n->args.push_back(std::move(a));
        n->args.push_back(std::move(b));
        return n;
    }

    NodePtr sum()
    {
        NodePtr n = product();
        for (;;) {
            if (eat("+")) n = bin(Expr::Node::Add, std::move(n), product());
            else if (eat("-")) n = bin(Expr::Node::Sub, std::move(n), product());
            else return n;
        }
    }
    NodePtr product()
    {
        NodePtr n = unary();
        for (;;) {
            skip();
            // "**" is a power, handled below unary; don't take its first '*'
            if (s.compare(pos, 2, "**") == 0) return n;
            if (eat("//")) n = bin(Expr::Node::FloorDiv, std::move(n), unary());
            else if (eat("*")) n = bin(Expr::Node::Mul, std::move(n), unary());
            else if (eat("/")) n = bin(Expr::Node::Div, std::move(n), unary());
            else if (eat("%")) n = bin(Expr::Node::Mod, std::move(n), unary());
            else return n;
        }
    }
    // Like Python: -2**2 is -(2**2), and 2**-1 works.
    NodePtr unary()
    {
        if (eat("-")) {
            auto n = std::make_unique<Expr::Node>();
            n->kind = Expr::Node::Neg;
            n->args.push_back(unary());
            return n;
        }
        if (eat("+"))
            return unary();
        return power();
    }
    NodePtr power()
    {
        NodePtr base = atom();
        if (eat("**") || eat("^"))
            return bin(Expr::Node::Pow, std::move(base), unary());
        return base;
    }
    NodePtr atom()
    {
        skip();
        if (pos >= s.size())
            fail("expression ends too soon");
        char c = s[pos];
        if (c == '(') {
            ++pos;
            NodePtr n = sum();
            if (!eat(")"))
                fail("'(' was never closed");
            return n;
        }
        if (std::isdigit((unsigned char)c) || c == '.') {
            const char *start = s.c_str() + pos;
            char *end = nullptr;
            double v = std::strtod(start, &end);
            if (end == start)
                fail("bad number");
            pos += size_t(end - start);
            auto n = std::make_unique<Expr::Node>();
            n->value = v;
            return n;
        }
        if (std::isalpha((unsigned char)c) || c == '_') {
            size_t b = pos;
            while (pos < s.size() && (std::isalnum((unsigned char)s[pos]) || s[pos] == '_'))
                ++pos;
            std::string name = s.substr(b, pos - b);
            if (eat("("))
                return call(name);
            for (size_t i = 0; i < vars.size(); ++i)
                if (vars[i] == name) {
                    auto n = std::make_unique<Expr::Node>();
                    n->kind = Expr::Node::Var;
                    n->var = int(i);
                    return n;
                }
            auto n = std::make_unique<Expr::Node>();
            if (name == "pi") n->value = PI;
            else if (name == "tau") n->value = 2. * PI;
            else if (name == "e") n->value = std::exp(1.);
            else {
                std::string list;
                std::vector<std::string> all = vars;
                all.insert(all.end(), {"e", "pi", "tau"});
                std::sort(all.begin(), all.end());
                for (const std::string &v : all)
                    list += (list.empty() ? "" : ", ") + v;
                throw ExprError("unknown name '" + name + "' (use: " + list + ")");
            }
            return n;
        }
        fail(std::string("unexpected '") + c + "'");
    }
    NodePtr call(const std::string &name)
    {
        const FnInfo *info = nullptr;
        for (const FnInfo &f : FUNCS)
            if (name == f.name)
                info = &f;
        if (!info)
            throw ExprError("unknown function '" + name + "'");
        auto n = std::make_unique<Expr::Node>();
        n->kind = Expr::Node::Call;
        n->fn = info->fn;
        if (!eat(")")) {
            do
                n->args.push_back(sum());
            while (eat(","));
            if (!eat(")"))
                fail("missing ')' after the arguments of " + name + "()");
        }
        int k = int(n->args.size());
        if (k < info->min_args || (info->max_args >= 0 && k > info->max_args)) {
            if (info->fn == Fn::Profile)
                throw ExprError("profile(t, t0, v0, t1, v1, ...) needs at least two (t, value) pairs");
            throw ExprError(name + "() takes " + std::to_string(info->min_args) +
                            (info->max_args < 0 ? " or more" : "") + " argument" +
                            (info->min_args == 1 && info->max_args == 1 ? "" : "s"));
        }
        if (info->fn == Fn::Profile && (k - 1) % 2)
            throw ExprError("profile(t, t0, v0, t1, v1, ...) needs at least two (t, value) pairs");
        return n;
    }
};

} // namespace

Expr::Expr(const std::string &text, const std::vector<std::string> &variables)
{
    m_root = Parser(text, variables).parse();
}
Expr::~Expr() = default;
Expr::Expr(Expr &&) noexcept = default;
Expr &Expr::operator=(Expr &&) noexcept = default;

double Expr::eval(const double *values) const { return m_root->eval(values); }

double profile_curve(double t, const double *pairs, size_t count)
{
    size_t n = count / 2;
    if (n == 0)
        return 0.;
    if (t <= pairs[0])
        return pairs[1];
    for (size_t i = 0; i + 1 < n; ++i) {
        double t0 = pairs[2 * i], v0 = pairs[2 * i + 1], t1 = pairs[2 * i + 2], v1 = pairs[2 * i + 3];
        if (t1 <= t0)
            return std::nan("");
        if (t >= t0 && t <= t1) {
            double u = (t - t0) / (t1 - t0);
            return v0 + (v1 - v0) * (1. - std::cos(PI * u)) / 2.;
        }
    }
    return pairs[2 * n - 1];
}

const char *Expr::help()
{
    return "Variables\n"
           "  theta  angle around the print, 0..2*pi\n"
           "  t      height fraction, 0 at the bottom, 1 at the top\n"
           "  z      height in mm\n"
           "  n      layer number (0 = first layer)\n"
           "  R      radius: the Radius setting, or half the object's width\n"
           "  H      height of the shape or object (mm)\n"
           "  rnd    random 0..1 per blob (blob size only)\n"
           "\n"
           "Functions\n"
           "  sin cos tan asin acos atan atan2 sqrt exp log abs floor ceil round sign\n"
           "  min max clip mod smoothstep(a, b, x) hash(...)  (repeatable random 0..1)\n"
           "  tri(x) square(x) saw(x)                          (pointy / square / saw waves)\n"
           "  profile(t, t0,v0, t1,v1, ...)                    (smooth curve through points)\n"
           "\n"
           "Constants: pi tau e      Use ^ or ** for powers.\n"
           "\n"
           "Examples\n"
           "  R\n"
           "  R*(1 + 0.12*cos(5*theta))                star\n"
           "  profile(t, 0,26, 0.4,34, 0.85,24, 1,27)  classic vase\n"
           "  R*(1 + 0.08*sin(6*theta + 8*pi*t))       wavy\n"
           "  R + 3*tri(8*theta)                       zig-zag\n";
}

} // namespace Slic3r::Blob
