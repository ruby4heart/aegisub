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
/// @file finder.cpp
/// @see finder.h

#include "finder.h"

#include "fx_gallery.h"
#include "fx_library.h"
#include "libresrc/libresrc.h"
#include "pinyin.h"
#include "simple_widgets.h"
#include "theme.h"

#include <algorithm>
#include <map>
#include <wx/app.h>
#include <wx/dcclient.h>
#include <wx/frame.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {
/// Colour behind everything, different from the window below it
wxColour Ground() { return theme::IsDark() ? theme::Get().panel : theme::Get().window; }

/// Results of a group which are shown at first
constexpr size_t few = 6;

/// Titles of the things which were used lately
std::vector<wxString> lately;

struct Row {
	enum Kind { HEAD, ITEM, MORE } kind;
	int item = -1;
	wxString text;
	SpokenText::Marks marks;
	int y = 0, height = 0;
};

class Results final : public flat::Control {
	std::vector<FinderItem> const& items;
	std::vector<std::pair<SpokenText, SpokenText>> texts; ///< Title and other names
	std::vector<Row> rows;
	std::map<std::string, wxBitmap> pictures;
	std::vector<wxString> opened; ///< Groups which are shown completely
	wxString words;
	int chosen = -1, scroll = 0, total = 0, grab = -1;
	wxPoint last_mouse;

	wxRect RowRect(Row const& row) const { return wxRect(FromDIP(8), row.y - scroll, GetClientSize().x - FromDIP(16), row.height); }
	int Range() const { return std::max(0, total - GetClientSize().y); }
	wxRect Thumb() const {
		int height = GetClientSize().y;
		if (!Range()) return wxRect();
		int size = std::max(FromDIP(30), height * height / total);
		return wxRect(GetClientSize().x - FromDIP(7), (height - size) * scroll / Range(), FromDIP(4), size);
	}

	int At(wxPoint pos) const {
		for (size_t i = 0; i < rows.size(); ++i)
			if (rows[i].kind != Row::HEAD && RowRect(rows[i]).Contains(pos)) return static_cast<int>(i);
		return -1;
	}

	wxBitmap const& Picture(std::string const& id) {
		auto& picture = pictures[id];
		if (!picture.IsOk()) {
			auto item = FxLibrary::Get().Find(id);
			auto image = item ? GetFxPicture(*item) : wxImage();
			auto size = FromDIP(wxSize(64, 36));
			picture = image.IsOk() ? wxBitmap(image.Scale(size.x, size.y, wxIMAGE_QUALITY_BOX_AVERAGE)) : wxBitmap(size);
		}
		return picture;
	}

	void Paint(wxDC& dc) override {
		auto const& p = theme::Get();
		auto size = GetClientSize();
		if (rows.empty()) {
			auto text = flat::WrapText(dc, words.empty() ? wxString() : wxString::Format(_("Nothing is called \"%s\". The first letters of the pinyin are enough, too: \"tx\" finds the effects."), words), size.x - FromDIP(120));
			int y = size.y / 3;
			auto icon = flat::Tinted(GETBUNDLE(easy_search, 32), FromDIP(32), p.dim);
			dc.DrawBitmap(icon, (size.x - icon.GetWidth()) / 2, y - FromDIP(44), true);
			dc.SetTextForeground(p.dim);
			for (auto const& line : text) {
				dc.DrawLabel(line, wxRect(0, y, size.x, dc.GetCharHeight()), wxALIGN_CENTER);
				y += dc.GetCharHeight() + FromDIP(4);
			}
			return;
		}
		auto font = GetFont();
		for (size_t i = 0; i < rows.size(); ++i) {
			auto const& row = rows[i];
			auto rect = RowRect(row);
			if (rect.GetBottom() < 0 || rect.y > size.y) continue;
			if (row.kind == Row::HEAD) {
				dc.SetFont(font.Scaled(.88f));
				dc.SetTextForeground(p.dim);
				dc.DrawLabel(row.text, wxRect(rect.x + FromDIP(8), rect.y, rect.width, rect.height - FromDIP(3)), wxALIGN_BOTTOM);
				continue;
			}
			bool active = static_cast<int>(i) == chosen;
			if (active) flat::Round(dc, rect, FromDIP(8), p.accent_soft);
			dc.SetFont(font);
			int x = rect.x + FromDIP(8);
			if (row.kind == Row::MORE) {
				dc.SetTextForeground(active ? p.accent : p.dim);
				dc.DrawLabel(row.text, wxRect(x + FromDIP(38), rect.y, rect.width, rect.height), wxALIGN_CENTER_VERTICAL);
				continue;
			}
			auto const& item = items[row.item];
			if (!item.effect.empty()) {
				auto const& picture = Picture(item.effect);
				wxRect place(wxPoint(x, rect.y + (rect.height - picture.GetHeight()) / 2), picture.GetSize());
				dc.DrawBitmap(picture, place.x, place.y);
				flat::Corners(dc, place, FromDIP(5), active ? p.accent_soft : Ground());
				x += picture.GetWidth() + FromDIP(10);
			}
			else {
				int box = FromDIP(28);
				if (item.icon.IsOk()) {
					auto icon = flat::Tinted(item.icon, FromDIP(18), active ? p.accent : p.dim);
					dc.DrawBitmap(icon, x + (box - icon.GetWidth()) / 2, rect.y + (rect.height - icon.GetHeight()) / 2, true);
				}
				x += box + FromDIP(10);
			}
			int right = rect.GetRight() - FromDIP(10);
			if (!item.note.empty()) {
				dc.SetFont(font.Scaled(.9f));
				dc.SetTextForeground(p.dim);
				auto note = wxControl::Ellipsize(item.note, dc, wxELLIPSIZE_END, rect.width / 2);
				int width = dc.GetTextExtent(note).x;
				dc.DrawLabel(note, wxRect(right - width, rect.y, width + 1, rect.height), wxALIGN_CENTER_VERTICAL);
				right -= width + FromDIP(12);
				dc.SetFont(font);
			}
			// What was typed is in another colour
			auto title = wxControl::Ellipsize(item.title, dc, wxELLIPSIZE_END, right - x);
			int y = rect.y + (rect.height - dc.GetCharHeight()) / 2;
			for (size_t from = 0; from < title.size();) {
				auto marked = [&](size_t n) { return std::find(row.marks.begin(), row.marks.end(), n) != row.marks.end(); };
				size_t to = from + 1;
				while (to < title.size() && marked(to) == marked(from)) ++to;
				dc.SetTextForeground(marked(from) ? p.accent : p.text);
				dc.DrawText(title.Mid(from, to - from), x + dc.GetTextExtent(title.Left(from)).x, y);
				from = to;
			}
		}
		if (auto thumb = Thumb(); !thumb.IsEmpty()) flat::Round(dc, thumb, FromDIP(2), p.border);
	}

	void Click(wxPoint pos) override {
		int n = At(pos);
		if (n < 0) return;
		Choose(n);
		on_run();
	}

	wxSize DoGetBestSize() const override { return FromDIP(wxSize(400, 300)); }

	void ScrollTo(int y) {
		scroll = std::clamp(y, 0, Range());
		Refresh();
	}

public:
	std::function<void ()> on_run;

	Results(wxWindow *parent, std::vector<FinderItem> const& items) : Control(parent), items(items) {
		for (auto const& item : items) texts.emplace_back(item.title, item.words);
		Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& evt) { ScrollTo(scroll - evt.GetWheelRotation() * FromDIP(66) / std::max(1, evt.GetWheelDelta())); });
		Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
			evt.Skip();
			// The list moves below the mouse while the keys are used
			if (evt.GetPosition() == last_mouse) return;
			last_mouse = evt.GetPosition();
			int n = At(last_mouse);
			if (n >= 0 && n != chosen) {
				chosen = n;
				Refresh();
			}
		});
	}

	void Search(wxString const& text) {
		words = text.Lower().Strip(wxString::both);
		opened.clear();
		scroll = 0;
		Fill();
	}

	void Fill() {
		struct Found { int item, score; SpokenText::Marks marks; };
		struct Group { wxString name; int best = 0; std::vector<Found> found; };
		std::vector<Group> groups;
		auto add = [&](wxString const& name, Found found) {
			auto it = std::find_if(groups.begin(), groups.end(), [&](Group const& g) { return g.name == name; });
			if (it == groups.end()) it = groups.insert(it, Group{name});
			it->best = std::max(it->best, found.score);
			it->found.push_back(std::move(found));
		};
		if (words.empty()) {
			for (auto const& title : lately)
				for (size_t i = 0; i < items.size(); ++i)
					if (items[i].title == title) { add(_("Used just now"), {static_cast<int>(i), 0, {}}); break; }
			for (size_t i = 0; i < items.size(); ++i)
				if (items[i].first && std::find(lately.begin(), lately.end(), items[i].title) == lately.end()) add(items[i].group, {static_cast<int>(i), 0, {}});
		}
		else {
			for (size_t i = 0; i < items.size(); ++i) {
				Found found{static_cast<int>(i), 0, {}};
				found.score = texts[i].first.Find(words, &found.marks);
				if (int other = texts[i].second.Find(words) / 2; other > found.score) {
					found.score = other;
					found.marks.clear();
				}
				if (!found.score) continue;
				found.score += items[i].rank + (items[i].first ? 4 : 0);
				add(items[i].group, std::move(found));
			}
			for (auto& group : groups)
				std::stable_sort(group.found.begin(), group.found.end(), [](Found const& a, Found const& b) { return a.score > b.score; });
			std::stable_sort(groups.begin(), groups.end(), [](Group const& a, Group const& b) { return a.best > b.best; });
		}
		rows.clear();
		more_of.clear();
		total = 0;
		auto push = [&](Row row, int height) {
			row.y = total;
			row.height = FromDIP(height);
			total += row.height;
			rows.push_back(std::move(row));
		};
		for (auto& group : groups) {
			push({Row::HEAD, -1, group.name}, rows.empty() ? 24 : 32);
			bool all = words.empty() || group.found.size() <= few + 1 || std::find(opened.begin(), opened.end(), group.name) != opened.end();
			size_t count = all ? group.found.size() : few;
			for (size_t i = 0; i < count; ++i) {
				auto& found = group.found[i];
				push({Row::ITEM, found.item, "", std::move(found.marks)}, items[found.item].effect.empty() ? 36 : 44);
			}
			if (!all) push({Row::MORE, -1, wxString::Format(_("Show %d more"), static_cast<int>(group.found.size() - count))}, 32);
			if (!all) more_of[static_cast<int>(rows.size()) - 1] = group.name;
		}
		total += FromDIP(6);
		chosen = rows.size() > 1 ? 1 : -1;
		ScrollTo(scroll);
	}


	std::map<int, wxString> more_of;

	void Choose(int n) {
		chosen = n;
		auto const& row = rows[n];
		int top = n == 1 ? 0 : row.y;
		if (top < scroll) ScrollTo(top);
		else if (row.y + row.height > scroll + GetClientSize().y) ScrollTo(row.y + row.height - GetClientSize().y + FromDIP(4));
		Refresh();
	}

	void Move(int by) {
		if (chosen < 0) return;
		int n = chosen;
		for (int step = by > 0 ? 1 : -1; by; by -= step) {
			int next = n;
			do next = (next + step + static_cast<int>(rows.size())) % static_cast<int>(rows.size());
			while (rows[next].kind == Row::HEAD);
			n = next;
		}
		Choose(n);
	}

	/// The chosen one. Opens the group if it's the row which stands for the others.
	FinderItem const *Take() {
		if (chosen < 0) return nullptr;
		if (rows[chosen].kind == Row::ITEM) return &items[rows[chosen].item];
		int keep = chosen, where = scroll;
		opened.push_back(more_of[chosen]);
		Fill();
		scroll = std::min(where, Range());
		Choose(keep);
		return nullptr;
	}
};

/// A window of its own, because nothing else can be on top of the video
class Finder final : public wxFrame {
	std::vector<FinderItem> items;
	wxTextCtrl *text;
	Results *results;
	wxWindow *owner;
	bool closing = false;

	void Finish(std::function<void ()> run = {}) {
		if (closing) return;
		closing = true;
		open = nullptr;
		auto owner = this->owner;
		if (auto top = wxGetTopLevelParent(owner)) top->Raise();
		owner->SetFocus();
		Hide();
		Destroy();
		if (run) owner->CallAfter([run] { run(); });
	}

	void Run() {
		auto item = results->Take();
		if (!item) return;
		lately.erase(std::remove(lately.begin(), lately.end(), item->title), lately.end());
		lately.insert(lately.begin(), item->title);
		if (lately.size() > 4) lately.pop_back();
		Finish(item->run);
	}

public:
	static inline Finder *open = nullptr;

	Finder(wxWindow *owner, std::vector<FinderItem> given)
	: wxFrame(wxGetTopLevelParent(owner), -1, "", wxDefaultPosition, wxDefaultSize, flat::overlay_style), items(std::move(given)), owner(owner) {
		open = this;
		auto const& p = theme::Get();
		SetFont(owner->GetFont());
		SetBackgroundColour(p.border);
		auto inside = new wxPanel(this, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN);
		theme::Apply(inside);
		inside->SetBackgroundColour(Ground());

		struct Icon final : flat::Control {
			Icon(wxWindow *parent) : Control(parent) { SetMinSize(FromDIP(wxSize(22, 22))); }
			wxSize DoGetBestSize() const override { return FromDIP(wxSize(22, 22)); }
			void Paint(wxDC& dc) override { dc.DrawBitmap(flat::Tinted(GETBUNDLE(easy_search, 24), FromDIP(22), theme::Get().accent), 0, 0, true); }
		};
		auto head = new wxBoxSizer(wxHORIZONTAL);
		text = new wxTextCtrl(inside, -1, "", wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxTE_PROCESS_ENTER);
		text->SetFont(GetFont().Scaled(1.25f));
		text->SetBackgroundColour(Ground());
		text->SetForegroundColour(p.text);
		text->SetHint(_("What are you looking for?"));
		head->Add(new Icon(inside), wxSizerFlags().Center().Border(wxLEFT, FromDIP(18)));
		head->Add(text, wxSizerFlags(1).Center().Border(wxLEFT | wxRIGHT, FromDIP(12)));
		auto line = [&] {
			auto ret = new wxPanel(inside, -1, wxDefaultPosition, wxSize(-1, 1));
			ret->SetBackgroundColour(p.border);
			return ret;
		};
		results = new Results(inside, items);
		results->on_run = [this] { CallAfter([this] { Run(); }); };
		auto foot = new flat::Text(inside, _("Up and down to choose, Enter to do it, Esc to close. Pinyin works, too."), flat::Text::LABEL);

		auto rows = new wxBoxSizer(wxVERTICAL);
		rows->AddSpacer(FromDIP(14));
		rows->Add(head, wxSizerFlags().Expand());
		rows->AddSpacer(FromDIP(12));
		rows->Add(line(), wxSizerFlags().Expand());
		rows->Add(results, wxSizerFlags(1).Expand().Border(wxTOP, FromDIP(2)));
		rows->Add(line(), wxSizerFlags().Expand());
		rows->Add(foot, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(10)));
		inside->SetSizer(rows);
		auto all = new wxBoxSizer(wxVERTICAL);
		all->Add(inside, wxSizerFlags(1).Expand().Border(wxALL, 1));
		SetSizer(all);

		auto area = wxGetTopLevelParent(owner)->GetScreenRect();
		auto size = FromDIP(wxSize(640, 520));
		size.x = std::min(size.x, area.width - FromDIP(40));
		size.y = std::min(size.y, area.height - FromDIP(100));
		SetSize(wxRect(wxPoint(area.x + (area.width - size.x) / 2, area.y + std::min((area.height - size.y) / 2, FromDIP(110))), size));
		SetShape(flat::RoundRegion(size, FromDIP(14)));
		Layout();
#ifdef _WIN32
		// The line around it follows the corners
		SetWindowRgn(static_cast<HWND>(inside->GetHWND()), CreateRoundRectRgn(0, 0, size.x - 1, size.y - 1, FromDIP(14) * 2 - 1, FromDIP(14) * 2 - 1), TRUE);
#endif

		text->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { results->Search(text->GetValue()); });
		text->Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& evt) { results->GetEventHandler()->ProcessEvent(evt); });
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) {
			switch (evt.GetKeyCode()) {
				case WXK_ESCAPE: Finish(); break;
				case WXK_UP: results->Move(-1); break;
				case WXK_DOWN: case WXK_TAB: results->Move(1); break;
				case WXK_PAGEUP: results->Move(-7); break;
				case WXK_PAGEDOWN: results->Move(7); break;
				case WXK_RETURN: case WXK_NUMPAD_ENTER: Run(); break;
				default: evt.Skip();
			}
		});
		Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& evt) {
			evt.Skip();
			if (!evt.GetActive()) CallAfter([this] { Finish(); });
		});
		results->Fill();
		Show();
		Raise();
		text->SetFocus();
	}

	~Finder() { if (open == this) open = nullptr; }
};
}

void ShowFinder(wxWindow *parent, std::vector<FinderItem> items) {
	if (Finder::open) return;
	new Finder(parent, std::move(items));
}
