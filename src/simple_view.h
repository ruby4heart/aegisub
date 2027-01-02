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
/// @file simple_view.h
/// @brief Main window for people who have never made subtitles: four steps next to a large video

#pragma once

#include "simple_model.h"

#include <libaegisub/color.h>
#include <libaegisub/fs.h>
#include <libaegisub/signal.h>

#include <memory>
#include <vector>
#include <wx/panel.h>
#include <wx/timer.h>

namespace agi { struct Context; }
namespace flat { class Button; class Card; class PlayButton; class SeekBar; class Steps; class Text; class TimeStrip; class Toast; }
class SimpleTour;
class SimpleView;
class VideoDisplay;
class wxBoxSizer;
class wxKeyEvent;

/// What is shown next to the video for one of the steps
class SimplePage : public wxPanel {
protected:
	SimpleView& view;
	SimpleModel& model;
	agi::Context *c;
	wxBoxSizer *rows;

	/// Title and explanation
	/// @return The explanation
	flat::Text *AddHead(wxString const& title, wxString const& text);
	/// Buttons for the steps before and after
	void AddFoot(wxString const& next);
public:
	flat::Button *next = nullptr;
	SimplePage(wxWindow *parent, SimpleView& view);
	virtual void Enter() { }
	virtual void Leave() { }
	/// The sentences are different now
	virtual void OnChange() { }
	/// Another sentence was chosen
	virtual void OnCurrent() { }
	/// Called often while the page is visible
	virtual void Tick() { }
	/// @return Was it a key for this page?
	virtual bool OnKey(wxKeyEvent&) { return false; }
	/// Is it a bad moment for anything which takes time?
	virtual bool IsBusy() const { return false; }
	/// Control which the tutorial wants to point to
	virtual wxWindow *Find(std::string const&) { return nullptr; }
	/// Do something which was found with the search
	virtual void Do(std::string const&) { }
	virtual void OnNext();
};

class SimpleView final : public wxPanel, private agi::signal::ConnectionScope {
	agi::Context *c;
	SimpleModel model;

	wxPanel *header, *work, *left, *start;
	flat::Steps *steps;
	flat::Button *undo, *redo, *search, *learn, *professional, *more;
	flat::Toast *toast;
	flat::PlayButton *play;
	flat::SeekBar *seek, *volume;
	flat::Text *time;
	flat::Button *hear;
	wxPanel *strip_area;
	flat::TimeStrip *strip;
	std::vector<SimplePage *> pages;
	int step = -1;

	VideoDisplay *display, *old_display;
	wxWindow *old_slider;

	wxTimer tick, settle;
	bool was_playing = false;
	std::unique_ptr<SimpleTour> tour;

	void MakeHeader();
	void MakeVideo();
	void MakeStart();
	void UpdateHeader();
	void OnModel();
	void OnTick();
	void ShowMore();
	void ShowSentenceMenu(int n, wxPoint pos);
	/// Everything which has to happen after files were opened
	void AfterOpen(bool was_empty);
	/// Adapt the subtitles to a video which was just chosen for them
	void FitToVideo();
	/// Ask whether changes should be saved
	bool MayClose();
	void CloseEverything();
	bool OpenBackground(std::string const& pattern = "", agi::Color colour = agi::Color(38, 34, 72));
	bool IsBackground() const;

public:
	SimpleView(wxWindow *parent, agi::Context *c);
	~SimpleView();

	SimpleModel& Model() { return model; }
	agi::Context *Context() { return c; }
	SimplePage *Page(int n) { return pages[n]; }
	/// -1 for the start page
	/// Make a background without a song end soon after the last sentence
	void TrimBackground();
	int Step() const { return step; }
	void Go(int new_step);

	/// Short message on top of everything
	void Say(wxString const& message, int ms = 4000);
	void PlaceToast();

	// Playback
	int Now() const;
	bool IsPlaying() const;
	void Seek(int ms);
	void Play(int from);
	void PlayRange(int from, int to);
	void PlaySentence(int n);
	/// Go to the time of a sentence
	void ShowSentence(int n);
	void TogglePlay();
	void Stop();

	/// Make the effects which are missing now
	bool Settle();
	bool Save(bool other_name);

	void OpenVideo(bool replace);
	void OpenMusic();
	void OpenSubtitles();
	void OpenLyrics();
	void ChooseBackground();
	/// Open files whose kind isn't known yet
	void Open(std::vector<agi::fs::path> const& files);
	/// Go on with something which wasn't saved when the program stopped
	void OpenUnfinished(agi::fs::path const& marker, agi::fs::path const& copy, agi::fs::path const& original);
	/// Use the text of a file for the sentences
	bool ImportLyrics(agi::fs::path const& file);
	/// Start again with a song for practice
	void OpenPractice();
	void StartTour();
	/// Is the tutorial running?
	bool IsLearning() const { return !!tour; }
	void New();
	void GoProfessional();
	void ShowManual();
	/// Go to a page and do something there
	void Do(int page, std::string const& what = "");
	/// Search for functions, effects and sentences
	void Search();
	/// Go back to an earlier state of the subtitles
	void ShowVersions();

	/// Part of the window for the tutorial
	wxWindow *Find(std::string const& name);
	wxRect StepRect(int n) const;

	bool OnKey(wxKeyEvent& evt);
};

// Pages, in this order
SimplePage *MakeWordsPage(wxWindow *parent, SimpleView& view);
SimplePage *MakeTimingPage(wxWindow *parent, SimpleView& view);
SimplePage *MakeLookPage(wxWindow *parent, SimpleView& view);
SimplePage *MakeExportPage(wxWindow *parent, SimpleView& view);
