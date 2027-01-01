// Copyright (c) 2013, Thomas Goyne <plorkyeran@aegisub.org>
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
//
// Aegisub Project http://www.aegisub.org/

#include "subs_controller.h"

#include "ass_attachment.h"
#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_info.h"
#include "ass_style.h"
#include "compat.h"
#include "command/command.h"
#include "format.h"
#include "frame_main.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "include/aegisub/subtitles_provider.h"
#include "options.h"
#include "project.h"
#include "selection_controller.h"
#include "simple_widgets.h"
#include "subtitle_format.h"
#include "text_selection_controller.h"

#include <libaegisub/charset.h>
#include <libaegisub/dispatch.h>
#include <libaegisub/format_path.h>
#include <libaegisub/fs.h>
#include <libaegisub/path.h>
#include <libaegisub/util.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <wx/msgdlg.h>
#include <wx/process.h>
#include <wx/utils.h>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {
	void autosave_timer_changed(wxTimer *timer) {
		int freq = OPT_GET("App/Auto/Save Every Seconds")->GetInt();
		if (freq > 0 && OPT_GET("App/Auto/Save")->GetBool())
			timer->Start(freq * 1000);
		else
			timer->Stop();
	}
}

/// Remember which copy has changes that aren't saved
static void WriteMarker(agi::fs::path const& marker, agi::fs::path const& copy, agi::fs::path const& original) {
	try {
		agi::fs::CreateDirectory(marker.parent_path());
		std::ofstream(marker, std::ios::binary) << copy.string() << "\n" << original.string() << "\n";
	}
	catch (...) { }
}

struct SubsController::UndoInfo {
	wxString undo_description;
	int commit_id;

	std::vector<std::pair<std::string, std::string>> script_info;
	std::vector<AssStyle> styles;
	std::vector<AssDialogueBase> events;
	std::vector<AssAttachment> attachments;
	std::vector<ExtradataEntry> extradata;

	mutable std::vector<int> selection;
	int active_line_id = 0;
	int pos = 0, sel_start = 0, sel_end = 0;

	UndoInfo(const agi::Context *c, wxString const& d, int commit_id)
	: undo_description(d)
	, commit_id(commit_id)
	, attachments(c->ass->Attachments)
	, extradata(c->ass->Extradata)
	{
		script_info.reserve(c->ass->Info.size());
		for (auto const& info : c->ass->Info)
			script_info.emplace_back(info.Key(), info.Value());

		styles.reserve(c->ass->Styles.size());
		styles.assign(c->ass->Styles.begin(), c->ass->Styles.end());

		events.reserve(c->ass->Events.size());
		events.assign(c->ass->Events.begin(), c->ass->Events.end());

		UpdateActiveLine(c);
		UpdateSelection(c);
		UpdateTextSelection(c);
	}

	void Apply(agi::Context *c) const {
		// Keep old dialogue lines alive until after the commit is complete
		// since a bunch of stuff holds references to them
		AssFile old;
		old.Events.swap(c->ass->Events);
		c->ass->Info.clear();
		c->ass->Attachments.clear();
		c->ass->Styles.clear();
		c->ass->Extradata.clear();

		sort(begin(selection), end(selection));

		AssDialogue *active_line = nullptr;
		Selection new_sel;

		for (auto const& info : script_info)
			c->ass->Info.push_back(*new AssInfo(info.first, info.second));
		for (auto const& style : styles)
			c->ass->Styles.push_back(*new AssStyle(style));
		c->ass->Attachments = attachments;
		for (auto const& event : events) {
			auto copy = new AssDialogue(event);
			c->ass->Events.push_back(*copy);
			if (copy->Id == active_line_id)
				active_line = copy;
			if (binary_search(begin(selection), end(selection), copy->Id))
				new_sel.insert(copy);
		}
		c->ass->Extradata = extradata;

		c->ass->Commit("", AssFile::COMMIT_NEW);
		c->selectionController->SetSelectionAndActive(std::move(new_sel), active_line);

		c->textSelectionController->SetInsertionPoint(pos);
		c->textSelectionController->SetSelection(sel_start, sel_end);
	}

	void UpdateActiveLine(const agi::Context *c) {
		auto line = c->selectionController->GetActiveLine();
		if (line)
			active_line_id = line->Id;
	}

	void UpdateSelection(const agi::Context *c) {
		auto const& sel = c->selectionController->GetSelectedSet();
		selection.clear();
		selection.reserve(sel.size());
		for (const auto diag : sel)
			selection.push_back(diag->Id);
	}

	void UpdateTextSelection(const agi::Context *c) {
		pos = c->textSelectionController->GetInsertionPoint();
		sel_start = c->textSelectionController->GetSelectionStart();
		sel_end = c->textSelectionController->GetSelectionEnd();
	}
};

/// The time at which a process was started, 0 if there is no such process.
/// Numbers of processes are used again and again, but not at the same time.
static long long StartOf(int process) {
#ifdef _WIN32
	FILETIME start, end, kernel, user;
	DWORD code = 0;
	long long ret = 0;
	if (auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process)) {
		if (GetExitCodeProcess(handle, &code) && code == STILL_ACTIVE && GetProcessTimes(handle, &start, &end, &kernel, &user))
			ret = static_cast<long long>(start.dwHighDateTime) << 32 | start.dwLowDateTime;
		CloseHandle(handle);
	}
	return ret;
#else
	return wxProcess::Exists(process);
#endif
}

SubsController::SubsController(agi::Context *context)
: context(context)
, undo_connection(context->ass->AddUndoManager(&SubsController::OnCommit, this))
, text_selection_connection(context->textSelectionController->AddSelectionListener(&SubsController::OnTextSelectionChanged, this))
, autosave_queue(agi::dispatch::Create())
{
	autosave_timer_changed(&autosave_timer);
	BindConnection(OPT_SUB("App/Auto/Save", [this] { autosave_timer_changed(&autosave_timer); }));
	BindConnection(OPT_SUB("App/Auto/Save Every Seconds", [this] { autosave_timer_changed(&autosave_timer); }));
	autosave_timer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { AutoSave(); });
	static int windows = 0;
	marker = config::path->Decode("?state/unfinished") / agi::format("%d-%d-%d.txt", static_cast<int>(wxGetProcessId()), StartOf(wxGetProcessId()), ++windows);
}

SubsController::~SubsController() {
	// Makes sure that there are no autosaves in progress
	RemoveMarker();
}

void SubsController::SetSelectionController(SelectionController *selection_controller) {
	active_line_connection = selection_controller->AddActiveLineListener(&SubsController::OnActiveLineChanged, this);
	selection_connection = selection_controller->AddSelectionListener(&SubsController::OnSelectionChanged, this);
}

ProjectProperties SubsController::Load(agi::fs::path const& filename, const char *charset) {
	AssFile temp;

	SubtitleFormat::GetReader(filename, charset)->ReadFile(&temp, filename, context->project->Timecodes(), charset);

	context->ass->swap(temp);
	auto props = context->ass->Properties;

	SetFileName(filename);

	// Push the initial state of the file onto the undo stack
	undo_stack.clear();
	redo_stack.clear();
	autosaved_commit_id = saved_commit_id = commit_id + 1;
	context->ass->Commit("", AssFile::COMMIT_NEW);
	versions.clear();
	RemoveMarker();

	// Save backup of file
	if (CanSave() && OPT_GET("App/Auto/Backup")->GetBool()) {
		auto path_str = OPT_GET("Path/Auto/Backup")->GetString();
		agi::fs::path path;
		if (path_str.empty())
			path = filename.parent_path();
		else
			path = context->path->Decode(path_str);
		agi::fs::CreateDirectory(path);
		agi::fs::Copy(filename, path/(filename.stem().string() + ".ORIGINAL" + filename.extension().string()));
	}

	FileOpen(filename);
	return props;
}

void SubsController::Save(agi::fs::path const& filename, const char *encoding) {
	const SubtitleFormat *writer = SubtitleFormat::GetWriter(filename);
	if (!writer)
		throw agi::InvalidInputException("Unknown file type.");

	int old_autosaved_commit_id = autosaved_commit_id, old_saved_commit_id = saved_commit_id;
	try {
		autosaved_commit_id = saved_commit_id = commit_id;

		// Have to set this now for the sake of things that want to save paths
		// relative to the script in the header
		this->filename = filename;
		context->project->SetSubtitlesFilename(filename);

		context->ass->CleanExtradata();
		writer->WriteFile(context->ass.get(), filename, 0, encoding);
		RemoveMarker();
		FileSave();
	}
	catch (...) {
		autosaved_commit_id = old_autosaved_commit_id;
		saved_commit_id = old_saved_commit_id;
		throw;
	}

	SetFileName(filename);
}

void SubsController::Close() {
	undo_stack.clear();
	redo_stack.clear();
	autosaved_commit_id = saved_commit_id = commit_id + 1;
	versions.clear();
	RemoveMarker();
	filename.clear();
	AssFile blank;
	blank.swap(*context->ass);
	context->ass->LoadDefault(true, OPT_GET("Subtitle Format/ASS/Default Style Catalog")->GetString());
	context->ass->Commit("", AssFile::COMMIT_NEW);
	FileOpen(filename);
}

int SubsController::TryToClose(bool allow_cancel) const {
	if (!IsModified())
		return wxYES;

	std::vector<wxString> buttons{_("Save"), _("Don't save")};
	if (allow_cancel) buttons.push_back(_("Cancel"));
	int answer;
	do {
		answer = flat::Ask(context->parent, GETBUNDLE(save_toolbutton, 24), fmt_tl("Save \"%s\"?", Filename()), _("Otherwise the last changes will be lost."), buttons);
	} while (answer < 0 && !allow_cancel);
	int result = answer == 0 ? wxYES : answer == 1 ? wxNO : wxCANCEL;
	if (result == wxYES) {
		cmd::call("subtitle/save", context);
		// If it fails saving, return cancel anyway
		return IsModified() ? wxCANCEL : wxYES;
	}
	return result;
}

void SubsController::AutoSave() {
	if (commit_id == autosaved_commit_id)
		return;

	auto directory = context->path->Decode(OPT_GET("Path/Auto/Save")->GetString());
	if (directory.empty())
		directory = filename.parent_path();

	auto path = directory / agi::format("%s.%s.AUTOSAVE.ass", VersionName(), agi::util::strftime("%Y-%m-%d-%H-%M-%S"));
	if (std::find(versions.begin(), versions.end(), path) == versions.end()) versions.push_back(path);

	autosaved_commit_id = commit_id;
	auto frame = context->frame;
	auto subs_copy = new AssFile(*context->ass);
	context->project->KeepPaths(subs_copy->Properties);
	autosave_queue->Async([subs_copy, path, frame, marker = marker, original = filename] {
		wxString msg;
		std::unique_ptr<AssFile> subs(subs_copy);

		try {
			agi::fs::CreateDirectory(path.parent_path());
			SubtitleFormat::GetWriter(path)->WriteFile(subs.get(), path, 0);
			msg = fmt_tl("File backup saved as \"%s\".", path);
			WriteMarker(marker, path, original);
		}
		catch (const agi::Exception& err) {
			msg = _("Exception when attempting to autosave file: ") + to_wx(err.GetMessage());
		}
		catch (...) {
			msg = _("Unhandled exception when attempting to autosave file.");
		}

		agi::dispatch::Main().Async([frame, msg] {
			frame->StatusTimeout(msg);
		});
	});
}

std::string SubsController::VersionName() const {
	if (!filename.empty()) return filename.filename().string();
	// What people would call it
	auto name = [](agi::fs::path const& file) { return file.string().compare(0, 1, "?") == 0 ? "" : file.stem().string(); };
	auto project = context->project.get();
	auto ret = project ? name(project->VideoName()) : "";
	if (ret.empty() && project) ret = name(project->AudioName());
	return ret.empty() ? from_wx(_("Untitled")) : ret + " - " + from_wx(_("Untitled"));
}

std::vector<SubsController::Version> SubsController::GetVersions() const {
	std::vector<Version> ret;
	auto add = [&](Version::Kind kind, agi::fs::path const& path) {
		if (!agi::fs::FileExists(path)) return;
		if (std::none_of(ret.begin(), ret.end(), [&](Version const& v) { return v.path == path; })) ret.push_back({kind, path});
	};
	autosave_queue->Sync([] { });
	auto directory = context->path->Decode(OPT_GET("Path/Auto/Save")->GetString());
	if (directory.empty()) directory = filename.parent_path();
	for (auto const& path : versions) add(Version::AUTOMATIC, path);
	auto name = VersionName() + ".";
	std::error_code error;
	for (auto const& entry : std::filesystem::directory_iterator(directory, error)) {
		auto file = agi::fs::path(entry.path()).filename().string();
		if (file.size() > name.size() + 13 && file.compare(0, name.size(), name) == 0 && file.compare(file.size() - 13, 13, ".AUTOSAVE.ass") == 0 && file.size() == name.size() + 19 + 13)
			add(Version::AUTOMATIC, agi::fs::path(entry.path()));
	}
	if (!filename.empty()) {
		auto backup = context->path->Decode(OPT_GET("Path/Auto/Backup")->GetString());
		if (backup.empty()) backup = filename.parent_path();
		add(Version::OPENED, backup / (filename.stem().string() + ".ORIGINAL" + filename.extension().string()));
		if (IsModified()) add(Version::SAVED, filename);
	}
	return ret;
}

void SubsController::Restore(agi::fs::path const& version, wxString const& message) {
	AutoSave();
	AssFile other;
	auto charset = agi::charset::Detect(version);
	SubtitleFormat::GetReader(version, charset.c_str())->ReadFile(&other, version, context->project->Timecodes(), charset.c_str());
	// The video stays the same
	other.Properties = context->ass->Properties;
	context->ass->swap(other);
	context->ass->Commit(message, AssFile::COMMIT_NEW);
	if (!context->ass->Events.empty()) {
		auto line = &*context->ass->Events.begin();
		context->selectionController->SetSelectionAndActive({line}, line);
	}
}

void SubsController::RemoveMarker() {
	autosave_queue->Sync([] { });
	if (!keep_marker) agi::fs::Remove(marker);
}

void SubsController::Remember(agi::fs::path const& copy, agi::fs::path const& original) {
	WriteMarker(marker, copy, original);
	keep_marker = true;
}

std::vector<SubsController::Unfinished> SubsController::FindUnfinished() {
	std::vector<std::pair<std::filesystem::file_time_type, Unfinished>> found;
	std::error_code error;
	for (auto const& entry : std::filesystem::directory_iterator(config::path->Decode("?state/unfinished"), error)) {
		agi::fs::path file(entry.path());
		// It may belong to another window which is still open
		auto name = file.filename().string();
		auto line = name.find('-');
		long long start = line == name.npos ? 0 : atoll(name.c_str() + line + 1);
		if (start && StartOf(atoi(name.c_str())) == start) continue;
		std::ifstream in(file, std::ios::binary);
		std::string copy, original;
		std::getline(in, copy);
		std::getline(in, original);
		in.close();
		auto age = std::filesystem::file_time_type::clock::now() - entry.last_write_time(error);
		if (copy.empty() || !agi::fs::FileExists(copy) || age > std::chrono::hours(24 * 30)) {
			agi::fs::Remove(file);
			continue;
		}
		found.push_back({entry.last_write_time(error), {file, copy, original}});
	}
	std::sort(found.begin(), found.end(), [](auto const& a, auto const& b) { return a.first > b.first; });
	std::vector<Unfinished> ret;
	for (auto& [time, file] : found) ret.push_back(std::move(file));
	return ret;
}

ProjectProperties SubsController::LoadUnfinished(Unfinished const& file) {
	AssFile temp;
	SubtitleFormat::GetReader(file.copy, "utf-8")->ReadFile(&temp, file.copy, context->project->Timecodes(), "utf-8");
	context->ass->swap(temp);
	auto props = context->ass->Properties;
	filename = file.original;
	SubtitlesProvider::SetImageFolder(filename.parent_path().string());
	undo_stack.clear();
	redo_stack.clear();
	versions.assign(1, file.copy);
	autosaved_commit_id = commit_id + 1;
	// It isn't saved yet
	saved_commit_id = -1;
	context->ass->Commit("", AssFile::COMMIT_NEW);
	// If this stops before the first change as well, it's still there the next time
	if (file.marker != marker) {
		WriteMarker(marker, file.copy, file.original);
		agi::fs::Remove(file.marker);
	}
	FileOpen(filename);
	return props;
}

bool SubsController::CanSave() const {
	try {
		return SubtitleFormat::GetWriter(filename)->CanSave(context->ass.get());
	}
	catch (...) {
		return false;
	}
}

void SubsController::SetFileName(agi::fs::path const& path) {
	filename = path;
	context->path->SetToken("?script", path.parent_path());
	SubtitlesProvider::SetImageFolder(path.parent_path().string());
	config::mru->Add("Subtitle", path);
	OPT_SET("Path/Last/Subtitles")->SetString(filename.parent_path().string());
}

void SubsController::OnCommit(AssFileCommit c) {
	if (c.message.empty() && !undo_stack.empty()) return;

	commit_id = next_commit_id++;
	// Allow coalescing only if it's the last change and the file has not been
	// saved since the last change
	if (commit_id == *c.commit_id+1 && redo_stack.empty() && saved_commit_id+1 != commit_id) {
		// If only one line changed just modify it instead of copying the file
		if (c.single_line && c.single_line->Group() == AssEntryGroup::DIALOGUE) {
			for (auto& diag : undo_stack.back().events) {
				if (diag.Id == c.single_line->Id) {
					diag = *c.single_line;
					break;
				}
			}
			*c.commit_id = commit_id;
			return;
		}

		undo_stack.pop_back();
	}

	// Make sure the file has at least one style and one dialogue line
	if (context->ass->Styles.empty())
		context->ass->Styles.push_back(*new AssStyle);
	if (context->ass->Events.empty()) {
		context->ass->Events.push_back(*new AssDialogue);
		context->ass->Events.back().Row = 0;
	}

	redo_stack.clear();

	undo_stack.emplace_back(context, c.message, commit_id);

	int depth = std::max<int>(OPT_GET("Limits/Undo Levels")->GetInt(), 2);
	while ((int)undo_stack.size() > depth)
		undo_stack.pop_front();

	if (undo_stack.size() > 1 && OPT_GET("App/Auto/Save on Every Change")->GetBool() && !filename.empty() && CanSave())
		Save(filename);

	*c.commit_id = commit_id;
}

void SubsController::OnActiveLineChanged() {
	if (!undo_stack.empty())
		undo_stack.back().UpdateActiveLine(context);
}

void SubsController::OnSelectionChanged() {
	if (!undo_stack.empty())
		undo_stack.back().UpdateSelection(context);
}

void SubsController::OnTextSelectionChanged() {
	if (!undo_stack.empty())
		undo_stack.back().UpdateTextSelection(context);
}

void SubsController::Undo() {
	if (undo_stack.size() <= 1) return;
	redo_stack.splice(redo_stack.end(), undo_stack, std::prev(undo_stack.end()));

	commit_id = undo_stack.back().commit_id;

	text_selection_connection.Block();
	undo_stack.back().Apply(context);
	text_selection_connection.Unblock();
}

void SubsController::Redo() {
	if (redo_stack.empty()) return;
	undo_stack.splice(undo_stack.end(), redo_stack, std::prev(redo_stack.end()));

	commit_id = undo_stack.back().commit_id;

	text_selection_connection.Block();
	undo_stack.back().Apply(context);
	text_selection_connection.Unblock();
}

wxString SubsController::GetUndoDescription() const {
	return IsUndoStackEmpty() ? wxString() : undo_stack.back().undo_description;
}

wxString SubsController::GetRedoDescription() const {
	return IsRedoStackEmpty() ? wxString() : redo_stack.back().undo_description;
}

agi::fs::path SubsController::Filename() const {
	if (!filename.empty()) return filename;

	// Apple HIG says "untitled" should not be capitalised
#ifndef __WXMAC__
	return from_wx(_("Untitled"));
#else
	return from_wx(_("untitled"));
#endif
}
