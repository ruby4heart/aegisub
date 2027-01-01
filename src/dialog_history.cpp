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
/// @file dialog_history.cpp
/// @brief Shows earlier versions of the subtitles, what is different, and goes back to them

#include "dialogs.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_style.h"
#include "async_video_provider.h"
#include "compat.h"
#include "format.h"
#include "fx_apply.h"
#include "fx_title.h"
#include "fx_widgets.h"
#include "include/aegisub/context.h"
#include "include/aegisub/subtitles_provider.h"
#include "libresrc/libresrc.h"
#include "options.h"
#include "project.h"
#include "simple_model.h"
#include "simple_widgets.h"
#include "subs_controller.h"
#include "subtitle_format.h"
#include "theme.h"
#include "utils.h"
#include "video_controller.h"
#include "video_frame.h"

#include <libaegisub/charset.h>
#include <libaegisub/fs.h>

#include <algorithm>
#include <set>
#include <wx/dialog.h>
#include <wx/filename.h>
#include <wx/sizer.h>

namespace {
struct Line {
	wxString text;
	int start = 0, end = 0;
	std::string style, effect;
};

/// The effect somebody chose in the simple mode
std::string GetEffect(AssFile const& file, AssDialogue const& line) {
	for (auto const& extra : file.GetExtradata(line.ExtradataIds))
		if (extra.key == simple_effect_key) return extra.value;
	return "";
}

/// Only what somebody wrote, without the lines effects are made of
std::vector<Line> ReadLines(AssFile const& file) {
	std::vector<Line> ret;
	for (auto const& line : file.Events) {
		if (IsFxGenerated(line) || IsFxTemplate(line) || line.Actor.get() == fx_title_actor || !IsFxLine(line)) continue;
		auto text = to_wx(line.GetStrippedText());
		text.Replace("\\N", " ");
		if (text.Strip(wxString::both).empty()) continue;
		ret.push_back({text, line.Start, line.End, FxBaseStyle(line.Style), GetEffect(file, line)});
	}
	return ret;
}

/// Everything about the look which doesn't belong to a single sentence
/// @param[out] waiting The effects are known, but were not made at that moment.
///                     This is how it is while somebody writes in the simple mode.
std::string ReadLook(AssFile const& file, bool *waiting = nullptr) {
	std::string ret;
	bool made = false, chosen = false;
	for (auto const& style : file.Styles)
		if (FxBaseStyle(style.name) == style.name) ret += style.GetEntryData() + "\n";
	for (auto const& line : file.Events) {
		made = made || IsFxGenerated(line);
		chosen = chosen || (!IsFxGenerated(line) && !GetEffect(file, line).empty());
	}
	for (auto const& line : file.Events)
		if (IsFxTemplate(line) && (!chosen || !IsStudioTemplate(line))) ret += line.Effect.get() + line.Text.get() + "\n";
		else if (line.Actor.get() == fx_title_actor) ret += line.Text.get() + "\n";
	if (waiting) *waiting = chosen && !made;
	return ret;
}

struct Change {
	enum Kind { BACK, GONE, OTHER } kind;
	wxString text, before;
	int time;
};

/// What would happen to the file if an earlier version took its place
struct Difference {
	std::vector<Change> changes;
	int times = 0;
	bool look = false, waiting = false;
	int where = -1; ///< Moment at which it can be seen

	bool Empty() const { return changes.empty() && !times && !look; }
};

Difference Compare(AssFile const& now, AssFile const& then) {
	Difference ret;
	auto a = ReadLines(now), b = ReadLines(then);
	// What is the same at the beginning and at the end doesn't have to be compared with everything
	size_t first = 0, n = a.size(), m = b.size();
	auto same = [&](size_t i, size_t j) { return a[i].text == b[j].text; };
	std::vector<std::pair<size_t, size_t>> pairs;
	while (first < n && first < m && same(first, first)) pairs.push_back({first, first}), ++first;
	std::vector<std::pair<size_t, size_t>> tail;
	while (n > first && m > first && same(n - 1, m - 1)) tail.push_back({--n, --m});
	size_t rows = n - first, columns = m - first;
	if (rows && columns && rows * columns < 20000000) {
		std::vector<std::vector<uint16_t>> best(rows + 1, std::vector<uint16_t>(columns + 1));
		for (size_t i = rows; i-- > 0;)
			for (size_t j = columns; j-- > 0;)
				best[i][j] = same(first + i, first + j) ? best[i + 1][j + 1] + 1 : std::max(best[i + 1][j], best[i][j + 1]);
		for (size_t i = 0, j = 0; i < rows && j < columns;) {
			if (same(first + i, first + j)) pairs.push_back({first + i++, first + j++});
			else if (best[i + 1][j] >= best[i][j + 1]) ++i;
			else ++j;
		}
	}
	pairs.insert(pairs.end(), tail.rbegin(), tail.rend());
	pairs.push_back({a.size(), b.size()});

	size_t i = 0, j = 0;
	auto see = [&](int start, int end) { if (ret.where < 0) ret.where = (start + end) / 2; };
	for (auto [x, y] : pairs) {
		for (; i < x && j < y; ++i, ++j) {
			ret.changes.push_back({Change::OTHER, b[j].text, a[i].text, b[j].start});
			see(b[j].start, b[j].end);
		}
		for (; j < y; ++j) {
			ret.changes.push_back({Change::BACK, b[j].text, "", b[j].start});
			see(b[j].start, b[j].end);
		}
		for (; i < x; ++i) ret.changes.push_back({Change::GONE, a[i].text, "", a[i].start});
		if (x < a.size() && y < b.size()) {
			if (a[x].start != b[y].start || a[x].end != b[y].end) {
				++ret.times;
				see(b[y].start, b[y].end);
			}
			if (a[x].style != b[y].style || a[x].effect != b[y].effect) ret.look = true;
		}
		i = x + 1;
		j = y + 1;
	}
	auto look = ReadLook(then, &ret.waiting);
	ret.look = ret.look || ReadLook(now) != look;
	if (ret.where < 0)
		for (auto const& line : b)
			if (line.end > line.start) { ret.where = (line.start + line.end) / 2; break; }
	return ret;
}

struct Version {
	SubsController::Version::Kind kind;
	agi::fs::path path;
	wxDateTime time;
	std::unique_ptr<AssFile> file;
	bool broken = false;
	Difference difference;
	int count = 0;
	wxBitmap picture;
};

wxString Ago(wxDateTime const& time) {
	int minutes = static_cast<int>((wxDateTime::Now() - time).GetMinutes());
	if (minutes < 1) return _("just now");
	if (minutes < 60) return fmt_tl("%d minutes ago", minutes);
	if (minutes < 60 * 24) return fmt_tl("%d hours ago", minutes / 60);
	return fmt_tl("%d days ago", minutes / 60 / 24);
}

/// The versions below each other, the newest one first
class VersionList final : public flat::Control {
	std::vector<Version> const& versions;
	int chosen = 0, hover = -1, scroll = 0;

	struct Row { int version; int y, height; };
	std::vector<Row> rows;
	int total = 0;

	int Range() const { return std::max(0, total - GetClientSize().y); }
	void ScrollTo(int y) { scroll = std::clamp(y, 0, Range()); Refresh(); }
	wxRect RowRect(Row const& row) const { return wxRect(FromDIP(6), row.y - scroll, GetClientSize().x - FromDIP(14), row.height); }
	int At(wxPoint pos) const {
		for (auto const& row : rows)
			if (row.version >= 0 && RowRect(row).Contains(pos)) return row.version;
		return -1;
	}
	wxSize DoGetBestSize() const override { return FromDIP(wxSize(250, 300)); }

	void Paint(wxDC& dc) override {
		auto const& p = theme::Get();
		flat::Round(dc, GetClientRect(), FromDIP(8), p.window);
		auto font = GetFont();
		wxDateTime day;
		for (size_t i = 0; i < rows.size(); ++i) {
			auto const& row = rows[i];
			auto rect = RowRect(row);
			if (rect.GetBottom() < 0 || rect.y > GetClientSize().y) continue;
			if (row.version < 0) {
				dc.SetFont(font.Scaled(.88f));
				dc.SetTextForeground(p.dim);
				dc.DrawLabel(flat::ShowDay(versions[rows[i + 1].version].time), wxRect(rect.x + FromDIP(10), rect.y, rect.width, rect.height - FromDIP(4)), wxALIGN_BOTTOM);
				continue;
			}
			auto const& version = versions[row.version];
			bool active = row.version == chosen;
			if (active || row.version == hover) flat::Round(dc, rect, FromDIP(8), active ? p.accent_soft : p.hover);
			auto icon = flat::Tinted(version.kind == SubsController::Version::SAVED ? GETBUNDLE(easy_save, 18) : version.kind == SubsController::Version::OPENED ? GETBUNDLE(easy_open, 18) : GETBUNDLE(easy_history, 18), FromDIP(18), active ? p.accent : p.dim);
			dc.DrawBitmap(icon, rect.x + FromDIP(10), rect.y + (rect.height - icon.GetHeight()) / 2, true);
			int x = rect.x + FromDIP(38);
			dc.SetFont(font.Scaled(1.08f));
			dc.SetTextForeground(active ? p.accent : p.text);
			auto time = version.time.Format("%H:%M");
			dc.DrawLabel(time, wxRect(x, rect.y, rect.width, rect.height), wxALIGN_CENTER_VERTICAL);
			x += dc.GetTextExtent("00:00").x + FromDIP(12);
			dc.SetFont(font.Scaled(.92f));
			dc.SetTextForeground(p.dim);
			auto note = version.kind == SubsController::Version::SAVED ? _("saved the last time") : version.kind == SubsController::Version::OPENED ? _("when it was opened") : Ago(version.time);
			dc.DrawLabel(wxControl::Ellipsize(note, dc, wxELLIPSIZE_END, rect.GetRight() - x), wxRect(x, rect.y, rect.width, rect.height), wxALIGN_CENTER_VERTICAL);
		}
		if (int range = Range()) {
			int height = GetClientSize().y - FromDIP(12), size = std::max(FromDIP(30), height * GetClientSize().y / total);
			flat::Round(dc, wxRect(GetClientSize().x - FromDIP(7), FromDIP(6) + (height - size) * scroll / range, FromDIP(4), size), FromDIP(2), p.border);
		}
	}
	void Click(wxPoint pos) override { if (int n = At(pos); n >= 0) Choose(n); }

public:
	std::function<void ()> on_choose;

	VersionList(wxWindow *parent, std::vector<Version> const& versions) : Control(parent), versions(versions) {
		SetMinSize(DoGetBestSize());
		wxString day;
		for (size_t i = 0; i < versions.size(); ++i) {
			if (auto name = flat::ShowDay(versions[i].time); name != day) {
				day = name;
				rows.push_back({-1, total, FromDIP(28)});
				total += FromDIP(28);
			}
			rows.push_back({static_cast<int>(i), total, FromDIP(38)});
			total += FromDIP(38);
		}
		total += FromDIP(8);
		Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& evt) { ScrollTo(scroll - evt.GetWheelRotation() * FromDIP(57) / std::max(1, evt.GetWheelDelta())); });
		Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) { evt.Skip(); if (int n = At(evt.GetPosition()); n != hover) hover = n, Refresh(); });
		Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent& evt) { evt.Skip(); hover = -1; Refresh(); });
	}
	int Chosen() const { return chosen; }
	void Choose(int n) {
		chosen = std::clamp(n, 0, static_cast<int>(versions.size()) - 1);
		for (auto const& row : rows) {
			if (row.version != chosen) continue;
			if (row.y < scroll) ScrollTo(n ? row.y - FromDIP(28) : 0);
			else if (row.y + row.height > scroll + GetClientSize().y) ScrollTo(row.y + row.height - GetClientSize().y);
		}
		Refresh();
		on_choose();
	}
};

/// What is different in the chosen version
class Changes final : public flat::Control {
	Version const *version = nullptr;
	int scroll = 0, total = 0;

	wxSize DoGetBestSize() const override { return FromDIP(wxSize(480, 150)); }
	void Paint(wxDC& dc) override {
		auto const& p = theme::Get();
		auto size = GetClientSize();
		flat::Round(dc, GetClientRect(), FromDIP(8), p.window);
		if (!version) return;
		auto const& d = version->difference;
		int pad = FromDIP(12), y = FromDIP(8) - scroll, row = dc.GetCharHeight() + FromDIP(9);
		auto font = GetFont();
		auto draw = [&](wxBitmapBundle const& icon, wxColour const& colour, wxString const& label, wxString const& text, int time) {
			if (y > -row && y < size.y) {
				auto bitmap = flat::Tinted(icon, FromDIP(16), colour);
				dc.DrawBitmap(bitmap, pad, y + (row - bitmap.GetHeight()) / 2, true);
				int x = pad + FromDIP(24), right = size.x - pad;
				dc.SetFont(font.Scaled(.92f));
				dc.SetTextForeground(colour);
				dc.DrawLabel(label, wxRect(x, y, size.x, row), wxALIGN_CENTER_VERTICAL);
				x += dc.GetTextExtent(label).x + FromDIP(10);
				if (time >= 0) {
					auto shown = flat::ShowTime(time, false);
					int width = dc.GetTextExtent(shown).x;
					dc.SetTextForeground(p.dim);
					dc.DrawLabel(shown, wxRect(right - width, y, width, row), wxALIGN_CENTER_VERTICAL);
					right -= width + FromDIP(10);
				}
				dc.SetFont(font);
				dc.SetTextForeground(p.text);
				dc.DrawLabel(wxControl::Ellipsize(text, dc, wxELLIPSIZE_END, right - x), wxRect(x, y, right - x, row), wxALIGN_CENTER_VERTICAL);
			}
			y += row;
		};
		if (version->broken) draw(GETBUNDLE(easy_warning, 16), p.warn, _("This version can't be read any more"), "", -1);
		else if (d.Empty()) draw(GETBUNDLE(easy_done, 16), p.ok, _("The same as now"), "", -1);
		if (d.look) draw(GETBUNDLE(easy_palette, 16), p.accent, _("The effects and the look will be the ones of that time"), "", -1);
		if (d.times) draw(GETBUNDLE(easy_recent, 16), p.accent, fmt_tl("%d sentences get the time they had", d.times), "", -1);
		for (auto const& change : d.changes) {
			if (change.kind == Change::BACK) draw(GETBUNDLE(easy_plus, 16), p.ok, _("comes back"), change.text, change.time);
			else if (change.kind == Change::GONE) draw(GETBUNDLE(easy_minus, 16), p.bad, _("goes away"), change.text, change.time);
			else draw(GETBUNDLE(easy_write, 16), p.accent, _("changes"), change.before + wxString::FromUTF8("  →  ") + change.text, change.time);
		}
		if (d.waiting && !d.Empty()) draw(GETBUNDLE(easy_magic, 16), p.dim, _("Somebody was writing at that moment. The effects come back by themselves."), "", -1);
		total = y + scroll + FromDIP(8);
		if (int range = std::max(0, total - size.y)) {
			int height = size.y - FromDIP(12), thumb = std::max(FromDIP(24), height * size.y / total);
			flat::Round(dc, wxRect(size.x - FromDIP(7), FromDIP(6) + (height - thumb) * scroll / range, FromDIP(4), thumb), FromDIP(2), p.border);
		}
	}
public:
	Changes(wxWindow *parent) : Control(parent) {
		SetMinSize(DoGetBestSize());
		Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& evt) {
			scroll = std::clamp(scroll - evt.GetWheelRotation() * FromDIP(60) / std::max(1, evt.GetWheelDelta()), 0, std::max(0, total - GetClientSize().y));
			Refresh();
		});
	}
	void Show(Version const *shown) { version = shown; scroll = 0; Refresh(); }
};

class HistoryDialog final : public wxDialog {
	agi::Context *c;
	std::vector<Version> versions;
	VersionList *list;
	flat::Control *picture;
	flat::Text *title;
	Changes *changes;
	flat::Button *back;
	std::unique_ptr<SubtitlesProvider> renderer;

	struct Picture final : flat::Control {
		wxBitmap bitmap;
		wxString text;
		Picture(wxWindow *parent) : Control(parent) { SetMinSize(FromDIP(wxSize(480, 270))); }
		wxSize DoGetBestSize() const override { return FromDIP(wxSize(480, 270)); }
		void Paint(wxDC& dc) override {
			auto const& p = theme::Get();
			flat::Round(dc, GetClientRect(), FromDIP(8), *wxBLACK);
			auto size = GetClientSize();
			if (bitmap.IsOk()) dc.DrawBitmap(bitmap, (size.x - bitmap.GetWidth()) / 2, (size.y - bitmap.GetHeight()) / 2);
			else {
				dc.SetTextForeground(p.dim);
				dc.DrawLabel(text, GetClientRect(), wxALIGN_CENTER);
			}
			flat::Corners(dc, GetClientRect(), FromDIP(8), p.panel);
		}
	};

	void Read(Version& version) {
		if (version.file || version.broken) return;
		version.file = std::make_unique<AssFile>();
		try {
			auto charset = agi::charset::Detect(version.path);
			SubtitleFormat::GetReader(version.path, charset.c_str())->ReadFile(version.file.get(), version.path, c->project->Timecodes(), charset.c_str());
			version.difference = Compare(*c->ass, *version.file);
			// A translation has the same time as its sentence
			std::set<std::pair<int, int>> times;
			for (auto const& line : ReadLines(*version.file))
				if (line.end > line.start) times.insert({line.start, line.end});
				else ++version.count;
			version.count += static_cast<int>(times.size());
		}
		catch (...) {
			version.broken = true;
			version.file.reset();
		}
	}

	void Draw(Version& version) {
		auto video = c->project->VideoProvider();
		if (version.picture.IsOk() || !version.file || !video) return;
		try {
			int where = version.difference.where < 0 ? c->videoController->GetPlayTime() : version.difference.where;
			int n = std::clamp(c->videoController->FrameAtTime(where), 0, video->GetFrameCount() - 1);
			// The one of the video belongs to it, so this is a copy
			VideoFrame frame = *video->GetFrame(n, c->videoController->TimeAtFrame(n) / 1000., true);
			if (!renderer) renderer = SubtitlesProviderFactory::GetProvider(nullptr);
			renderer->LoadSubtitles(version.file.get());
			renderer->DrawSubtitles(frame, c->videoController->TimeAtFrame(n) / 1000.);
			auto size = picture->GetClientSize();
			auto image = GetImage(frame);
			double scale = std::min(static_cast<double>(size.x) / image.GetWidth(), static_cast<double>(size.y) / image.GetHeight());
			version.picture = wxBitmap(image.Scale(std::max<int>(1, image.GetWidth() * scale), std::max<int>(1, image.GetHeight() * scale), wxIMAGE_QUALITY_BOX_AVERAGE));
		}
		catch (...) { }
	}

	void Show(int n) {
		wxBusyCursor wait;
		auto& version = versions[n];
		Read(version);
		Draw(version);
		auto shown = static_cast<Picture *>(picture);
		shown->bitmap = version.picture;
		shown->text = _("No picture");
		picture->Refresh();
		title->SetText(version.broken ? wxString() : fmt_tl("%s, %d sentences. If you go back to it:", flat::ShowDay(version.time) + " " + version.time.Format("%H:%M"), version.count));
		changes->Show(&version);
		back->Enable(!version.broken && !version.difference.Empty());
	}

public:
	bool restored = false;

	HistoryDialog(agi::Context *c, wxWindow *parent, std::vector<SubsController::Version> const& found)
	: wxDialog(parent, -1, _("Earlier versions"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX), c(c) {
		SetFont(parent->GetFont());
		theme::Apply(this);
		for (auto const& file : found) {
			Version version;
			version.kind = file.kind;
			version.path = file.path;
			version.time = wxFileName(file.path.wstring()).GetModificationTime();
			versions.push_back(std::move(version));
		}
		std::stable_sort(versions.begin(), versions.end(), [](Version const& a, Version const& b) { return a.time > b.time; });
		if (versions.size() > 200) versions.resize(200);

		int gap = FromDIP(12);
		list = new VersionList(this, versions);
		auto right = new wxBoxSizer(wxVERTICAL);
		picture = new Picture(this);
		title = new flat::Text(this, " ", flat::Text::LABEL);
		changes = new Changes(this);
		right->Add(picture, wxSizerFlags().Expand());
		right->Add(title, wxSizerFlags().Expand().Border(wxTOP | wxBOTTOM, FromDIP(8)));
		right->Add(changes, wxSizerFlags(1).Expand());
		auto columns = new wxBoxSizer(wxHORIZONTAL);
		columns->Add(list, wxSizerFlags().Expand());
		columns->Add(right, wxSizerFlags(1).Expand().Border(wxLEFT, gap));

		auto buttons = new wxBoxSizer(wxHORIZONTAL);
		auto hint = new flat::Text(this, _("The program keeps a copy every minute while you work."), flat::Text::DIM);
		auto close = new flat::Button(this, _("Close"), flat::Button::NORMAL);
		back = new flat::Button(this, _("Go back to this version"), flat::Button::PRIMARY);
		close->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
		back->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Restore(); });
		buttons->Add(hint, wxSizerFlags(1).Center());
		buttons->Add(close, wxSizerFlags().Center().Border(wxLEFT, gap));
		buttons->Add(back, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));
		auto all = new wxBoxSizer(wxVERTICAL);
		all->Add(columns, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(16)));
		all->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(16)));
		SetSizerAndFit(all);
		CentreOnParent();
		list->on_choose = [this] { Show(list->Chosen()); };
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) {
			switch (evt.GetKeyCode()) {
				case WXK_ESCAPE: EndModal(wxID_CANCEL); break;
				case WXK_UP: list->Choose(list->Chosen() - 1); break;
				case WXK_DOWN: list->Choose(list->Chosen() + 1); break;
				default: evt.Skip();
			}
		});
		// The newest copy is often made right before this is opened
		int n = 0;
		while (n < static_cast<int>(versions.size()) - 1 && n < 5) {
			Read(versions[n]);
			if (!versions[n].broken && !versions[n].difference.Empty()) break;
			++n;
		}
		if (versions[n].broken || versions[n].difference.Empty()) Read(versions[n]);
		list->Choose(!versions[n].broken && versions[n].file && !versions[n].difference.Empty() ? n : 0);
	}

	void Restore() {
		try {
			c->subsController->Restore(versions[list->Chosen()].path, _("go back to an earlier version"));
			restored = true;
			EndModal(wxID_OK);
		}
		catch (...) {
			flat::Ask(this, GETBUNDLE(easy_warning, 24), _("This version can't be read any more"), "", {_("OK")});
		}
	}
};
}

bool ShowHistory(agi::Context *c, wxWindow *parent) {
	auto versions = c->subsController->GetVersions();
	if (versions.empty()) {
		flat::Ask(parent, GETBUNDLE(easy_history, 24), _("There are no earlier versions yet"), _("While you work, the program keeps a copy every minute. You can come back to each of them here."), {_("OK")});
		return false;
	}
	HistoryDialog dialog(c, parent, versions);
	dialog.ShowModal();
	if (dialog.restored) SettleEffects(c);
	return dialog.restored;
}
