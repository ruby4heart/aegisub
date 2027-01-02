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
#include "command.h"

#include "../ass_dialogue.h"
#include "../ass_file.h"
#include "../ass_karaoke.h"
#include "../ass_style.h"
#include "../audio_controller.h"
#include "../compat.h"
#include "../dialog_listen.h"
#include "../dialogs.h"
#include "../format.h"
#include "../frame_main.h"
#include "../fx_apply.h"
#include "../fx_images.h"
#include "../fx_meeting.h"
#include "../include/aegisub/context.h"
#include "../karaoke_auto.h"
#include "../karaoke_split.h"
#include "../libresrc/libresrc.h"
#include "../listen/listen.h"
#include "../options.h"
#include "../project.h"
#include "../selection_controller.h"
#include "../simple_widgets.h"

#include <libaegisub/ass/karaoke.h>
#include <libaegisub/audio/provider.h>

#include <algorithm>
#include <map>
#include <set>
#include <wx/msgdlg.h>
#include <wx/utils.h>

namespace {
using cmd::Command;

/// Opens a struct with the usual members
#define FX_COMMAND(cname, cmdname, menu, disp, help) \
struct cname final : public Command {                \
	CMD_NAME(cmdname)                                \
	STR_MENU(menu)                                   \
	STR_DISP(disp)                                   \
	STR_HELP(help)

FX_COMMAND(fx_library_cmd, "fx/library", "FX &Studio...", "FX Studio", "Browse, combine, adjust and use effects")
	CMD_ICON(fx_library)
	void operator()(agi::Context *c) override { ShowFxStudio(c); }
};

FX_COMMAND(fx_variants_cmd, "fx/variants", "&Variant wall...", "Variant wall", "Compare nine versions of the templates used for the selected line")
	CMD_ICON(fx_variants)
	CMD_TYPE(cmd::COMMAND_VALIDATE)
	bool Validate(const agi::Context *c) override {
		auto lines = GetFxLines(const_cast<agi::Context *>(c));
		return !lines.empty() && !GetFileRows(const_cast<agi::Context *>(c), lines[0]->Style).empty();
	}
	void operator()(agi::Context *c) override { ShowFxVariants(c); }
};

FX_COMMAND(fx_generate, "fx/generate", "&Generate effects again", "Generate effects again", "Run all templates of the file and replace the lines they made before")
	CMD_ICON(fx_apply)
	void operator()(agi::Context *c) override {
		auto result = RegenerateFx(c, c->parent);
		if (result.ok)
			c->frame->StatusTimeout(wxString::Format(_("%d lines became %d"), static_cast<int>(result.source_lines), static_cast<int>(result.generated)));
		else if (!result.cancelled)
			wxMessageBox(to_wx(result.error), _("The effects could not be generated"), wxOK | wxICON_ERROR | wxCENTER, c->parent);
	}
};

FX_COMMAND(fx_meeting_cmd, "fx/meeting", "Effects which &meet...", "Effects which meet", "Find places where the end of an effect covers the start of the next line, and decide what should give way")
	CMD_ICON(fx_meeting)
	void operator()(agi::Context *c) override { CheckFxMeetings(c, c->parent, false); }
};

struct remove_base : public Command {
	bool templates;
	remove_base(bool templates) : templates(templates) { }
	void operator()(agi::Context *c) override {
		size_t count = RemoveFx(c, templates);
		c->frame->StatusTimeout(wxString::Format(_("Deleted %d lines"), static_cast<int>(count)));
	}
};

struct fx_clear final : public remove_base {
	fx_clear() : remove_base(false) { }
	CMD_NAME("fx/clear")
	CMD_ICON(fx_clean)
	STR_MENU("&Delete generated lines")
	STR_DISP("Delete generated lines")
	STR_HELP("Delete all generated lines and show the original ones again. The templates stay.")
};

struct fx_clear_all final : public remove_base {
	fx_clear_all() : remove_base(true) { }
	CMD_NAME("fx/clear/all")
	STR_MENU("Delete generated lines and &templates")
	STR_DISP("Delete generated lines and templates")
	STR_HELP("Delete everything effects have added to the file and show the original lines again")
};

FX_COMMAND(fx_fold_cmd, "fx/fold", "&Fold generated lines", "Fold generated lines", "Show long runs of generated lines as a single row")
	CMD_ICON(fx_fold)
	CMD_TYPE(cmd::COMMAND_TOGGLE)
	bool IsActive(const agi::Context *) override { return OPT_GET("Subtitle/Grid/Fold FX")->GetBool(); }
	void operator()(agi::Context *) override { OPT_SET("Subtitle/Grid/Fold FX")->SetBool(!OPT_GET("Subtitle/Grid/Fold FX")->GetBool()); }
};

// ---------------------------------------------------------------- Karaoke

/// Text without karaoke tags
std::string WithoutKaraoke(AssDialogue const& line) {
	if (!HasKaraoke(line.Text)) return line.Text;
	std::string text;
	for (auto const& syl : ParseKaraokeSyllables(&line)) text += syl.GetText(false);
	return text;
}

/// Find the syllables of lines which already have a time. The time stays as it is.
/// @return Which ones were found
std::set<AssDialogue *> ListenForSyllables(agi::Context *c, std::vector<AssDialogue *> const& lines) {
	std::set<AssDialogue *> found;
	std::vector<AssDialogue *> timed;
	std::vector<hearing::Line> heard;
	for (auto line : lines) {
		if (line->End <= line->Start) continue;
		auto& h = heard.emplace_back();
		h.syllables = GetSyllables(*line);
		h.start = line->Start;
		h.end = line->End;
		timed.push_back(line);
	}
	if (heard.empty()) return found;
	ListenWithinTimes(c->parent, c, heard);
	for (size_t i = 0; i < timed.size(); ++i) {
		if (heard[i].times.empty()) continue;
		timed[i]->Text = MakeKaraoke(heard[i]);
		found.insert(timed[i]);
	}
	return found;
}

struct karaoke_base : public Command {
	enum Mode { SOUND, EVEN, WEIGHTED };
	Mode mode;
	karaoke_base(Mode mode) : mode(mode) { }
	CMD_TYPE(cmd::COMMAND_VALIDATE)
	bool Validate(const agi::Context *c) override { return mode != SOUND || c->project->AudioProvider(); }

	void operator()(agi::Context *c) override {
		auto lines = GetFxLines(c);
		if (lines.empty()) return;
		std::set<AssDialogue *> ready;
		if (mode == SOUND) {
			// The simple view may have found them already
			for (auto line : lines) {
				if (HasKaraoke(line->Text)) continue;
				if (auto text = GetKnownKaraoke(c, *line); !text.empty()) line->Text = text, ready.insert(line);
			}
			auto others = lines;
			std::erase_if(others, [&](AssDialogue *line) { return ready.count(line); });
			if (!others.empty() && CanListen()) ready.merge(ListenForSyllables(c, others));
		}
		wxBusyCursor busy;
		int count = static_cast<int>(ready.size());
		for (auto line : lines) {
			if (ready.count(line)) continue;
			int duration = line->End - line->Start;
			auto syllables = GetSyllables(*line);
			if (syllables.empty() || duration <= 0) continue;
			std::string text;
			if (mode == SOUND) {
				text = KaraokeBySound(*line, c->project->AudioProvider());
				if (text.empty()) continue;
			}
			else
				text = MakeKaraoke(syllables, EvenDurations(syllables, duration, mode == WEIGHTED));
			line->Text = text;
			++count;
		}
		if (!count) return;
		c->ass->Commit(_("split into syllables"), AssFile::COMMIT_DIAG_TEXT);
		c->frame->StatusTimeout(wxString::Format(_("Split %d lines into syllables. Use the karaoke mode of the audio display to adjust them."), count));
	}
};

struct fx_karaoke_auto final : public karaoke_base {
	fx_karaoke_auto() : karaoke_base(SOUND) { }
	CMD_NAME("fx/karaoke/auto")
	CMD_ICON(fx_karaoke)
	STR_MENU("Time syllables by &sound")
	STR_DISP("Time syllables by sound")
	STR_HELP("Split the selected lines into syllables and find out from the audio when each of them is sung")
};

struct fx_karaoke_even final : public karaoke_base {
	fx_karaoke_even() : karaoke_base(EVEN) { }
	CMD_NAME("fx/karaoke/even")
	STR_MENU("Time syllables &evenly")
	STR_DISP("Time syllables evenly")
	STR_HELP("Split the selected lines into syllables with the same duration")
};

struct fx_karaoke_weighted final : public karaoke_base {
	fx_karaoke_weighted() : karaoke_base(WEIGHTED) { }
	CMD_NAME("fx/karaoke/weighted")
	STR_MENU("Time syllables by &length")
	STR_DISP("Time syllables by length")
	STR_HELP("Split the selected lines into syllables, long ones get more time than short ones")
};

FX_COMMAND(fx_listen_time, "fx/listen/time", "Find the &times by listening", "Find the times by listening", "Listen to the song and find out when the selected lines are sung, or all lines with this style if only one is selected. Every syllable gets its time as well.")
	CMD_ICON(fx_listen)
	CMD_TYPE(cmd::COMMAND_VALIDATE)
	bool Validate(const agi::Context *c) override { return !!c->project->AudioProvider(); }

	void operator()(agi::Context *c) override {
		auto lines = GetFxLines(c);
		if (lines.size() < 2) {
			auto active = c->selectionController->GetActiveLine();
			if (!active) return;
			lines.clear();
			for (auto& line : c->ass->Events)
				if (IsFxLine(line) && line.Style == active->Style) lines.push_back(&line);
		}
		if (lines.empty()) return;

		// Times which somebody has set are never replaced without a question.
		// Several lines at the same time are new ones which nobody has timed yet.
		std::map<std::pair<int, int>, int> same;
		for (auto line : lines) ++same[{line->Start, line->End}];
		auto is_timed = [&](AssDialogue *line) { return line->End > line->Start && (line->Start > 0 || lines.size() == 1 || same[{line->Start, line->End}] == 1); };
		int timed = std::count_if(lines.begin(), lines.end(), is_timed), count = static_cast<int>(lines.size());
		if (timed) {
			int answer = flat::Choose(c->parent, GETBUNDLE(fx_listen, 24), _("These lines have a time already"), fmt_tl("%d of %d lines have one.", timed, count), {
				{GETBUNDLE(easy_done, 24), timed < count ? _("Keep the times and find the others") : _("Keep the times"), _("Not a single start or end is changed. Only the syllables get their times (karaoke).")},
				{GETBUNDLE(easy_rewind, 24), _("Find all times again"), _("The times as they are now are thrown away")}});
			if (answer < 0) return;
			if (answer == 0) {
				if (!PrepareListening(c->parent, c)) return;
				std::vector<hearing::Line> known(lines.size());
				for (size_t i = 0; i < lines.size(); ++i) {
					known[i].syllables = GetSyllables(*lines[i]);
					if (is_timed(lines[i])) known[i].start = lines[i]->Start, known[i].end = lines[i]->End;
				}
				ListenWithinTimes(c->parent, c, known);
				int found = 0;
				for (size_t i = 0; i < lines.size(); ++i) {
					if (known[i].times.empty()) continue;
					if (!is_timed(lines[i])) {
						lines[i]->Start = known[i].start;
						lines[i]->End = known[i].end;
						known[i].start = lines[i]->Start;
						known[i].end = lines[i]->End;
					}
					lines[i]->Text = MakeKaraoke(known[i]);
					++found;
				}
				if (!found) return c->frame->StatusTimeout(_("No words were found"));
				c->ass->Commit(_("find the syllables"), AssFile::COMMIT_DIAG_TIME | AssFile::COMMIT_DIAG_TEXT);
				if (std::any_of(lines.begin(), lines.end(), [](AssDialogue *line) { return line->Comment; })) cmd::call("fx/generate", c);
				c->frame->StatusTimeout(fmt_tl("The syllables of %d lines have their time. The lines start and end as before.", found), 15000);
				return;
			}
		}
		if (!PrepareListening(c->parent, c)) return;
		std::vector<hearing::Line> heard(lines.size());
		for (size_t i = 0; i < lines.size(); ++i) heard[i].syllables = GetSyllables(*lines[i]);
		if (!ListenForTimes(c->parent, c, heard)) return;

		std::set<AssDialogue *> own(lines.begin(), lines.end());
		std::map<std::pair<int, int>, size_t> places; ///< Lines at the same time belong together
		for (size_t i = 0; i < lines.size(); ++i)
			if (lines[i]->End > lines[i]->Start) places.emplace(std::pair<int, int>(lines[i]->Start, lines[i]->End), i);
		for (auto& line : c->ass->Events) {
			if (own.count(&line) || IsFxGenerated(line)) continue;
			auto it = places.find({line.Start, line.End});
			if (it == places.end() || heard[it->second].end <= heard[it->second].start) continue;
			line.Start = heard[it->second].start;
			line.End = heard[it->second].end;
		}
		int doubtful = 0;
		count = 0;
		for (size_t i = 0; i < lines.size(); ++i) {
			auto& h = heard[i];
			if (h.end <= h.start) continue;
			lines[i]->Start = h.start;
			lines[i]->End = h.end;
			h.start = lines[i]->Start;
			h.end = lines[i]->End;
			lines[i]->Text = MakeKaraoke(h);
			++count;
			doubtful += IsDoubtful(h);
		}
		if (count) {
			c->ass->Commit(_("find the times"), AssFile::COMMIT_DIAG_TIME | AssFile::COMMIT_DIAG_TEXT);
			// Effects which were made for the old times
			if (std::any_of(lines.begin(), lines.end(), [](AssDialogue *line) { return line->Comment; })) cmd::call("fx/generate", c);
		}
		c->frame->StatusTimeout(wxString::Format(_("%d of %d lines have their time now, %d of them should be checked"), count, static_cast<int>(lines.size()), doubtful), 15000);
	}
};

FX_COMMAND(fx_listen_write, "fx/listen/write", "&Write down what is sung", "Write down what is sung", "Listen to the song or to what somebody says and add lines with the text")
	CMD_ICON(fx_write)
	CMD_TYPE(cmd::COMMAND_VALIDATE)
	bool Validate(const agi::Context *c) override { return !!c->project->AudioProvider(); }

	void operator()(agi::Context *c) override {
		if (!PrepareListening(c->parent, c)) return;
		auto heard = ListenForText(c->parent, c);
		if (!heard) return;
		if (heard->empty()) {
			c->frame->StatusTimeout(_("No words were found"));
			return;
		}
		auto active = c->selectionController->GetActiveLine();
		Selection added;
		AssDialogue *first = nullptr;
		// The empty line of a new file is the first one
		bool fresh = active && active->Text.get().empty() && c->ass->Events.size() == 1;
		for (auto& h : *heard) {
			auto line = fresh && !first ? active : new AssDialogue;
			if (active) line->Style = active->Style;
			line->Start = h.start;
			line->End = h.end;
			h.start = line->Start;
			h.end = line->End;
			line->Text = MakeKaraoke(h);
			if (line != active) c->ass->Events.push_back(*line);
			added.insert(line);
			if (!first) first = line;
		}
		c->ass->Commit(_("write down what is sung"), AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL);
		c->selectionController->SetSelectionAndActive(std::move(added), first);
	}
};

FX_COMMAND(fx_karaoke_remove, "fx/karaoke/remove", "&Remove karaoke tags", "Remove karaoke tags", "Remove the karaoke tags of the selected lines and keep all others")
	void operator()(agi::Context *c) override {
		int count = 0;
		for (auto line : GetFxLines(c)) {
			if (!HasKaraoke(line->Text)) continue;
			line->Text = WithoutKaraoke(*line);
			++count;
		}
		if (count) c->ass->Commit(_("remove karaoke tags"), AssFile::COMMIT_DIAG_TEXT);
	}
};

// ------------------------------------------------------- Images and video

FX_COMMAND(fx_mask_cmd, "fx/mask", "Cover burned-in &subtitles...", "Cover burned-in subtitles", "Cut a clean piece out of a frame and put it over the subtitles of the video")
	CMD_ICON(fx_mask)
	CMD_TYPE(cmd::COMMAND_VALIDATE)
	bool Validate(const agi::Context *c) override { return !!c->project->VideoProvider(); }
	void operator()(agi::Context *c) override { ShowFxMaskDialog(c); }
};

FX_COMMAND(fx_images_pack, "fx/images/pack", "&Pack subtitles and images...", "Pack subtitles and images", "Put the subtitles and all images they use into one zip file to pass them on")
	void operator()(agi::Context *c) override { PackImages(c); }
};

FX_COMMAND(fx_render_cmd, "fx/render", "&Encode video...", "Encode video", "Make a video with the subtitles burned in")
	CMD_ICON(fx_render)
	CMD_TYPE(cmd::COMMAND_VALIDATE)
	bool Validate(const agi::Context *c) override { return !!c->project->VideoProvider(); }
	void operator()(agi::Context *c) override { ShowFxRenderDialog(c); }
};
}

namespace cmd {
	void init_fx() {
		reg(std::make_unique<fx_library_cmd>());
		reg(std::make_unique<fx_variants_cmd>());
		reg(std::make_unique<fx_generate>());
		reg(std::make_unique<fx_clear>());
		reg(std::make_unique<fx_clear_all>());
		reg(std::make_unique<fx_fold_cmd>());
		reg(std::make_unique<fx_meeting_cmd>());
		reg(std::make_unique<fx_listen_time>());
		reg(std::make_unique<fx_listen_write>());
		reg(std::make_unique<fx_karaoke_auto>());
		reg(std::make_unique<fx_karaoke_even>());
		reg(std::make_unique<fx_karaoke_weighted>());
		reg(std::make_unique<fx_karaoke_remove>());
		reg(std::make_unique<fx_mask_cmd>());
		reg(std::make_unique<fx_images_pack>());
		reg(std::make_unique<fx_render_cmd>());
	}
}
