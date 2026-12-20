#pragma once

// Blob Studio: the shape builder. Makes a vase, pot or bowl from a side
// profile (dots dragged on a side view), a cross-section pattern and ripples,
// or from a radius formula, and puts it on the plate as a new object.

#include "GUI_Utils.hpp"
#include "libslic3r/Blob/BlobShape.hpp"
#include "libslic3r/PrintConfig.hpp"

#include <wx/panel.h>

#include <array>
#include <vector>

class wxBoxSizer;
class wxStaticText;
class wxTextCtrl;
class ComboBox;
class TextInput;
class SpinInput;

namespace Slic3r { namespace GUI {

// Side view of the shape; drag the dots to change the profile.
class BlobProfileEditor : public wxPanel
{
public:
    BlobProfileEditor(wxWindow *parent, std::vector<std::array<double, 2>> points, double height);

    const std::vector<std::array<double, 2>> &points() const { return m_points; }
    void set_points(std::vector<std::array<double, 2>> points);
    void set_height(double height);
    void rescale();

private:
    std::vector<std::array<double, 2>> m_points; // (height fraction, radius mm)
    double                             m_height;
    int                                m_drag  = -1;
    int                                m_hover = -1;

    wxRect   frame() const;
    double   r_max() const;
    wxPoint  to_px(double t, double r) const;
    std::array<double, 2> from_px(const wxPoint &p) const;
    int      hit(const wxPoint &p) const;
    void     changed();

    void on_paint(wxPaintEvent &e);
    void on_left_down(wxMouseEvent &e);
    void on_left_up(wxMouseEvent &e);
    void on_motion(wxMouseEvent &e);
    void on_double_click(wxMouseEvent &e);
    void on_right_down(wxMouseEvent &e);
    void on_capture_lost(wxMouseCaptureLostEvent &e);
};

class BlobShapeDialog : public DPIDialog
{
public:
    explicit BlobShapeDialog(wxWindow *parent);

    // Builds the mesh and adds it to the plate. Returns false (after telling
    // the user why) when the shape can't be made.
    bool add_to_plate();

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    ::ComboBox          *m_preset          = nullptr;
    ::ComboBox          *m_source          = nullptr;
    BlobProfileEditor *m_profile         = nullptr;
    ::ComboBox          *m_section         = nullptr;
    ::SpinInput         *m_section_n       = nullptr;
    ::TextInput         *m_section_depth   = nullptr;
    ::TextInput         *m_pattern_spiral  = nullptr;
    ::SpinInput         *m_ripples         = nullptr;
    ::TextInput         *m_ripple_depth    = nullptr;
    wxTextCtrl        *m_formula         = nullptr;
    ::TextInput         *m_R               = nullptr;
    ::TextInput         *m_height          = nullptr;
    ::TextInput         *m_twist           = nullptr;
    wxBoxSizer        *m_builder_sizer   = nullptr;
    wxBoxSizer        *m_formula_sizer   = nullptr;
    wxStaticText      *m_status          = nullptr;
    // settings the chosen preset gives the new object (blob size, spikes, ...)
    DynamicPrintConfig m_object_config;

    Blob::ShapeSettings read() const;
    void                load(const Blob::ShapeSettings &s);
    void                apply_preset(int index);
    void                show_source();
    void                enable_pattern();
    void                edit_as_formula();
};

}} // namespace Slic3r::GUI
