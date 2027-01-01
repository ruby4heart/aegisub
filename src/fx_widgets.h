// Copyright (c) 2026, the Aegisub FX contributors
//
// Permission to use, copy, modify, and distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
/// @file fx_widgets.h
/// @brief Flat controls in the colours of the theme for the effect windows

#pragma once

#include <functional>
#include <memory>
#include <vector>
#include <wx/bmpbndl.h>
#include <wx/colour.h>
#include <wx/defs.h>
#include <wx/timer.h>
#include <wx/window.h>

struct VideoFrame;
class wxDC;
class wxScrollHelper;

namespace flat {
/// Filled rectangle with smooth round corners
void Round(wxDC& dc, wxRect const& rect, double radius, wxColour const& fill, wxColour const& border = wxNullColour);

/// Paint the corners outside of a rounded rectangle over
void Corners(wxDC& dc, wxRect const& rect, int radius, wxColour const& outside);

/// Thin round border on top of existing contents
void Frame(wxDC& dc, wxRect const& rect, int radius, wxColour const& border, wxColour const& outside);

/// Smooth connected lines with round ends
void Lines(wxDC& dc, std::vector<wxRealPoint> const& points, double width, wxColour const& colour);

/// Icon with reduced opacity
wxBitmap Faded(wxBitmap const& bitmap, double opacity);

/// Base class which takes care of flicker-free painting and of the mouse
class Control : public wxWindow {
protected:
	bool hovered = false, pressed = false;
	virtual void Paint(wxDC& dc) = 0;
	virtual void Click(wxPoint) { }
	virtual bool AcceptsFocus() const override { return false; }
	wxColour Background() const;
	/// Don't show a tooltip again which is already visible
	void ChangeTip(wxString const& tip);
public:
	Control(wxWindow *parent, wxSize const& size = wxDefaultSize);
	bool Enable(bool enable = true) override;
};

/// Emits wxEVT_BUTTON
class Button final : public Control {
public:
	enum Look { NORMAL, PRIMARY, GHOST };
	Button(wxWindow *parent, wxString const& label, Look look = NORMAL, wxBitmapBundle const& icon = {}, wxString const& tip = "");
	void SetLabel(wxString const& label) override;
	void SetActive(bool new_active) { if (active != new_active) { active = new_active; Refresh(); } }
	bool IsActive() const { return active; }
	void SetLook(Look new_look) { look = new_look; Refresh(); }
private:
	Look look;
	wxBitmapBundle icon;
	bool active = false;
	void Paint(wxDC& dc) override;
	void Click(wxPoint) override;
	wxSize DoGetBestSize() const override;
};

/// A row of small buttons which wraps if there is not enough space
class Chips final : public Control {
public:
	/// @param multiple Allow any number of active chips instead of exactly one
	Chips(wxWindow *parent, std::vector<wxString> labels, bool multiple, std::function<void()> on_change);
	bool IsActive(size_t i) const { return chips[i].active; }
	int GetSelection() const;
	void SetSelection(size_t i);
	void SetActive(size_t i, bool active) { chips[i].active = active; Refresh(); }
	/// Height needed for a width
	int Layout(int width);
private:
	struct Chip { wxString label; wxRect rect; bool active; };
	std::vector<Chip> chips;
	bool multiple;
	int hover = -1;
	std::function<void()> on_change;
	int Find(wxPoint pos) const;
	void Paint(wxDC& dc) override;
	void Click(wxPoint pos) override;
	wxSize DoGetBestSize() const override;
};

/// Label, track and value in one line
class Slider final : public Control {
public:
	Slider(wxWindow *parent, wxString const& label, double value, double minimum, double maximum, double normal, double step,
		wxString const& unit, std::function<void(double)> on_change);
private:
	wxString label, unit;
	double value, minimum, maximum, normal, step;
	std::function<void(double)> on_change;
	wxRect Track() const;
	void Set(double new_value);
	void Paint(wxDC& dc) override;
	void Drag(int x);
	wxSize DoGetBestSize() const override;
};

/// Label and colour in one line
class Swatch final : public Control {
public:
	/// @param colour BBGGRR
	/// @param easy Show a small window with colours instead of the one with all the numbers
	Swatch(wxWindow *parent, wxString const& label, std::string colour, std::function<void(std::string)> on_change, bool easy = false);
private:
	bool easy;
	wxString label;
	std::string colour;
	std::function<void(std::string)> on_change;
	void Paint(wxDC& dc) override;
	void Click(wxPoint) override;
	wxSize DoGetBestSize() const override;
};

/// Row or column of icons which looks the same on every system. What doesn't fit ends up in a menu.
class ToolBar : public Control {
public:
	ToolBar(wxWindow *parent, bool vertical = false, int icon_size = 0);
	/// Called with the id of the tool
	std::function<void(int)> on_tool;
	void AddTool(int id, wxString const& label, wxBitmapBundle const& icon, wxString const& tip, wxItemKind kind = wxITEM_NORMAL);
	/// Show a text next to the last added icon as long as there is enough space
	void SetCaption(wxString const& caption) { tools.back().caption = caption; }
	void AddSeparator();
	void ClearTools();
	/// Has to be called after adding tools
	void Realize();
	void EnableTool(int id, bool enable);
	void ToggleTool(int id, bool active);
	void SetToolNormalBitmap(int id, wxBitmapBundle const& icon);
	/// Allow the toolbar to get smaller than its tools
	void SetShrink(bool allow) { shrink = allow; }
private:
	struct Tool {
		int id = 0;
		wxString label, caption, tip;
		wxBitmapBundle icon;
		wxItemKind kind = wxITEM_SEPARATOR;
		bool enabled = true, active = false;
		wxRect rect;
	};
	std::vector<Tool> tools;
	bool vertical, shrink = false, captions = false;
	int icon_size, hover = -1, down = -1;
	/// Number of tools which are visible
	int visible = 0;
	wxRect more;
	int Cell() const;
	int Place(bool with_captions);
	void Arrange();
	int Find(wxPoint pos) const;
	void ShowMore();
	void Paint(wxDC& dc) override;
	void Click(wxPoint pos) override;
	wxSize DoGetBestSize() const override;
};

/// A few choices of which exactly one is active
class Segments final : public Control {
public:
	Segments(wxWindow *parent, std::vector<wxString> labels, std::vector<wxString> tips, std::function<void(int)> on_change);
	void SetSelection(int i) { if (i != selection) { selection = i; Refresh(); } }
private:
	std::vector<wxString> labels, tips;
	std::function<void(int)> on_change;
	int selection = 0, hover = -1;
	int Find(wxPoint pos) const;
	wxRect Rect(size_t i) const;
	void Paint(wxDC& dc) override;
	void Click(wxPoint pos) override;
	wxSize DoGetBestSize() const override;
};

/// Slim vertical scrollbar
class ScrollBar final : public Control {
public:
	ScrollBar(wxWindow *parent, std::function<void(int)> on_scroll = {});
	void SetScrollbar(int position, int page, int range);
	void SetThumbPosition(int position);
	/// Replace the vertical scrollbar of a window
	void Follow(wxScrollHelper *helper);
private:
	std::function<void(int)> on_scroll;
	int position = 0, page = 1, range = 1, grab = 0;
	wxRect Thumb() const;
	void Drag(int y);
	void Paint(wxDC& dc) override;
	wxSize DoGetBestSize() const override;
};

/// Vertical slider with an icon below. The largest value is at the top.
class Fader final : public Control {
public:
	Fader(wxWindow *parent, int value, int minimum, int maximum, wxBitmapBundle const& icon, wxString const& tip, std::function<void(int)> on_change);
	int GetValue() const { return value; }
	void SetValue(int new_value);
private:
	int value, minimum, maximum;
	wxBitmapBundle icon;
	std::function<void(int)> on_change;
	wxRect Track() const;
	void Drag(int y);
	void Paint(wxDC& dc) override;
	wxSize DoGetBestSize() const override;
};

/// Round border around a control without one of its own
class Field final : public wxWindow {
	wxWindow *child = nullptr;
	int padding;
public:
	Field(wxWindow *parent, int padding = 5);
	void SetChild(wxWindow *window);
};

/// Progress bar
class Progress final : public Control {
public:
	Progress(wxWindow *parent, int range);
	void SetValue(int value);
	/// Show that something happens without a known end
	void Pulse();
private:
	int value = 0, range, phase = -1;
	wxTimer timer;
	void Paint(wxDC& dc) override;
};

/// Round button which shows a colour
class ColourDot final : public Control {
public:
	ColourDot(wxWindow *parent, wxString const& mark, wxString const& tip, std::function<void()> on_click);
	void SetColour(wxColour const& colour);
private:
	wxString mark;
	wxColour colour;
	std::function<void()> on_click;
	void Paint(wxDC& dc) override;
	void Click(wxPoint) override { on_click(); }
	wxSize DoGetBestSize() const override;
};

/// Plays a short animation in a loop
class Film final : public Control {
public:
	Film(wxWindow *parent, wxSize const& size);
	/// Throw the pictures away and wait for new ones
	/// @param duration Time from the first to the last picture in seconds
	void Reset(int count, double start, double duration);
	/// Keep showing the old pictures until the first new one arrives
	void Prepare() { stale = true; }
	void SetFrame(int index, std::shared_ptr<VideoFrame> const& frame);
	void SetText(wxString const& text);
	void SetSelected(bool selected);
	void SetPlaying(bool play);
	bool IsPlaying() const { return playing; }
	std::function<void()> on_click;
	/// Time of the displayed picture
	double GetTime() const;
private:
	std::vector<wxBitmap> frames;
	int ready = 0, current = 0;
	double start = 0, duration = 1;
	bool playing = true, stale = false, selected = false;
	wxString text;
	wxTimer timer;
	void Restart();
	void Paint(wxDC& dc) override;
	void Click(wxPoint pos) override;
};
}
