#include "BlobShapeDialog.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "GUI_ObjectList.hpp"
#include "I18N.hpp"
#include "format.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "Plater.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/DialogButtons.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/SpinInput.hpp"
#include "Widgets/StateColor.hpp"
#include "Widgets/TextInput.hpp"

#include "libslic3r/Blob/BlobExpr.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>

namespace Slic3r { namespace GUI {

namespace {

using Profile = std::vector<std::array<double, 2>>;

struct ShapePreset
{
    const char          *name;
    Blob::ShapeSettings  shape;
    // settings the new object gets of its own, e.g. {"blob_spike_height", "1.4"}
    std::vector<std::pair<const char *, const char *>> object_settings;
};

Blob::ShapeSettings builder(Profile profile, double height)
{
    Blob::ShapeSettings s;
    s.profile = std::move(profile);
    s.height  = height;
    return s;
}

Blob::ShapeSettings with_section(Blob::ShapeSettings s, Blob::Section section, int n, double depth, double spiral = 0.)
{
    s.section        = section;
    s.section_n      = n;
    s.section_depth  = depth;
    s.pattern_spiral = spiral;
    return s;
}

Blob::ShapeSettings formula(const char *expr, double R, double height)
{
    Blob::ShapeSettings s;
    s.use_formula = true;
    s.r_expr      = expr;
    s.R           = R;
    s.height      = height;
    return s;
}

// Blob Studio's presets.
const std::vector<ShapePreset> &shape_presets()
{
    static const std::vector<ShapePreset> presets = [] {
        std::vector<ShapePreset> p;
        p.push_back({L("Classic vase"), builder({{0, 26}, {0.4, 34}, {0.85, 24}, {1, 27}}, 80), {}});
        p.push_back({L("Small test ring"), builder({{0, 10}, {1, 10}}, 8), {}});
        p.push_back({L("Cylinder"), builder({{0, 25}, {1, 25}}, 60), {}});
        {
            auto s  = with_section(builder({{0, 28}, {1, 28}}, 60), Blob::Section::Star, 5, 12);
            s.twist = 1.2;
            p.push_back({L("Star pot (twisted)"), s, {}});
        }
        p.push_back({L("Wavy pot"), with_section(builder({{0, 28}, {1, 28}}, 60), Blob::Section::Wavy, 6, 8, -120), {}});
        {
            auto s  = with_section(builder({{0, 24}, {0.5, 30}, {1, 26}}, 70), Blob::Section::Polygon, 6, 12);
            s.twist = 1.0;
            p.push_back({L("Hexagon spiral"), s, {}});
        }
        p.push_back({L("Flower bowl"), with_section(builder({{0, 22}, {0.7, 33}, {1, 35}}, 45), Blob::Section::Flower, 8, 10),
                     {{"blob_floor_layers", "2"}}});
        {
            auto s         = builder({{0, 22}, {1, 22}}, 80);
            s.ripples      = 4;
            s.ripple_depth = 6;
            p.push_back({L("Ripple tower"), s, {}});
        }
        p.push_back({L("Spiky cactus pot"), builder({{0, 24}, {0.5, 30}, {1, 28}}, 60),
                     {{"blob_spike_height", "1.4"}, {"blob_spike_plastic", "15"}}});
        p.push_back({L("Lattice lampshade"), builder({{0, 45}, {1, 35}}, 90),
                     {{"blob_spacing", "3.6"}, {"blob_floor_layers", "0"}}});
        p.push_back({L("Pebble bowl (random)"), builder({{0, 22}, {0.7, 33}, {1, 35}}, 50),
                     {{"blob_size_formula", "0.6 + 0.9*rnd"}, {"blob_position_jitter", "0.3"}, {"blob_floor_layers", "2"}}});
        p.push_back({L("Big-to-small blobs"), builder({{0, 26}, {1, 26}}, 70), {{"blob_size_formula", "1.5 - 0.9*t"}}});
        {
            auto s  = formula("R + 3*tri(8*theta)", 22, 90);
            s.twist = 2;
            p.push_back({L("Zig-zag tower (formula)"), s, {}});
        }
        p.push_back({L("Bumpy dots (formula)"),
                     formula("R + 1.5*max(0, sign(hash(floor(theta*8/pi), n) - 0.7))", 26, 60), {}});
        return p;
    }();
    return presets;
}

const std::vector<std::pair<Blob::Section, const char *>> &sections()
{
    static const std::vector<std::pair<Blob::Section, const char *>> s{
        {Blob::Section::Round, L("Round")},   {Blob::Section::Polygon, L("Polygon")}, {Blob::Section::Star, L("Star")},
        {Blob::Section::Flower, L("Flower")}, {Blob::Section::Wavy, L("Wavy")},       {Blob::Section::Gear, L("Gear")},
    };
    return s;
}

double read_number(const ::TextInput *input, double fallback)
{
    double v = fallback;
    wxString text = input->GetTextCtrl()->GetValue();
    text.Replace(",", ".");
    if (!text.ToCDouble(&v) || !std::isfinite(v))
        v = fallback;
    return v;
}

wxString number_text(double v)
{
    wxString s = wxString::FromCDouble(v, 3);
    if (s.Contains("."))
        while (s.EndsWith("0"))
            s.RemoveLast();
    if (s.EndsWith("."))
        s.RemoveLast();
    return s;
}

const DynamicPrintConfig &print_config() { return wxGetApp().preset_bundle->prints.get_edited_preset().config; }

double print_float(const char *key, double fallback)
{
    const DynamicPrintConfig &c = print_config();
    return c.has(key) ? c.opt_float(key) : fallback;
}

} // namespace

// ---------------------------------------------------------------------------
// Profile editor
// ---------------------------------------------------------------------------

BlobProfileEditor::BlobProfileEditor(wxWindow *parent, std::vector<std::array<double, 2>> points, double height)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxFULL_REPAINT_ON_RESIZE)
    , m_points(Blob::clean_profile(std::move(points)))
    , m_height(height)
{
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    rescale();
    SetToolTip(_L("Drag the dots to shape the side. Double-click to add a dot, right-click a dot to remove it."));
    Bind(wxEVT_PAINT, &BlobProfileEditor::on_paint, this);
    Bind(wxEVT_LEFT_DOWN, &BlobProfileEditor::on_left_down, this);
    Bind(wxEVT_LEFT_UP, &BlobProfileEditor::on_left_up, this);
    Bind(wxEVT_MOTION, &BlobProfileEditor::on_motion, this);
    Bind(wxEVT_LEFT_DCLICK, &BlobProfileEditor::on_double_click, this);
    Bind(wxEVT_RIGHT_DOWN, &BlobProfileEditor::on_right_down, this);
    Bind(wxEVT_MOUSE_CAPTURE_LOST, &BlobProfileEditor::on_capture_lost, this);
    Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent &e) {
        if (m_drag < 0 && m_hover >= 0) {
            m_hover = -1;
            Refresh();
        }
        e.Skip();
    });
}

void BlobProfileEditor::rescale()
{
    SetMinSize(wxSize(FromDIP(300), FromDIP(300)));
    Refresh();
}

void BlobProfileEditor::set_points(std::vector<std::array<double, 2>> points)
{
    m_points = Blob::clean_profile(std::move(points));
    m_drag = m_hover = -1;
    Refresh();
}

void BlobProfileEditor::set_height(double height)
{
    m_height = height;
    Refresh();
}

wxRect BlobProfileEditor::frame() const
{
    const wxSize sz  = GetClientSize();
    const int    pad = FromDIP(12);
    const int    top = FromDIP(26);
    return wxRect(pad, top, std::max(sz.x - 2 * pad, 10), std::max(sz.y - top - pad, 10));
}

double BlobProfileEditor::r_max() const
{
    double m = 20.;
    for (const auto &p : m_points)
        m = std::max(m, p[1]);
    return std::ceil(m * 1.25 / 10.) * 10.;
}

wxPoint BlobProfileEditor::to_px(double t, double r) const
{
    const wxRect f  = frame();
    const double cx = f.x + f.width / 2.;
    return wxPoint(int(std::lround(cx + r / r_max() * f.width / 2.)), int(std::lround(f.GetBottom() - t * f.height)));
}

std::array<double, 2> BlobProfileEditor::from_px(const wxPoint &p) const
{
    const wxRect f  = frame();
    const double cx = f.x + f.width / 2.;
    const double t  = std::clamp((f.GetBottom() - p.y) / double(f.height), 0., 1.);
    const double r  = std::clamp((p.x - cx) / (f.width / 2.) * r_max(), 1., 150.);
    return {t, r};
}

int BlobProfileEditor::hit(const wxPoint &p) const
{
    const int reach = FromDIP(9);
    for (size_t i = 0; i < m_points.size(); ++i) {
        const wxPoint q = to_px(m_points[i][0], m_points[i][1]);
        if (std::abs(q.x - p.x) <= reach && std::abs(q.y - p.y) <= reach)
            return int(i);
    }
    return -1;
}

void BlobProfileEditor::changed()
{
    wxCommandEvent evt(wxEVT_TEXT, GetId());
    evt.SetEventObject(this);
    ProcessWindowEvent(evt);
}

void BlobProfileEditor::on_paint(wxPaintEvent &)
{
    wxAutoBufferedPaintDC dc(this);
    const bool     dark   = wxGetApp().dark_mode();
    const wxColour bg     = dark ? wxColour(0x2d, 0x2d, 0x31) : wxColour(0xf7, 0xf7, 0xf7);
    const wxColour grid   = dark ? wxColour(0x45, 0x45, 0x4a) : wxColour(0xdd, 0xdd, 0xdd);
    const wxColour text   = dark ? wxColour(0xb0, 0xb0, 0xb0) : wxColour(0x60, 0x60, 0x60);
    const wxColour accent(0xe8, 0x73, 0x4a);
    dc.SetBackground(wxBrush(bg));
    dc.Clear();

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
    if (!gc)
        return;
    const wxRect f  = frame();
    const double cx = f.x + f.width / 2.;

    // 10 mm grid
    gc->SetPen(wxPen(grid, 1));
    const double rm = r_max();
    for (double r = 0; r <= rm + 1e-6; r += 10.)
        for (int side : {-1, 1}) {
            const double x = cx + side * r / rm * f.width / 2.;
            gc->StrokeLine(x, f.y, x, f.GetBottom());
        }
    if (m_height > 0)
        for (double z = 0; z <= m_height + 1e-6; z += 10.) {
            const double y = f.GetBottom() - z / m_height * f.height;
            gc->StrokeLine(f.x, y, f.GetRight(), y);
        }
    gc->SetPen(wxPen(grid, 1, wxPENSTYLE_SHORT_DASH));
    gc->StrokeLine(cx, f.y, cx, f.GetBottom());

    // the side, mirrored, as Blob Studio draws it
    std::vector<double> flat;
    for (const auto &p : m_points) {
        flat.push_back(p[0]);
        flat.push_back(p[1]);
    }
    wxGraphicsPath path = gc->CreatePath();
    const int steps = 120;
    for (int i = 0; i <= steps; ++i) {
        const double t = double(i) / steps;
        const wxPoint q = to_px(t, Blob::profile_curve(t, flat.data(), flat.size()));
        if (i == 0)
            path.MoveToPoint(q.x, q.y);
        else
            path.AddLineToPoint(q.x, q.y);
    }
    for (int i = steps; i >= 0; --i) {
        const double t = double(i) / steps;
        const wxPoint q = to_px(t, Blob::profile_curve(t, flat.data(), flat.size()));
        path.AddLineToPoint(2 * cx - q.x, q.y);
    }
    path.CloseSubpath();
    gc->SetBrush(wxBrush(wxColour(accent.Red(), accent.Green(), accent.Blue(), 70)));
    gc->SetPen(wxPen(accent, FromDIP(2)));
    gc->DrawPath(path);

    for (size_t i = 0; i < m_points.size(); ++i) {
        const wxPoint q = to_px(m_points[i][0], m_points[i][1]);
        const double  r = FromDIP(int(i) == m_hover || int(i) == m_drag ? 6 : 5);
        gc->SetBrush(wxBrush(accent));
        gc->SetPen(wxPen(*wxWHITE, FromDIP(2)));
        gc->DrawEllipse(q.x - r, q.y - r, 2 * r, 2 * r);
    }

    gc->SetFont(Label::Body_12, text);
    wxString caption = format_wxstr(_L("Side view · %1% mm tall · grid 10 mm"), into_u8(number_text(m_height)));
    if (m_drag >= 0 || m_hover >= 0) {
        const auto &p = m_points[m_drag >= 0 ? m_drag : m_hover];
        caption = format_wxstr(_L("height %1% mm · radius %2% mm"), into_u8(number_text(p[0] * m_height)), into_u8(number_text(p[1])));
    }
    gc->DrawText(caption, f.x, FromDIP(5));
}

void BlobProfileEditor::on_left_down(wxMouseEvent &e)
{
    m_drag = hit(e.GetPosition());
    if (m_drag >= 0 && !HasCapture())
        CaptureMouse();
    Refresh();
    e.Skip();
}

void BlobProfileEditor::on_left_up(wxMouseEvent &e)
{
    if (HasCapture())
        ReleaseMouse();
    if (m_drag >= 0) {
        m_drag = -1;
        m_points = Blob::clean_profile(m_points);
        changed();
    }
    Refresh();
    e.Skip();
}

void BlobProfileEditor::on_motion(wxMouseEvent &e)
{
    if (m_drag >= 0 && e.Dragging()) {
        auto p = from_px(e.GetPosition());
        // the bottom and top dots stay at the bottom and top
        if (m_drag == 0)
            p[0] = 0.;
        else if (m_drag == int(m_points.size()) - 1)
            p[0] = 1.;
        else
            p[0] = std::clamp(p[0], m_points[m_drag - 1][0] + 0.01, m_points[m_drag + 1][0] - 0.01);
        m_points[m_drag] = p;
        changed();
        Refresh();
    } else {
        const int h = hit(e.GetPosition());
        if (h != m_hover) {
            m_hover = h;
            Refresh();
        }
    }
    e.Skip();
}

void BlobProfileEditor::on_double_click(wxMouseEvent &e)
{
    if (hit(e.GetPosition()) < 0) {
        m_points.push_back(from_px(e.GetPosition()));
        m_points = Blob::clean_profile(m_points);
        changed();
        Refresh();
    }
    e.Skip();
}

void BlobProfileEditor::on_right_down(wxMouseEvent &e)
{
    const int h = hit(e.GetPosition());
    // the bottom and top dots can't go
    if (h > 0 && h + 1 < int(m_points.size())) {
        m_points.erase(m_points.begin() + h);
        m_hover = -1;
        changed();
        Refresh();
    }
    e.Skip();
}

void BlobProfileEditor::on_capture_lost(wxMouseCaptureLostEvent &)
{
    m_drag = -1;
    Refresh();
}

// ---------------------------------------------------------------------------
// Dialog
// ---------------------------------------------------------------------------

BlobShapeDialog::BlobShapeDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Add blob shape"),
                wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
{
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    auto  label = [this](const wxString &text) { return new wxStaticText(this, wxID_ANY, text); };
    auto  text_input = [this](const wxString &suffix) {
        return new ::TextInput(this, "", suffix, "", wxDefaultPosition, wxSize(FromDIP(120), -1), wxTE_PROCESS_ENTER);
    };
    auto  row = [](wxSizer *grid, wxWindow *lbl, wxWindow *ctrl) {
        grid->Add(lbl, 0, wxALIGN_CENTER_VERTICAL);
        grid->Add(ctrl, 0, wxALIGN_CENTER_VERTICAL);
    };

    // preset and source
    auto *top = new wxFlexGridSizer(2, FromDIP(6), FromDIP(16));
    m_preset = new ::ComboBox(this, wxID_ANY, "", wxDefaultPosition, wxSize(FromDIP(220), -1), 0, nullptr, wxCB_READONLY);
    m_preset->Append(_L("— choose —"));
    for (const ShapePreset &p : shape_presets())
        m_preset->Append(_(p.name));
    m_preset->SetSelection(0);
    row(top, label(_L("Preset")), m_preset);
    m_source = new ::ComboBox(this, wxID_ANY, "", wxDefaultPosition, wxSize(FromDIP(220), -1), 0, nullptr, wxCB_READONLY);
    m_source->Append(_L("Shape builder"));
    m_source->Append(_L("Maths formula"));
    m_source->SetSelection(0);
    row(top, label(_L("Shape from")), m_source);
    sizer->Add(top, 0, wxALL, FromDIP(12));

    // shape builder
    m_builder_sizer = new wxBoxSizer(wxHORIZONTAL);
    m_profile = new BlobProfileEditor(this, Blob::ShapeSettings().profile, 80.);
    m_builder_sizer->Add(m_profile, 1, wxEXPAND | wxRIGHT, FromDIP(16));
    auto *bgrid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(16));
    m_section = new ::ComboBox(this, wxID_ANY, "", wxDefaultPosition, wxSize(FromDIP(120), -1), 0, nullptr, wxCB_READONLY);
    for (const auto &s : sections())
        m_section->Append(_(s.second));
    m_section->SetSelection(0);
    row(bgrid, label(_L("Cross-section")), m_section);
    m_section_n = new ::SpinInput(this, "", "", wxDefaultPosition, wxSize(FromDIP(120), -1), wxSP_ARROW_KEYS, 3, 40, 5);
    row(bgrid, label(_L("Sides / points")), m_section_n);
    m_section_depth = text_input("%");
    row(bgrid, label(_L("Pattern depth")), m_section_depth);
    m_pattern_spiral = text_input(L"°");
    m_pattern_spiral->SetToolTip(_L("Turns the pattern this much from bottom to top, so it spirals up the sides."));
    row(bgrid, label(_L("Pattern spiral")), m_pattern_spiral);
    m_ripples = new ::SpinInput(this, "", "", wxDefaultPosition, wxSize(FromDIP(120), -1), wxSP_ARROW_KEYS, 0, 40, 0);
    m_ripples->SetToolTip(_L("Bands that bulge in and out going up."));
    row(bgrid, label(_L("Ripples up the side")), m_ripples);
    m_ripple_depth = text_input("%");
    row(bgrid, label(_L("Ripple depth")), m_ripple_depth);
    auto *edit_btn = new Button(this, _L("Edit as formula") + dots);
    edit_btn->SetStyle(ButtonStyle::Regular, ButtonType::Parameter);
    auto *bcol = new wxBoxSizer(wxVERTICAL);
    bcol->Add(bgrid);
    bcol->Add(edit_btn, 0, wxTOP, FromDIP(12));
    m_builder_sizer->Add(bcol);
    sizer->Add(m_builder_sizer, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

    // formula
    m_formula_sizer = new wxBoxSizer(wxVERTICAL);
    m_formula_sizer->Add(label(_L("Radius formula r =")));
    m_formula = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxSize(FromDIP(520), FromDIP(70)), wxTE_MULTILINE);
    m_formula->SetToolTip(_L("Radius in mm for each angle and height. Click Formula help for the variables and examples."));
    m_formula_sizer->Add(m_formula, 0, wxEXPAND | wxTOP, FromDIP(4));
    auto *fgrid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(16));
    m_R = text_input("mm");
    m_R->SetToolTip(_L("Available as R in formulas."));
    row(fgrid, label(_L("Radius R")), m_R);
    m_formula_sizer->Add(fgrid, 0, wxTOP, FromDIP(8));
    auto *help_btn = new Button(this, _L("Formula help"));
    help_btn->SetStyle(ButtonStyle::Regular, ButtonType::Parameter);
    m_formula_sizer->Add(help_btn, 0, wxTOP, FromDIP(8));
    sizer->Add(m_formula_sizer, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

    // both
    auto *cgrid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(16));
    m_height = text_input("mm");
    m_height->SetToolTip(_L("Available as H in formulas."));
    row(cgrid, label(_L("Height")), m_height);
    m_twist = text_input(_L(u8"°/layer"));
    row(cgrid, label(_L("Twist")), m_twist);
    sizer->Add(cgrid, 0, wxALL, FromDIP(12));

    m_status = new wxStaticText(this, wxID_ANY, "");
    m_status->SetForegroundColour(StateColor::darkModeColorFor(wxColour("#6B6B6B")));
    sizer->Add(m_status, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

    auto *btns = new DialogButtons(this, {"OK", "Cancel"});
    btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        if (add_to_plate())
            EndModal(wxID_OK);
    });
    btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(btns, 0, wxEXPAND);

    m_preset->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &e) {
        apply_preset(m_preset->GetSelection() - 1);
        e.Skip();
    });
    m_source->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &e) {
        show_source();
        e.Skip();
    });
    m_section->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &e) {
        enable_pattern();
        e.Skip();
    });
    m_height->GetTextCtrl()->Bind(wxEVT_TEXT, [this](wxCommandEvent &e) {
        m_profile->set_height(std::max(read_number(m_height, 80.), 1.));
        e.Skip();
    });
    edit_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { edit_as_formula(); });
    help_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        InfoDialog(this, _L("Formula help"), from_u8(Blob::Expr::help())).ShowModal();
    });

    m_status->SetLabel(format_wxstr(_L("Made for %1% mm blob layers (the process setting). The new object is printed as blobs like any other."),
                                    into_u8(number_text(print_float("blob_layer_height", 1.6)))));
    load(Blob::ShapeSettings());
    show_source();

    SetSizerAndFit(sizer);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

Blob::ShapeSettings BlobShapeDialog::read() const
{
    Blob::ShapeSettings s;
    s.use_formula    = m_source->GetSelection() == 1;
    s.profile        = m_profile->points();
    const int sec    = std::max(m_section->GetSelection(), 0);
    s.section        = sections()[size_t(std::min<int>(sec, int(sections().size()) - 1))].first;
    s.section_n      = m_section_n->GetValue();
    s.section_depth  = std::clamp(read_number(m_section_depth, 12.), 1., 50.);
    s.pattern_spiral = std::clamp(read_number(m_pattern_spiral, 0.), -1080., 1080.);
    s.ripples        = m_ripples->GetValue();
    s.ripple_depth   = std::clamp(read_number(m_ripple_depth, 5.), 1., 30.);
    s.r_expr         = into_u8(m_formula->GetValue());
    s.R              = std::clamp(read_number(m_R, 25.), 3., 120.);
    s.height         = std::clamp(read_number(m_height, 80.), 1., 400.);
    s.twist          = std::clamp(read_number(m_twist, 0.), -20., 20.);
    s.layer_height   = print_float("blob_layer_height", 1.6);
    s.min_radius     = print_float("blob_width", 3.0) / 2.;
    return s;
}

void BlobShapeDialog::load(const Blob::ShapeSettings &s)
{
    m_source->SetSelection(s.use_formula ? 1 : 0);
    m_profile->set_points(s.profile);
    m_profile->set_height(s.height);
    for (size_t i = 0; i < sections().size(); ++i)
        if (sections()[i].first == s.section)
            m_section->SetSelection(int(i));
    m_section_n->SetValue(s.section_n);
    m_section_depth->GetTextCtrl()->SetValue(number_text(s.section_depth));
    m_pattern_spiral->GetTextCtrl()->SetValue(number_text(s.pattern_spiral));
    m_ripples->SetValue(s.ripples);
    m_ripple_depth->GetTextCtrl()->SetValue(number_text(s.ripple_depth));
    m_formula->SetValue(from_u8(s.r_expr));
    m_R->GetTextCtrl()->SetValue(number_text(s.R));
    m_height->GetTextCtrl()->SetValue(number_text(s.height));
    m_twist->GetTextCtrl()->SetValue(number_text(s.twist));
    enable_pattern();
}

// A round cross-section has no pattern to set, and a polygon's depth follows from its sides.
void BlobShapeDialog::enable_pattern()
{
    const Blob::Section section   = sections()[size_t(std::max(m_section->GetSelection(), 0))].first;
    const bool          patterned = section != Blob::Section::Round;
    m_section_n->Enable(patterned);
    m_section_depth->Enable(patterned && section != Blob::Section::Polygon);
    m_pattern_spiral->Enable(patterned);
}

void BlobShapeDialog::apply_preset(int index)
{
    if (index < 0 || index >= int(shape_presets().size()))
        return;
    const ShapePreset &p = shape_presets()[size_t(index)];
    load(p.shape);
    m_object_config.clear();
    for (const auto &[key, value] : p.object_settings) {
        ConfigSubstitutionContext ctx(ForwardCompatibilitySubstitutionRule::Disable);
        m_object_config.set_deserialize(key, value, ctx);
    }
    show_source();
}

void BlobShapeDialog::show_source()
{
    const bool formula = m_source->GetSelection() == 1;
    m_builder_sizer->ShowItems(!formula);
    m_formula_sizer->ShowItems(formula);
    Layout();
    GetSizer()->SetSizeHints(this);
    Fit();
}

void BlobShapeDialog::edit_as_formula()
{
    const Blob::ShapeSettings s = read();
    m_formula->SetValue(from_u8(Blob::builder_formula(s)));
    m_source->SetSelection(1);
    show_source();
}

bool BlobShapeDialog::add_to_plate()
{
    const Blob::ShapeSettings s    = read();
    const Blob::ShapeMesh     mesh = Blob::build_shape(s);
    if (!mesh.error.empty()) {
        MessageDialog(this, from_u8(mesh.error), _L("Add blob shape"), wxOK | wxICON_WARNING).ShowModal();
        return false;
    }
    indexed_triangle_set its;
    its.vertices.reserve(mesh.vertices.size());
    for (const auto &v : mesh.vertices)
        its.vertices.emplace_back(v[0], v[1], v[2]);
    its.indices.reserve(mesh.faces.size());
    for (const auto &f : mesh.faces)
        its.indices.emplace_back(f[0], f[1], f[2]);

    const int  preset = m_preset->GetSelection() - 1;
    wxString   name   = preset >= 0 && preset < int(shape_presets().size()) ? _(shape_presets()[size_t(preset)].name) : _L("Blob shape");
    Plater::TakeSnapshot snapshot(wxGetApp().plater(), _u8L("Add blob shape"));
    wxGetApp().obj_list()->load_mesh_object(TriangleMesh(std::move(its)), name, true,
                                            m_object_config.empty() ? nullptr : &m_object_config);
    wxGetApp().mainframe->update_title();
    if (!mesh.warning.empty())
        MessageDialog(this, from_u8(mesh.warning), _L("Add blob shape"), wxOK | wxICON_INFORMATION).ShowModal();
    return true;
}

void BlobShapeDialog::on_dpi_changed(const wxRect &)
{
    m_profile->rescale();
    for (::TextInput *t : {m_section_depth, m_pattern_spiral, m_ripple_depth, m_R, m_height, m_twist})
        t->Rescale();
    m_section_n->Rescale();
    m_ripples->Rescale();
    m_preset->Rescale();
    m_source->Rescale();
    m_section->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
