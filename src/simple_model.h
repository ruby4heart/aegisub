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
/// @file simple_model.h
/// @brief The file as the simple view shows it: sentences, a look and an effect

#pragma once

#include "fx_recipe.h"

#include <libaegisub/signal.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <wx/string.h>

namespace agi { struct Context; }
class AssDialogue;
class AssStyle;
class wxWindow;
struct FxItem;
struct FxRow;
struct FxTitle;
struct Lyrics;
namespace hearing { struct Line; }

/// A line which is sung and maybe its translation
struct Sentence {
	AssDialogue *main = nullptr;
	AssDialogue *second = nullptr;
	int start = 0, end = 0;
	wxString text, second_text;
	/// The text of main with its tags. An effect can have split the line into
	/// several ones, and main is only the first one of them then.
	std::string whole;

	/// Does it already have its time?
	bool IsTimed() const { return end > start; }
};

/// What was chosen on the page for effects
struct SimpleEffect {
	std::string id;      ///< Item of the effect library, = and a recipe, or empty for none
	int strength = 1;    ///< 0: soft, 1: as it is, 2: strong
	int seed = 1;
	bool second = false; ///< Use it for the translation as well
	std::map<std::string, std::string> colours; ///< Original and new ones as BBGGRR

	bool operator==(SimpleEffect const&) const = default;
	std::string Write() const;
	static SimpleEffect Read(std::string const& text);
	/// What it's made of
	FxRecipe Recipe() const;
	/// Template rows with everything applied
	/// @param quick For sentences right before or after another one
	std::vector<FxRow> Rows(bool quick = false) const;
};

/// Effects are made for lines as they are at that moment. To let people change
/// everything at any time, the lines go back to how they were before every
/// change, and get their effect again afterwards.
class SimpleModel final : private agi::signal::ConnectionScope {
	agi::Context *c;
	std::vector<Sentence> sentences;
	int current = -1;
	bool busy = false;
	/// Effects from the professional view were taken away and have to come back
	bool regenerate = false;
	std::string error;
	/// The newest change, so that its effects can become a part of it
	int last_commit = -1;
	wxString last_name;
	/// Removed lines, until nobody uses them anymore
	std::vector<std::unique_ptr<AssDialogue>> removed;

	agi::signal::Signal<> AnnounceChange;
	agi::signal::Signal<> AnnounceCurrent;

	std::string GetExtra(AssDialogue const& line, std::string const& key) const;
	void SetExtra(AssDialogue& line, std::string const& key, std::string const& value);
	std::string BaseStyle(AssDialogue const& line) const;
	void Collect();
	/// The text of a line which was split for its effect
	std::string Join(std::vector<AssDialogue *> const& rows) const;
	void Remove(std::function<bool (AssDialogue const&)> const& which);
	void Plain();
	/// Make the lines of the title again if something they depend on is different
	void WriteTitle(FxTitle const& title);
	bool MakeEffects(wxWindow *parent);
	/// Throw away what doesn't fit to the file any more
	void Reset();
	void OnCommit(int type);
	void OnActiveLine();

public:
	SimpleModel(agi::Context *c);
	~SimpleModel();

	std::vector<Sentence> const& Sentences() const { return sentences; }
	/// Number of the chosen sentence or -1
	int Current() const { return current; }
	Sentence const* CurrentSentence() const { return current < 0 ? nullptr : &sentences[current]; }
	void SetCurrent(int n);
	/// Sentence which is shown at a time or -1
	int Find(int ms) const;
	bool IsBilingual() const;
	int CountUntimed() const;
	/// End of the last sentence
	int GetEnd() const;

	/// Change the file as one step for undo
	/// @param work Changes the lines of the sentences, which don't have any effects while it runs
	/// @param effects Window to ask for patience if the effects should be made again at once
	/// @param merge Commit to amend, or -1
	/// @return Commit id
	int Change(wxString const& name, std::function<void ()> const& work, wxWindow *effects = nullptr, int merge = -1);
	/// Make the effects which are missing. Call it before showing or saving the result.
	bool Settle(wxWindow *parent);
	/// What went wrong the last time effects were made
	std::string const& GetError() const { return error; }

	/// Give the sentence a time. Only inside of Change.
	void SetTime(int n, int start, int end);
	/// The sentences as something to listen for, without the translations
	std::vector<hearing::Line> ToListen() const;
	/// Give the sentence the times of its words as they were heard. Only inside of Change.
	void SetHeard(int n, hearing::Line const& line);
	/// Remove a sentence. Only inside of Change.
	void RemoveSentence(int n);
	/// How many sentences run out of the picture? Effects break them on their
	/// own, and players do it between words, but not in Chinese.
	/// @param second Look at the translations instead
	/// @param[out] stuck There is something which can't be broken
	int CountTooWide(bool second, bool& stuck) const;
	/// Break these sentences. Only inside of Change.
	void BreakTooWide(bool second);
	/// Change the texts and keep the times of everything which is still there
	/// @param texts Sentences and their translations
	/// @return Was anything different?
	bool SetTexts(std::vector<std::pair<wxString, wxString>> const& texts, bool bilingual, int *merge = nullptr);
	void Import(Lyrics const& lyrics);
	/// What other programs can understand as well
	Lyrics ToLyrics() const;

	SimpleEffect GetEffect(int n) const;
	/// @param n Sentence or -1 for all of them
	void SetEffect(int n, SimpleEffect const& effect, wxWindow *parent, int merge = -1);
	bool HasEffects() const;
	/// Was the effect made with the templates of the professional view?
	bool HasOtherEffects() const;

	/// The name of the song which is shown before the first sentence. Empty if there isn't one.
	FxTitle GetTitle() const;
	/// @return Commit id
	int SetTitle(FxTitle const& title, int merge = -1);
	/// Start and end of a title
	/// @param seconds Wanted duration, 0 for what fits
	std::pair<int, int> GetTitleTime(int seconds) const;

	/// Style of the sentences or of their translations. Null if there isn't one yet.
	AssStyle const* GetStyle(bool second) const;
	int ChangeStyle(bool second, std::function<void (AssStyle&)> const& work, wxWindow *effects, int merge = -1);
	/// Give an empty file the size of the video and a style which is easy to read
	void Prepare();
	/// Change the size and the position of all styles for a video with another shape
	/// @return Was there anything to change?
	bool Fit(int width, int height, wxWindow *parent);
	/// 1 for a video with 1080 lines, 0.5 for a half as large one and so on
	static double GetScale(int width, int height);

	/// Is there more in the file than this view can show?
	bool IsComplicated() const;

	DEFINE_SIGNAL_ADDERS(AnnounceChange, AddChangeListener)
	DEFINE_SIGNAL_ADDERS(AnnounceCurrent, AddCurrentListener)
};

/// Text without codes, line breaks are shown as \u23CE
wxString GetPlainText(AssDialogue const& line);
/// A file could have been saved while the effects of the simple mode were away.
/// In the professional mode nobody else brings them back.
void SettleEffects(agi::Context *c);
/// Extradata with the effect somebody chose for a sentence
extern const char *const simple_effect_key;

/// Font for Chinese text which is there on this computer
std::string GetNiceFont();
