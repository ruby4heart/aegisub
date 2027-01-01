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
/// @file simple_tour.h
/// @brief Tutorial in which people make their first subtitles themselves

#pragma once

#include <functional>
#include <vector>
#include <wx/string.h>
#include <wx/timer.h>

class SimpleView;
class wxFrame;
class wxRect;
class wxWindow;

class SimpleTour {
	struct Step {
		std::string target;             ///< Name for SimpleView::Find
		wxString title, text;
		wxString button;                ///< Empty if something has to be done to go on
		std::function<bool ()> done;    ///< Has it been done?
		std::function<void ()> enter, help;
		wxString help_label;            ///< For those who don't want to do everything themselves
		int page = 0;                   ///< Step of the work it belongs to
	};
	class Bubble;
	class Ring;

	SimpleView& view;
	std::function<void ()> on_end;
	std::vector<Step> steps;
	int current = -1, wait = 0;
	Bubble *bubble;
	Ring *ring;
	wxTimer timer;

	void MakeSteps();
	void Go(int n);
	void Place();
	void OnTimer();
	/// Times of the song for practice
	void TimeTheRest();

public:
	SimpleTour(SimpleView& view, std::function<void ()> on_end);
	~SimpleTour();
	/// Where the text is on the screen, empty if it is hidden
	wxRect BubbleRect() const;
	bool AtEnd() const { return current + 1 == static_cast<int>(steps.size()); }
};
