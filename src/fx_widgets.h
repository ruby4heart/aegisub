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
#include <wx/timer.h>
#include <wx/window.h>

struct VideoFrame;
class wxDC;

namespace flat {
/// Filled rectangle with smooth round corners
void Round(wxDC& dc, wxRect const& rect, double radius, wxColour const& fill, wxColour const& border = wxNullColour);

/// Base class which takes care of flicker-free painting and of the mouse
class Control : public wxWindow {
protected:
	bool hovered = false, pressed = false;
	virtual void Paint(wxDC& dc) = 0;
	virtual void Click(wxPoint) { }
	virtual bool AcceptsFocus() const override { return false; }
	wxColour Background() const;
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
	Swatch(wxWindow *parent, wxString const& label, std::string colour, std::function<void(std::string)> on_change);
private:
	wxString label;
	std::string colour;
	std::function<void(std::string)> on_change;
	void Paint(wxDC& dc) override;
	void Click(wxPoint) override;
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
