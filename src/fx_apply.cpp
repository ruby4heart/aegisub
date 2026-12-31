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
#include "fx_apply.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_info.h"
#include "ass_style.h"
#include "compat.h"
#include "dialog_progress.h"
#include "include/aegisub/context.h"
#include "karaoke_split.h"
#include "project.h"
#include "selection_controller.h"

#include <libaegisub/format.h>
#include <libaegisub/vfr.h>

#include <algorithm>
#include <boost/algorithm/string/case_conv.hpp>
#include <map>
#include <set>
#include <thread>
#include <wx/intl.h>

namespace {
/// Actor of the rows which were written by the studio
constexpr const char *marker = "fx studio";

std::string FirstWord(std::string const& effect) {
	size_t start = effect.find_first_not_of(' ');
	if (start == effect.npos) return "";
	return boost::to_lower_copy(effect.substr(start, effect.find(' ', start) - start));
}

bool IsRow(AssDialogue const& line) {
	if (!line.Comment) return false;
	auto word = FirstWord(line.Effect);
	return word == "template" || word == "code";
}

bool IsGenerated(AssDialogue const& line) { return line.Effect.get() == "fx"; }
bool IsKaraokeSource(AssDialogue const& line) { return line.Comment && FirstWord(line.Effect) == "karaoke"; }
bool IsUsable(AssDialogue const& line) {
	return !IsRow(line) && !IsGenerated(line) && (!line.Comment || IsKaraokeSource(line));
}

/// Run the engine with a window that allows to cancel it
FxEngine::Result RunEngine(std::string const& script, FxEngine::Options const& options, wxWindow *parent) {
	FxEngine::Result result;
	DialogProgress progress(parent, _("Generating effects"));
	progress.Run([&](agi::ProgressSink *ps) {
		ps->SetTitle(from_wx(_("Generating effects")));
		ps->SetIndeterminate();
		FxEngine engine;
		engine.is_cancelled = [=] { return ps->IsCancelled(); };
		result = engine.RunScript(script, options);
	});
	return result;
}

FxEngine::Options FileOptions(agi::Context *c) {
	FxEngine::Options options;
	c->ass->GetResolution(options.width, options.height);
	auto const& fps = c->project->Timecodes();
	if (fps.IsLoaded()) options.fps = fps.FPS();
	return options;
}

std::string RowLine(AssDialogue const& row) {
	AssDialogue copy(static_cast<AssDialogueBase const&>(row));
	copy.Comment = true;
	return copy.GetEntryData();
}

size_t AddGenerated(agi::Context *c, std::vector<std::string> const& lines) {
	for (auto const& line : lines) {
		auto diag = new AssDialogue(line);
		c->ass->Events.push_back(*diag);
	}
	return lines.size();
}
}

std::vector<AssDialogue *> GetFxLines(agi::Context *c) {
	std::vector<AssDialogue *> ret;
	for (auto line : c->selectionController->GetSortedSelection())
		if (IsUsable(*line)) ret.push_back(line);
	return ret;
}

FxScene MakeFxScene(agi::Context *c) {
	FxScene scene;
	for (auto const& info : c->ass->Info) {
		auto line = info.GetEntryData();
		if (line.compare(0, 6, "Title:") && line.compare(0, 1, ";")) scene.info.push_back(line);
	}
	for (auto const& style : c->ass->Styles) scene.styles.push_back(style.GetEntryData());
	scene.options = FileOptions(c);
	return scene;
}

std::string FxSourceLine(AssDialogue const& line, std::string const& style) {
	AssDialogue copy(static_cast<AssDialogueBase const&>(line));
	copy.Comment = false;
	copy.Effect = "";
	copy.Style = style;
	if (!HasKaraoke(copy.Text)) {
		auto syllables = SplitSyllables(copy.Text);
		copy.Text = MakeKaraoke(syllables, EvenDurations(syllables, copy.End - copy.Start, true));
	}
	return copy.GetEntryData();
}

FxApplyResult ApplyFx(agi::Context *c, std::vector<AssDialogue *> const& lines, std::vector<FxRow> const& rows, int seed, wxWindow *parent) {
	FxApplyResult ret;
	std::map<std::string, std::vector<AssDialogue *>> groups;
	std::set<AssDialogue const*> chosen(lines.begin(), lines.end());
	for (auto line : lines) groups[line->Style].push_back(line);

	auto options = FileOptions(c);
	options.seed = seed;

	struct Target {
		std::string style;     ///< Style to use the rows on
		std::string old_style;
		bool replace;          ///< Delete the effect which the style already has
		std::vector<AssDialogue *> lines;
		std::vector<std::string> generated;
	};
	std::vector<Target> targets;

	// Templates are used for all lines with their style, so the lines need a
	// style of their own if there are others
	for (auto& [name, members] : groups) {
		Target target{name, name, true, members, {}};
		bool alone = true;
		for (auto const& line : c->ass->Events) {
			if (line.Style.get() != name || chosen.count(&line)) continue;
			if (IsUsable(line) || (IsRow(line) && line.Actor.get() != marker)) alone = false;
		}
		AssStyle *style = c->ass->GetStyle(name);
		if (!style && !c->ass->Styles.empty()) style = &c->ass->Styles.front();
		if (!alone) {
			target.replace = false;
			std::string base = name;
			if (auto pos = base.rfind(" FX"); pos != base.npos && pos + 3 < base.size() && base.find_first_not_of("0123456789", pos + 3) == base.npos) base.resize(pos);
			for (int n = 1;; ++n) {
				target.style = agi::format("%s FX%d", base, n);
				bool used = c->ass->GetStyle(target.style) != nullptr;
				for (auto const& other : targets) used = used || other.style == target.style;
				if (!used) break;
			}
		}

		std::string script;
		if (style) {
			AssStyle copy(*style);
			copy.name = target.style;
			copy.UpdateData();
			(script += copy.GetEntryData()) += '\n';
		}
		for (auto const& row : rows) (script += row.ToAss(target.style)) += '\n';
		for (auto line : members) (script += FxSourceLine(*line, target.style)) += '\n';

		auto result = RunEngine(script, options, parent);
		if (!result.ok || result.cancelled) {
			ret.error = result.error;
			ret.cancelled = result.cancelled;
			return ret;
		}
		target.generated = std::move(result.lines);
		targets.push_back(std::move(target));
	}

	// Nothing can go wrong from here on, so start to change the file
	std::map<AssDialogue *, AssDialogue *> old_place;
	for (auto& target : targets) {
		if (target.style != target.old_style) {
			AssStyle *style = c->ass->GetStyle(target.old_style);
			if (!style && !c->ass->Styles.empty()) style = &c->ass->Styles.front();
			auto copy = style ? new AssStyle(*style) : new AssStyle;
			copy->name = target.style;
			copy->UpdateData();
			c->ass->Styles.push_back(*copy);
		}
		else if (target.replace) {
			c->ass->Events.remove_and_dispose_if([&](AssDialogue const& line) {
				return line.Style.get() == target.style && !chosen.count(&line) && (IsGenerated(line) || (IsRow(line) && line.Actor.get() == marker));
			}, [](AssDialogue *line) { delete line; });
		}

		auto place = c->ass->Events.iterator_to(*target.lines.front());
		auto insert = [&](FxRow const& row) {
			auto line = new AssDialogue(row.ToAss(target.style));
			line->Actor = marker;
			c->ass->Events.insert(place, *line);
		};
		FxRow seed_row;
		seed_row.code = true;
		seed_row.effect = "code once";
		seed_row.text = agi::format("fxseed = %d", seed);
		insert(seed_row);
		for (auto const& row : rows) insert(row);

		for (auto line : target.lines) {
			AssDialogue source(FxSourceLine(*line, target.style));
			line->Text = source.Text;
			line->Style = target.style;
			line->Comment = true;
			line->Effect = "karaoke";
		}
	}
	for (auto& target : targets) {
		ret.generated += AddGenerated(c, target.generated);
		ret.source_lines += target.lines.size();
	}

	Selection selection(lines.begin(), lines.end());
	c->ass->Commit(_("apply effect"), AssFile::COMMIT_STYLES | AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL);
	c->selectionController->SetSelectionAndActive(std::move(selection), lines.front());
	ret.ok = true;
	return ret;
}

FxApplyResult RegenerateFx(agi::Context *c, wxWindow *parent) {
	FxApplyResult ret;
	std::set<std::string> styles;
	std::string script;
	for (auto const& style : c->ass->Styles) (script += style.GetEntryData()) += '\n';
	for (auto const& line : c->ass->Events) {
		if (!IsRow(line)) continue;
		// "all" makes a row work for every style
		std::string effect = " " + boost::to_lower_copy(line.Effect.get()) + " ";
		styles.insert(effect.find(" all ") != effect.npos ? "*" : line.Style.get());
	}
	if (styles.empty()) {
		ret.error = from_wx(_("There are no templates in this file."));
		return ret;
	}

	bool all = styles.count("*") > 0;
	std::vector<AssDialogue *> sources;
	for (auto& line : c->ass->Events) {
		if (IsRow(line))
			(script += RowLine(line)) += '\n';
		else if (IsUsable(line) && (IsKaraokeSource(line) || all || styles.count(line.Style))) {
			AssDialogue copy(static_cast<AssDialogueBase const&>(line));
			copy.Comment = false;
			(script += copy.GetEntryData()) += '\n';
			sources.push_back(&line);
		}
	}

	auto result = RunEngine(script, FileOptions(c), parent);
	ret.error = result.error;
	ret.cancelled = result.cancelled;
	if (!result.ok || result.cancelled) return ret;

	auto active = c->selectionController->GetActiveLine();
	c->ass->Events.remove_and_dispose_if([](AssDialogue const& line) { return IsGenerated(line); }, [&](AssDialogue *line) {
		if (line == active) active = nullptr;
		delete line;
	});
	for (auto line : sources) {
		line->Comment = true;
		line->Effect = "karaoke";
	}
	ret.generated = AddGenerated(c, result.lines);
	ret.source_lines = sources.size();
	if (!active) active = sources.empty() ? &c->ass->Events.front() : sources.front();
	c->ass->Commit(_("generate effects"), AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL);
	c->selectionController->SetSelectionAndActive({active}, active);
	ret.ok = true;
	return ret;
}

size_t RemoveFx(agi::Context *c, bool templates) {
	auto active = c->selectionController->GetActiveLine();
	size_t count = 0, restored = 0;
	c->ass->Events.remove_and_dispose_if([&](AssDialogue const& line) { return IsGenerated(line) || (templates && IsRow(line)); }, [&](AssDialogue *line) {
		if (line == active) active = nullptr;
		++count;
		delete line;
	});
	for (auto& line : c->ass->Events) {
		if (!IsKaraokeSource(line)) continue;
		line.Comment = false;
		line.Effect = "";
		++restored;
	}
	if (!count && !restored) return 0;
	if (c->ass->Events.empty()) c->ass->Events.push_back(*new AssDialogue);
	if (!active) active = &c->ass->Events.front();
	c->ass->Commit(_("remove effects"), AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL);
	c->selectionController->SetSelectionAndActive({active}, active);
	return count;
}

std::vector<FxRow> GetFileRows(agi::Context *c, std::string const& style) {
	std::vector<FxRow> ret;
	for (auto const& line : c->ass->Events) {
		if (!IsRow(line)) continue;
		std::string effect = boost::to_lower_copy(line.Effect.get());
		if (line.Style.get() != style && (" " + effect + " ").find(" all ") == std::string::npos && effect.find("once") == effect.npos) continue;
		if (line.Text.get().compare(0, 6, "fxseed") == 0) continue;
		FxRow row;
		row.number = static_cast<int>(ret.size()) + 1;
		row.code = FirstWord(line.Effect) == "code";
		row.layer = line.Layer;
		row.effect = line.Effect;
		row.text = line.Text;
		ret.push_back(std::move(row));
	}
	return ret;
}
