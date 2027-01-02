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
#include "fx_arrange.h"
#include "fx_meeting.h"
#include "fx_title.h"
#include "include/aegisub/context.h"
#include "karaoke_split.h"
#include "project.h"
#include "selection_controller.h"
#include "song_beats.h"

#include <libaegisub/format.h>
#include <libaegisub/vfr.h>

#include <algorithm>
#include <atomic>
#include <boost/algorithm/string/case_conv.hpp>
#include <future>
#include <map>
#include <set>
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

/// Is the row used for lines of other styles as well?
bool IsShared(AssDialogue const& row) {
	auto effect = " " + boost::to_lower_copy(row.Effect.get()) + " ";
	return effect.find(" once ") != effect.npos || effect.find(" all ") != effect.npos;
}

bool IsGenerated(AssDialogue const& line) { return line.Effect.get() == "fx"; }
bool IsKaraokeSource(AssDialogue const& line) { return line.Comment && FirstWord(line.Effect) == "karaoke"; }
bool IsUsable(AssDialogue const& line) { return IsFxLine(line); }

/// Use the engine with a window that allows to cancel it
/// @return false if it was cancelled
bool WithEngine(wxWindow *parent, std::function<void (FxEngine&)> const& work) {
	std::atomic<bool> cancelled = false;
	auto job = std::async(std::launch::async, [&] {
		FxEngine engine;
		engine.is_cancelled = [&] { return cancelled.load(); };
		work(engine);
	});
	// Most effects are finished before anybody could read the window
	using namespace std::chrono_literals;
	if (job.wait_for(700ms) != std::future_status::ready) {
		DialogProgress progress(parent, _("Generating effects"));
		try {
			progress.Run([&](agi::ProgressSink *ps) {
				ps->SetTitle(from_wx(_("Generating effects")));
				ps->SetIndeterminate();
				while (job.wait_for(30ms) != std::future_status::ready)
					if (ps->IsCancelled()) cancelled = true;
			});
		}
		catch (agi::UserCancelException const&) { cancelled = true; }
	}
	job.get();
	return !cancelled;
}

FxEngine::Options FileOptions(agi::Context *c) {
	FxEngine::Options options;
	c->ass->GetResolution(options.width, options.height);
	options.wrap = c->ass->GetScriptInfoAsInt("WrapStyle") != 2;
	auto const& fps = c->project->Timecodes();
	if (fps.IsLoaded()) options.fps = fps.FPS();
	return options;
}

std::string RowLine(AssDialogue const& row) {
	AssDialogue copy(static_cast<AssDialogueBase const&>(row));
	copy.Comment = true;
	return copy.GetEntryData();
}

/// The line with its role for FxEngine::Arrange
std::string RoleLine(AssDialogue const& line, const char *role) {
	AssDialogue copy(static_cast<AssDialogueBase const&>(line));
	copy.Comment = false;
	copy.Effect = role;
	copy.ExtradataIds = std::vector<uint32_t>();
	return copy.GetEntryData();
}

void SetMargins(AssDialogue& line, FxEngine::Place const& place) {
	line.Margin = {place.margin[0], place.margin[1], place.margin[2]};
}

/// Name for a copy of a style, like "Default FX2"
std::string CopyName(std::string base, std::function<bool (std::string const&)> const& used) {
	base = FxBaseStyle(base);
	for (int n = 1;; ++n) {
		auto name = agi::format("%s FX%d", base, n);
		if (!used(name)) return name;
	}
}

size_t AddGenerated(agi::Context *c, std::vector<std::string> const& lines) {
	for (auto const& line : lines) {
		auto diag = new AssDialogue(line);
		c->ass->Events.push_back(*diag);
	}
	return lines.size();
}
}

bool IsFxLine(AssDialogue const& line) {
	return !IsRow(line) && !IsGenerated(line) && line.Actor.get() != "fx mask" && line.Actor.get() != fx_title_actor && (!line.Comment || IsKaraokeSource(line));
}

bool IsFxGenerated(AssDialogue const& line) { return IsGenerated(line); }
bool IsFxTemplate(AssDialogue const& line) { return IsRow(line); }
bool IsStudioTemplate(AssDialogue const& line) { return IsRow(line) && line.Actor.get() == marker; }

std::string FxBaseStyle(std::string const& name) {
	auto pos = name.rfind(" FX");
	return pos != name.npos && pos && pos + 3 < name.size() && name.find_first_not_of("0123456789", pos + 3) == name.npos ? name.substr(0, pos) : name;
}

std::vector<AssDialogue *> GetFxLines(agi::Context *c) {
	std::vector<AssDialogue *> ret;
	for (auto line : c->selectionController->GetSortedSelection())
		if (IsUsable(*line)) ret.push_back(line);
	return ret;
}

std::vector<std::string> GetFxEvents(agi::Context *c, std::vector<AssDialogue *> const& lines, std::vector<AssDialogue *> *all) {
	std::set<AssDialogue const*> chosen(lines.begin(), lines.end());
	std::vector<std::string> ret;
	for (auto& line : c->ass->Events) {
		if (!IsUsable(line)) continue;
		ret.push_back(RoleLine(line, chosen.count(&line) ? "effect" : line.Comment ? "fixed" : "plain"));
		if (all) all->push_back(&line);
	}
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
	copy.ExtradataIds = std::vector<uint32_t>();
	if (!HasKaraoke(copy.Text)) {
		auto syllables = SplitSyllables(copy.Text);
		copy.Text = MakeKaraoke(syllables, EvenDurations(syllables, copy.End - copy.Start, true));
	}
	return copy.GetEntryData();
}

FxApplyResult ApplyFx(agi::Context *c, std::vector<AssDialogue *> const& lines, std::vector<FxRow> const& given, int seed, wxWindow *parent, bool commit) {
	FxApplyResult ret;
	// Effects which follow the music need to know it
	auto rows = given;
	if (!song::FillBeats(c, rows, parent)) {
		ret.cancelled = true;
		return ret;
	}
	std::set<AssDialogue const*> chosen(lines.begin(), lines.end());

	auto options = FileOptions(c);
	options.seed = seed;

	struct Target {
		std::string style;      ///< Style to use the rows on
		std::string definition; ///< Style line
		bool replace;           ///< Delete the effect which the style already has
		std::vector<FxPart> parts;
		std::vector<std::string> generated;
		std::vector<FxReach> reach; ///< Of every part
	};
	std::vector<Target> targets;

	std::vector<std::string> styles;
	for (auto const& style : c->ass->Styles) styles.push_back(style.GetEntryData());
	if (styles.empty()) styles.push_back(AssStyle().GetEntryData());
	std::vector<AssDialogue *> all;
	auto events = GetFxEvents(c, lines, &all);

	// Templates are used for all lines with their style, so the lines need a
	// style of their own if there are others
	auto prepare = [&](Target& target) {
		auto const& part = target.parts.front();
		target.style = part.style;
		target.replace = part.look.empty();
		for (auto const& line : c->ass->Events) {
			if (line.Style.get() != part.style || chosen.count(&line)) continue;
			if (IsUsable(line) || (IsRow(line) && line.Actor.get() != marker)) target.replace = false;
		}
		target.definition = part.look;
		if (target.definition.empty()) {
			auto style = c->ass->GetStyle(part.style);
			target.definition = style ? style->GetEntryData() : styles.front();
		}
		if (!target.replace) {
			target.style = CopyName(part.style, [&](std::string const& name) {
				return c->ass->GetStyle(name) || std::any_of(targets.begin(), targets.end(), [&](Target const& t) { return &t != &target && t.style == name; });
			});
		}
		target.definition = RenameStyle(target.definition, target.style);
	};

	FxArrangement arrangement;
	bool finished = WithEngine(parent, [&](FxEngine& engine) {
		// The lines stay where they are now, even if another one is shown at
		// the same time
		arrangement = ArrangeFx(engine, styles, events, options);
		for (auto& part : arrangement.parts) {
			auto it = std::find_if(targets.begin(), targets.end(), [&](Target const& t) { return t.parts.front().SameStyle(part); });
			if (it == targets.end()) it = targets.insert(it, Target{});
			it->parts.push_back(part);
		}
		for (auto& target : targets) prepare(target);
		for (auto& target : targets) {
			for (auto& part : target.parts) part.event = FxSourceLine(AssDialogue(part.event), target.style);
			std::vector<std::string> source;
			for (auto const& row : rows) source.push_back(row.ToAss(target.style));
			for (auto const& part : target.parts) source.push_back(part.event);
			auto result = engine.RunScript(JoinScript({target.definition}, source), options);
			if (!result.ok || result.cancelled) {
				ret.error = result.error;
				ret.cancelled = result.cancelled;
				return;
			}
			std::vector<AssDialogue> members;
			for (auto const& part : target.parts) members.emplace_back(part.event);
			target.reach = MeasureFxReach(members, result.lines, result.from);
			target.generated = std::move(result.lines);
		}
		ret.ok = !targets.empty();
	});
	if (!finished) ret.ok = false, ret.cancelled = true;
	if (!ret.ok) return ret;

	// Nothing can go wrong from here on, so start to change the file
	for (auto const& place : arrangement.plain) SetMargins(*all[place.line], place);

	// Lines with several rows need more than one line from now on
	std::vector<AssDialogue *> sources;
	std::map<size_t, AssDialogue *> last;
	for (auto const& part : arrangement.parts) {
		auto line = all[part.line];
		if (auto it = last.find(part.line); it != last.end()) {
			auto copy = new AssDialogue(*line);
			c->ass->Events.insert(std::next(c->ass->Events.iterator_to(*it->second)), *copy);
			line = copy;
			chosen.insert(line);
		}
		last[part.line] = line;
		sources.push_back(line);
	}

	for (auto& target : targets) {
		if (!target.replace) c->ass->Styles.push_back(*new AssStyle(target.definition));
		else if (auto style = c->ass->GetStyle(target.style); !style)
			c->ass->Styles.push_back(*new AssStyle(target.definition));
		else {
			c->ass->Events.remove_and_dispose_if([&](AssDialogue const& line) {
				return line.Style.get() == target.style && !chosen.count(&line) && (IsGenerated(line) || (IsRow(line) && line.Actor.get() == marker));
			}, [](AssDialogue *line) { delete line; });
		}

		std::vector<AssDialogue *> members;
		for (size_t i = 0; i < sources.size(); ++i)
			if (target.parts.front().SameStyle(arrangement.parts[i])) members.push_back(sources[i]);

		auto place = c->ass->Events.iterator_to(*members.front());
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

		for (size_t i = 0; i < members.size(); ++i) {
			AssDialogue source(target.parts[i].event);
			members[i]->Text = source.Text;
			members[i]->Margin = source.Margin;
			members[i]->Style = target.style;
			members[i]->Comment = true;
			members[i]->Effect = "karaoke";
			SetFxReach(c, *members[i], target.reach[i]);
		}
	}
	for (auto& target : targets) {
		ret.generated += AddGenerated(c, target.generated);
		ret.source_lines += target.parts.size();
	}

	if (!commit) return ret;
	auto active = sources.front();
	Selection selection(sources.begin(), sources.end());
	c->ass->Commit(_("apply effect"), AssFile::COMMIT_STYLES | AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL);
	c->selectionController->SetSelectionAndActive(std::move(selection), active);
	return ret;
}

FxApplyResult RegenerateFx(agi::Context *c, wxWindow *parent, bool commit) {
	FxApplyResult ret;
	std::vector<std::string> styles;
	for (auto const& style : c->ass->Styles) styles.push_back(style.GetEntryData());

	bool any = false;
	std::set<std::string> own;
	for (auto const& line : c->ass->Events) {
		any = any || IsRow(line);
		if (IsRow(line) && line.Actor.get() == marker) own.insert(line.Style);
	}
	if (!any) {
		ret.error = from_wx(_("There are no templates in this file."));
		return ret;
	}

	// Lines with an effect from the studio may not cover each other. Other
	// templates may have been written for the margins as they are.
	std::vector<AssDialogue *> mine, lines;
	for (auto& line : c->ass->Events)
		if (IsUsable(line) && own.count(line.Style) && (IsKaraokeSource(line) || HasKaraoke(line.Text))) mine.push_back(&line);
	auto events = GetFxEvents(c, mine, &lines);

	// Rows of a line which look different from its style need one of their own,
	// with the same templates
	struct StyleCopy {
		std::string from;       ///< Style of the line, which has the templates
		std::string base, look; ///< See FxEngine::Place
		std::string name;
		std::string definition;
	};
	std::vector<StyleCopy> copies;
	// Hand-written rows for all styles don't need a copy
	auto has_row = [](std::string const& style, AssDialogue const& row) {
		return row.Style.get() == style && (row.Actor.get() == marker || !IsShared(row));
	};

	// Effects from the studio don't know of each other, and may use the same
	// names for different things. So every style with one gets its own run.
	struct Run {
		std::string style; ///< Empty for all styles without an effect from the studio
		std::vector<std::string> script;
		std::vector<size_t> parts; ///< Numbers of its lines
		FxEngine::Result result;
		std::vector<FxReach> reach;
	};
	std::vector<Run> runs;
	auto find_style = [&](FxEngine::Place const& place) {
		auto const& from = lines[place.line]->Style.get();
		if (place.look.empty() && place.style == from) return from;
		for (auto const& copy : copies)
			if (copy.from == from && copy.base == place.style && copy.look == place.look) return copy.name;
		StyleCopy copy{from, place.style, place.look, "", place.look};
		copy.name = CopyName(place.style, [&](std::string const& name) {
			return c->ass->GetStyle(name) || std::any_of(copies.begin(), copies.end(), [&](StyleCopy const& other) { return other.name == name; });
		});
		if (copy.definition.empty())
			if (auto style = c->ass->GetStyle(place.style)) copy.definition = style->GetEntryData();
		copy.definition = RenameStyle(copy.definition, copy.name);
		styles.push_back(copy.definition);
		copies.push_back(copy);
		return copy.name;
	};

	std::vector<FxEngine::Place> places;
	std::vector<size_t> numbers; ///< Line which every part comes from
	bool finished = WithEngine(parent, [&](FxEngine& engine) {
		auto options = FileOptions(c);
		places = engine.Arrange(JoinScript(styles, events), options);
		for (auto& place : places) place.style = find_style(place);

		std::vector<AssDialogue> parts;
		auto place = places.begin();
		for (size_t n = 0; n < lines.size(); ++n) {
			AssDialogue part(static_cast<AssDialogueBase const&>(*lines[n]));
			part.Comment = false;
			part.ExtradataIds = std::vector<uint32_t>();
			auto add = [&] {
				std::string style = part.Style;
				if (!own.count(style) && std::none_of(copies.begin(), copies.end(), [&](StyleCopy const& copy) { return copy.name == style; })) style.clear();
				auto run = std::find_if(runs.begin(), runs.end(), [&](Run const& r) { return r.style == style; });
				if (run == runs.end()) run = runs.insert(run, Run{style});
				run->parts.push_back(numbers.size());
				numbers.push_back(n);
				parts.push_back(part);
			};
			if (place == places.end() || place->line != n) add();
			for (; place != places.end() && place->line == n; ++place) {
				SetMargins(part, *place);
				part.Text = place->text;
				part.Style = place->style;
				add();
			}
		}

		for (auto& run : runs) {
			auto copy = std::find_if(copies.begin(), copies.end(), [&](StyleCopy const& it) { return it.name == run.style; });
			for (auto const& line : c->ass->Events) {
				if (!IsRow(line)) continue;
				bool studio = line.Actor.get() == marker;
				if (copy != copies.end() && has_row(copy->from, line)) {
					AssDialogue row(static_cast<AssDialogueBase const&>(line));
					row.Style = copy->name;
					run.script.push_back(RowLine(row));
				}
				else if (run.style.empty() ? !studio || FirstWord(line.Effect) == "code" && IsShared(line) : line.Style.get() == run.style || (!studio && IsShared(line)))
					run.script.push_back(RowLine(line));
			}
			for (size_t n : run.parts) run.script.push_back(parts[n].GetEntryData());
			run.result = engine.RunScript(JoinScript(styles, run.script), options);
			if (!run.result.ok || run.result.cancelled) {
				ret.error = run.result.error;
				ret.cancelled = run.result.cancelled;
				return;
			}
			std::vector<AssDialogue> members;
			for (size_t n : run.parts) members.push_back(parts[n]);
			run.reach = MeasureFxReach(members, run.result.lines, run.result.from);
		}
		ret.ok = true;
	});
	if (!finished) ret.ok = false, ret.cancelled = true;
	if (!ret.ok) return ret;

	auto active = c->selectionController->GetActiveLine();
	c->ass->Events.remove_and_dispose_if([](AssDialogue const& line) { return IsGenerated(line); }, [&](AssDialogue *line) {
		if (line == active) active = nullptr;
		delete line;
	});

	for (auto const& copy : copies) {
		c->ass->Styles.push_back(*new AssStyle(copy.definition));
		std::vector<AssDialogue *> rows;
		for (auto& line : c->ass->Events)
			if (IsRow(line) && has_row(copy.from, line)) rows.push_back(&line);
		if (rows.empty()) continue;
		auto after = std::next(c->ass->Events.iterator_to(*rows.back()));
		for (auto row : rows) {
			auto line = new AssDialogue(*row);
			line->Style = copy.name;
			c->ass->Events.insert(after, *line);
		}
	}
	for (auto const& copy : copies) {
		// All of its lines have moved to other styles
		if (std::any_of(runs.begin(), runs.end(), [&](Run const& run) { return run.style == copy.from; })) continue;
		c->ass->Events.remove_and_dispose_if([&](AssDialogue const& line) {
			return IsRow(line) && line.Actor.get() == marker && line.Style.get() == copy.from;
		}, [&](AssDialogue *line) {
			if (line == active) active = nullptr;
			delete line;
		});
	}

	// The events of the script in the file
	std::vector<AssDialogue *> parts;
	auto place = places.begin();
	for (size_t i = 0; i < numbers.size(); ++i) {
		auto line = lines[numbers[i]];
		if (i && numbers[i - 1] == numbers[i]) {
			auto copy = new AssDialogue(*line);
			c->ass->Events.insert(std::next(c->ass->Events.iterator_to(*parts.back())), *copy);
			line = copy;
		}
		if (place != places.end() && place->line == numbers[i]) {
			SetMargins(*line, *place);
			line->Text = place->text;
			line->Style = place->style;
			++place;
		}
		parts.push_back(line);
	}
	// Lines without a template stay normal subtitles
	std::vector<AssDialogue *> sources;
	for (auto const& run : runs) {
		for (size_t n : run.result.used) {
			if (n >= run.parts.size()) continue;
			auto line = parts[run.parts[n]];
			line->Comment = true;
			line->Effect = "karaoke";
			SetFxReach(c, *line, run.reach[n]);
			sources.push_back(line);
		}
		ret.generated += AddGenerated(c, run.result.lines);
	}
	ret.source_lines = sources.size();
	if (!commit) return ret;
	if (!active) active = sources.empty() ? &c->ass->Events.front() : sources.front();
	c->ass->Commit(_("generate effects"), (copies.empty() ? 0 : AssFile::COMMIT_STYLES) | AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL);
	c->selectionController->SetSelectionAndActive({active}, active);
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

std::vector<FxRow> GetFileRows(agi::Context *c, std::string const& style, bool only_own) {
	std::vector<FxRow> ret;
	for (auto const& line : c->ass->Events) {
		if (!IsRow(line)) continue;
		std::string effect = boost::to_lower_copy(line.Effect.get());
		if (line.Style.get() != style && only_own) continue;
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
