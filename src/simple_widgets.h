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
/// @file simple_widgets.h
/// @brief Controls of the simple view

#pragma once

#include "fx_widgets.h"

#include <libaegisub/signal.h>

#include <functional>
#include <set>
#include <vector>
#include <wx/dialog.h>
#include <wx/frame.h>
#include <wx/region.h>

namespace agi { class AudioProvider; struct Context; }
class SimpleModel;
class wxStaticText;
class wxSizer;

namespace flat {
/// Lines of a text for a width. Breaks between words and between Chinese characters.
std::vector<wxString> WrapText(wxDC& dc, wxString const& text, int width, size_t most = 20);

/// Icon in one colour
wxBitmap Tinted(wxBitmapBundle const& icon, int size, wxColour const& colour);

/// Time as people read it, like 1:05.3
wxString ShowTime(int ms, bool tenths = true);
/// "Today", "Yesterday" or the date
wxString ShowDay(wxDateTime const& time);

/// Text which takes as many rows as it needs
class Text final : public Control {
public:
	enum Kind { NORMAL, DIM, TITLE, BIG, LABEL /* dim and never more than one line */ };
	Text(wxWindow *parent, wxString const& text, Kind kind = NORMAL);
	void SetText(wxString const& new_text);
	void SetColour(wxColour const& new_colour) { colour = new_colour; Refresh(); }
private:
	wxString text;
	Kind kind;
	wxColour colour;
	void Paint(wxDC& dc) override;
	void Fit(int width);
	wxSize DoGetBestSize() const override;
};

/// Large button with an icon, a title and an explanation
class Card final : public Control {
public:
	/// @param wide Icon next to the text instead of above it
	Card(wxWindow *parent, wxBitmapBundle const& icon, wxString const& title, wxString const& text, bool wide, std::function<void ()> on_click);
	void SetText(wxString const& new_title, wxString const& new_text);
	/// Draw it in the colour of the most important thing
	void SetStrong(bool strong) { this->strong = strong; Refresh(); }
private:
	wxBitmapBundle icon;
	wxString title, text;
	bool wide, strong = false;
	std::function<void ()> on_click;
	void Paint(wxDC& dc) override;
	void Click(wxPoint) override { on_click(); }
	wxSize DoGetBestSize() const override;
};

/// Give a window a size in pixels of a normal screen, but never more than there is space for
void SetDialogSize(wxTopLevelWindow *dialog, wxSize wanted, wxSize least);

/// Something people should know, and what they can do about it
class Notice final : public Control {
public:
	Notice(wxWindow *parent, wxBitmapBundle const& icon, wxString const& action, std::function<void ()> on_click);
	void SetText(wxString const& new_text) { SetText(new_text, action, warn); }
	/// @param warn Is it something which should be changed?
	void SetText(wxString const& new_text, wxString const& new_action, bool warn);
private:
	wxBitmapBundle icon;
	wxString text, action;
	bool warn = true;
	std::function<void ()> on_click;
	void Paint(wxDC& dc) override;
	void Click(wxPoint) override { on_click(); }
};

/// The way from the first to the last page
class Steps final : public Control {
public:
	Steps(wxWindow *parent, std::vector<wxString> labels, std::function<void (int)> on_step);
	void SetCurrent(int step) { current = step; Refresh(); }
	/// Show that there is nothing left to do on a page
	void SetDone(int step, bool is_done);
	wxRect GetRect(int step) const;
private:
	std::vector<wxString> labels;
	std::vector<bool> done;
	std::function<void (int)> on_step;
	int current = -1, hover = -1;
	int Find(wxPoint pos) const;
	void Paint(wxDC& dc) override;
	void Click(wxPoint pos) override;
	wxSize DoGetBestSize() const override;
};

/// Round button to start and stop
class PlayButton final : public Control {
public:
	PlayButton(wxWindow *parent, std::function<void ()> on_click);
	void SetPlaying(bool is_playing) { if (playing != is_playing) { playing = is_playing; Refresh(); } }
private:
	bool playing = false;
	wxBitmapBundle play, pause;
	std::function<void ()> on_click;
	void Paint(wxDC& dc) override;
	void Click(wxPoint) override { on_click(); }
	wxSize DoGetBestSize() const override;
};

/// Position in the video
class SeekBar final : public Control {
public:
	SeekBar(wxWindow *parent, std::function<void (double)> on_seek);
	void SetPosition(double new_position);
private:
	double position = 0;
	std::function<void (double)> on_seek;
	wxRect Track() const;
	void Drag(int x);
	void Paint(wxDC& dc) override;
	wxSize DoGetBestSize() const override;
};

/// All sentences below each other
class SentenceList final : public Control {
public:
	SentenceList(wxWindow *parent, SimpleModel& model);
	std::function<void (int)> on_select, on_play;
	/// Sentences which need a look
	void SetMarks(std::set<int> new_marks) { marks = std::move(new_marks); Refresh(); }
	std::set<int> const& GetMarks() const { return marks; }
	/// Number of the sentence which is sung at the moment
	void SetPlaying(int n);
	void Reload();
	/// Scroll until a sentence is visible
	void Reveal(int n);
	wxRect GetRowRect(int n) const;
private:
	SimpleModel& model;
	std::set<int> marks;
	int scroll = 0, hover = -1, playing = -1, grab = -1;
	int Row() const;
	int Range() const;
	void ScrollTo(int pos);
	wxRect Thumb() const;
	wxRect PlayRect(int n) const;
	int Find(wxPoint pos) const;
	void Paint(wxDC& dc) override;
	void Click(wxPoint pos) override;
	wxSize DoGetBestSize() const override { return FromDIP(wxSize(300, 200)); }
};

/// Places in the subtitles to look at, which can be ticked
class ReviewList final : public Control {
public:
	struct Row {
		wxString time, text;
		wxString below;      ///< Second line, may be empty
		wxString note;       ///< What is wrong, at the right
		int tick = -1;       ///< 0 or 1, or -1 for no box
		bool warn = false;   ///< People have to decide here
	};
	ReviewList(wxWindow *parent);
	std::function<void (int)> on_select, on_play, on_tick;
	/// Keeps the position in the list
	void SetRows(std::vector<Row> new_rows);
	std::vector<Row>& Rows() { return rows; }
	void SetCurrent(int n);
	int Current() const { return current; }
private:
	std::vector<Row> rows;
	int current = -1, scroll = 0, hover = -1, grab = -1;
	int Height() const;
	int Range() const;
	void ScrollTo(int pos);
	wxRect RowRect(int n) const;
	wxRect Thumb() const;
	int Find(wxPoint pos) const;
	bool OnTick(int n, wxPoint pos) const;
	void Paint(wxDC& dc) override;
	void Click(wxPoint pos) override;
	wxSize DoGetBestSize() const override { return FromDIP(wxSize(300, 200)); }
};

/// The sentences as blocks above the sound
class TimeStrip final : public Control {
public:
	TimeStrip(wxWindow *parent, agi::Context *c, SimpleModel& model);
	std::function<void (int ms)> on_seek;
	std::function<void (int n)> on_select, on_play;
	struct Move { int n, start, end; };
	std::function<void (std::vector<Move>)> on_change;
	std::function<void (int n, wxPoint pos)> on_menu;
	/// Move the line which shows the position
	/// @param follow Scroll in time while it moves. After a jump it's always made visible.
	void SetPosition(int ms, bool follow);
	/// Show a sentence which is being timed right now
	void SetPending(int start, int end, wxString const& text);
	void Reveal(int start, int end);
	void Zoom(double factor, int x = -1);
	/// Another sound was opened
	void ResetSound();
	int GetPosition() const { return position; }
	/// Where the block of a sentence is
	wxRect GetBlockRect(int n) const;
private:
	enum Part { NOTHING, BODY, LEFT, RIGHT };
	agi::Context *c;
	SimpleModel& model;
	double scale = .08; ///< Pixels (DIP) per millisecond
	double left = 0;    ///< Time at the left edge
	int position = 0;
	int pending_start = 0, pending_end = 0;
	wxString pending_text;
	std::vector<unsigned char> peaks; ///< One per 10 ms, 0 if it isn't known yet
	unsigned char loudest = 30;
	wxTimer decoding; ///< Draws again while the sound is being decoded

	int hover = -1, dragged = -1;
	Part hover_part = NOTHING, drag_part = NOTHING;
	int grab_x = 0, drag_start = 0, drag_end = 0;
	int model_start = 0, model_end = 0; ///< Before dragging
	std::vector<Move> moves;            ///< The dragged sentence and those which make room for it
	bool moved = false, seeking = false;

	int Length() const;
	double PixelsPerMs() const;
	int X(double ms) const;
	double Time(int x) const;
	void SetLeft(double ms);
	wxRect Blocks() const;
	std::pair<int, Part> Find(wxPoint pos) const;
	void Drag(wxPoint pos);
	int Peak(int n);
	void Paint(wxDC& dc) override;
	wxSize DoGetBestSize() const override { return FromDIP(wxSize(400, 116)); }
};

/// Shows the sentence whose time is wanted, and can be held down like the space bar
class HoldPad final : public Control {
public:
	enum State { IDLE, WAITING, HOLDING, FINISHED };
	HoldPad(wxWindow *parent);
	std::function<void ()> on_down, on_up;
	void Set(State new_state, wxString const& before, wxString const& now, wxString const& second, wxString const& after);
private:
	State state = IDLE;
	wxString before, now, second, after;
	void Paint(wxDC& dc) override;
	bool AcceptsFocus() const override { return true; }
	wxSize DoGetBestSize() const override { return FromDIP(wxSize(300, 196)); }
};

/// Sample of a text style
class StyleCard final : public Control {
public:
	struct Look { wxString name; std::string font; wxColour text, border, background; bool bold = true; double border_width = 3; };
	StyleCard(wxWindow *parent, Look const& look, std::function<void ()> on_click);
	void SetActive(bool is_active) { if (active != is_active) { active = is_active; Refresh(); } }
private:
	Look look;
	bool active = false;
	std::function<void ()> on_click;
	void Paint(wxDC& dc) override;
	void Click(wxPoint) override { on_click(); }
	wxSize DoGetBestSize() const override { return FromDIP(wxSize(88, 70)); }
};

/// Style of small windows without a title on top of the main one, which never get the focus
constexpr long overlay_style = wxFRAME_NO_TASKBAR | wxFRAME_FLOAT_ON_PARENT | wxFRAME_TOOL_WINDOW | wxFRAME_SHAPED | wxBORDER_NONE;

/// Region of a rectangle with round corners
wxRegion RoundRegion(wxSize size, int radius);

/// Hide a floating window without taking the focus away from the window which has it
void HideQuietly(wxTopLevelWindow *window);

/// Short message which goes away on its own. It's a window because nothing else can be on top of the video.
class Toast final : public wxFrame {
public:
	Toast(wxWindow *owner);
	void Say(wxString const& message, int ms = 4000);
	void Place();
	std::function<wxRect ()> avoid; ///< Something on the screen which shouldn't be covered
private:
	wxWindow *owner;
	wxString text;
	wxTimer timer;
	bool AcceptsFocus() const override { return false; }
};

/// A question or message
/// @param buttons The first one is the one which is usually right
/// @return Number of the button, or -1 if it was closed
int Ask(wxWindow *parent, wxBitmapBundle const& icon, wxString const& title, wxString const& text, std::vector<wxString> const& buttons);

struct Choice {
	wxBitmapBundle icon;
	wxString title, text;
};

/// A question whose answers need some words
/// @return Number of the choice, or -1 if it was closed
int Choose(wxWindow *parent, wxBitmapBundle const& icon, wxString const& title, wxString const& text, std::vector<Choice> const& choices);
}
