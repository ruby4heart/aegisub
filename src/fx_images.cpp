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
#include "fx_images.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "command/command.h"
#include "compat.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "project.h"
#include "simple_widgets.h"
#include "subs_controller.h"
#include "subtitle_format.h"
#include "utils.h"

#include <libaegisub/format.h>
#include <libaegisub/fs.h>
#include <libaegisub/path.h>

#include <map>
#include <set>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/wfstream.h>
#include <wx/utils.h>
#include <wx/zipstrm.h>

std::vector<ImageReference> FindImages(std::string const& text) {
	std::vector<ImageReference> ret;
	for (size_t tag = text.find("img("); tag != text.npos; tag = text.find("img(", tag + 1)) {
		if (tag < 2 || text[tag - 2] != '\\' || text[tag - 1] < '1' || text[tag - 1] > '4') continue;
		size_t start = tag + 4;
		while (start < text.size() && text[start] == ' ') ++start;
		size_t end = text.find_first_of(",)", start);
		if (end == text.npos) break;
		if (end > start) ret.push_back({start, end - start, text.substr(start, end - start)});
	}
	return ret;
}

bool HasScriptFolder(agi::Context *c) {
	if (c->path->Decode("?script") != "?script" && !c->path->Decode("?script").empty()) return true;
	if (wxMessageBox(_("Images are kept next to the subtitles, so the file has to be saved first."), _("Save file"), wxOK | wxCANCEL | wxICON_INFORMATION | wxCENTER, c->parent) != wxOK)
		return false;
	cmd::call("subtitle/save", c);
	return c->path->Decode("?script") != "?script" && !c->path->Decode("?script").empty();
}

void PackImages(agi::Context *c) {
	if (!HasScriptFolder(c)) return;
	agi::fs::path folder = c->path->Decode("?script");
	auto name = c->subsController->Filename().stem().string();

	AssFile copy(*c->ass);
	std::map<std::string, std::string> packed; // path in the file to path in the archive
	std::set<std::string> names;
	wxString missing;
	std::vector<std::pair<agi::fs::path, std::string>> files;
	for (auto& line : copy.Events) {
		auto text = line.Text.get();
		auto images = FindImages(text);
		if (images.empty()) continue;
		for (auto it = images.rbegin(); it != images.rend(); ++it) {
			auto found = packed.find(it->path);
			if (found == packed.end()) {
				agi::fs::path file(it->path);
				if (file.is_relative()) file = folder / it->path;
				std::string target = it->path;
				if (agi::fs::FileExists(file)) {
					target = "images/" + file.filename().string();
					for (int n = 2; !names.insert(target).second; ++n)
						target = agi::format("images/%s_%d%s", file.stem().string(), n, file.extension().string());
					files.emplace_back(file, target);
				}
				else
					missing += "\n" + to_wx(it->path);
				found = packed.emplace(it->path, target).first;
			}
			text.replace(it->pos, it->len, found->second);
		}
		line.Text = text;
	}
	if (!missing.empty() && wxMessageBox(_("These images don't exist:") + missing + "\n\n" + _("Continue without them?"), _("Missing images"), wxYES_NO | wxICON_WARNING | wxCENTER, c->parent) != wxYES)
		return;

	auto target = SaveFileSelector(c, _("Pack subtitles and images"), "", name + ".zip", "zip", "Zip (*.zip)|*.zip", c->parent);
	if (target.empty()) return;
	try {
		auto temp = c->path->Decode("?temp/aegisub_fx_pack.ass");
		SubtitleFormat::GetWriter(temp)->WriteFile(&copy, temp, c->project->Timecodes(), "UTF-8");
		files.emplace_back(temp, name + ".ass");

		wxFileOutputStream out(target.wstring());
		wxZipOutputStream zip(out);
		for (auto const& [file, entry] : files) {
			wxFileInputStream in(file.wstring());
			if (!in.IsOk() || !zip.PutNextEntry(to_wx(entry)) || !zip.Write(in).IsOk())
				throw agi::EnvironmentError("Could not add " + entry);
			zip.CloseEntry();
		}
		if (!zip.Close() || !out.Close()) throw agi::EnvironmentError("Could not write " + target.string());
		agi::fs::Remove(temp);
		int images = static_cast<int>(files.size()) - 1;
		auto text = wxString(target.wstring());
		if (images > 0) text += "\n" + wxString::Format(_("Packed the subtitles and %d images."), images);
		if (flat::Ask(c->parent, GETBUNDLE(easy_done, 24), _("Everything is packed"), text, {_("Open its folder"), _("Close")}) == 0)
			wxLaunchDefaultApplication(target.parent_path().wstring());
	}
	catch (agi::Exception const& e) {
		wxMessageBox(to_wx(e.GetMessage()), _("Error"), wxOK | wxICON_ERROR | wxCENTER, c->parent);
	}
}
