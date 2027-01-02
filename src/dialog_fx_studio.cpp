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
/// @file dialog_fx_studio.cpp
/// @brief Browse, combine, adjust and use effects

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_style.h"
#include "async_video_provider.h"
#include "compat.h"
#include "dialog_manager.h"
#include "dialogs.h"
#include "fx_apply.h"
#include "fx_board.h"
#include "fx_gallery.h"
#include "fx_library.h"
#include "fx_meeting.h"
#include "fx_params.h"
#include "fx_preview.h"
#include "fx_recipe.h"
#include "fx_strips.h"
#include "fx_widgets.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "options.h"
#include "persist_location.h"
#include "project.h"
#include "pinyin.h"
#include "selection_controller.h"
#include "song_beats.h"
#include "theme.h"
#include "utils.h"
#include "video_controller.h"
#include "video_frame.h"

#include <libaegisub/fs.h>
#include <libaegisub/io.h>
#include <libaegisub/signal.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <random>
#include <wx/dcbuffer.h>
#include <wx/dialog.h>
#include <wx/image.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>

namespace {
/// An effect which was added to the combination
struct Layer {
	FxItem item;
	bool enabled = true;
	std::vector<FxParam> params;
};

struct Recipe {
	std::vector<Layer> layers;
	int seed = 1;
	bool fill = true; ///< Show the text in phases without an effect for it

	std::vector<FxRow> Rows() const {
		std::vector<FxRow> rows;
		std::vector<FxItem const *> items;
		for (auto const& layer : layers) {
			if (!layer.enabled) continue;
			AddFxRows(rows, ApplyFxParams(layer.item.rows, layer.params));
			items.push_back(&layer.item);
		}
		if (fill && !items.empty()) FillFxRows(rows, items);
		int n = 0;
		for (auto& row : rows) row.number = ++n;
		return rows;
	}
};

int RandomSeed() {
	static std::mt19937 rng(std::random_device{}());
	return static_cast<int>(rng() % 99999) + 1;
}

wxString ParamName(FxParam const& param) {
	// Translated here so that fx_params doesn't need wxWidgets
	static const std::vector<std::pair<const char *, wxString>> names{
		{"Text colour", _("Text colour")}, {"Text colour (changes to)", _("Text colour (changes to)")}, {"Border colour", _("Border colour")},
		{"Border colour (changes to)", _("Border colour (changes to)")}, {"Shadow colour", _("Shadow colour")}, {"Second colour", _("Second colour")},
		{"Gradient colour", _("Gradient colour")}, {"Colour", _("Colour")}, {"Start time", _("Start time")}, {"End time", _("End time")},
		{"Fade time", _("Fade time")}, {"Amount", _("Amount")}, {"Size", _("Size")}, {"Movement", _("Movement")}, {"Randomness", _("Randomness")},
		{"Rotation", _("Rotation")}, {"Blur", _("Blur")}, {"Border width", _("Border width")}, {"Shadow distance", _("Shadow distance")}};
	wxString name = to_wx(param.label);
	for (auto const& [label, translated] : names)
		if (param.label == label) name = translated;
	if (param.number) name += wxString::Format(" %d", param.number);
	return name;
}

/// Scene with the line the user is working on, or a sample if there is none
FxScene MakePreviewScene(agi::Context *c, FxItem const *item) {
	auto scene = MakeFxScene(c);
	AssDialogue *line = nullptr;
	auto chosen = GetFxLines(c);
	for (auto candidate : chosen)
		if (!candidate->GetStrippedText().empty() && candidate->End > candidate->Start) { line = candidate; break; }
	if (line) {
		scene.style = line->Style;
		if (!c->ass->GetStyle(scene.style) && !c->ass->Styles.empty()) scene.style = c->ass->Styles.front().name;
		scene.lines.push_back(FxSourceLine(*line, scene.style));
		scene.events = GetFxEvents(c, chosen);
		return scene;
	}
	auto sample = fx_strip::MakeScene(item ? *item : FxItem{});
	sample.rows.clear();
	return sample;
}

std::shared_ptr<VideoFrame> MakeBackground(agi::Context *c, FxScene const& scene, wxSize size) {
	auto provider = c->project->VideoProvider();
	if (provider && !scene.lines.empty()) {
		try {
			int frame = c->videoController->FrameAtTime(static_cast<int>((FxLineStart(scene.lines[0]) + FxLineEnd(scene.lines[0])) * 500));
			frame = std::clamp(frame, 0, provider->GetFrameCount() - 1);
			auto image = GetImage(*provider->GetFrame(frame, c->videoController->TimeAtFrame(frame) / 1000., true));
			image.Rescale(size.x, size.y, wxIMAGE_QUALITY_BILINEAR);
			auto ret = MakeFxBackground(size.x, size.y);
			auto src = image.GetData();
			for (size_t i = 0; i < static_cast<size_t>(size.x) * size.y; ++i) {
				ret->data[i * 4] = src[i * 3 + 2];
				ret->data[i * 4 + 1] = src[i * 3 + 1];
				ret->data[i * 4 + 2] = src[i * 3];
			}
			return ret;
		}
		catch (...) { }
	}
	return MakeFxBackground(size.x, size.y);
}

/// Set the picture of a shot, enlarged so that the text of the line fills it
void SetPicture(agi::Context *c, FxScene const& scene, FxShot& shot, wxSize size, bool zoomed) {
	double zoom = 1, x = .5, y = .5;
	if (zoomed && !scene.lines.empty()) {
		AssDialogue line(scene.lines[0]);
		AssStyle style;
		for (auto const& text : scene.styles) {
			AssStyle candidate(text);
			if (candidate.name == scene.style) style = candidate;
		}
		double width = scene.options.width, height = scene.options.height, units = 0, row = 0;
		auto stripped = line.GetStrippedText();
		for (size_t i = 0; i < stripped.size(); ++i) {
			unsigned char ch = stripped[i];
			if (!stripped.compare(i, 2, "\\N")) { row = 0; ++i; continue; }
			row += ch < 0x80 ? .5 : ch >= 0xC0 ? 1 : 0;
			units = std::max(units, row);
		}
		double length = units * (style.fontsize * style.scalex / 100 + style.spacing);
		zoom = std::clamp(std::min(width / (length + 3 * style.fontsize), height / (style.fontsize * 4)), 1., 3.);

		int align = style.alignment;
		auto margin = [&](int i) { return line.Margin[i] ? line.Margin[i] : style.Margin[i]; };
		x = align % 3 == 1 ? margin(0) + length / 2 : align % 3 == 0 ? width - margin(1) - length / 2 : width / 2 + (margin(0) - margin(1)) / 2.;
		y = align <= 3 ? height - margin(2) - style.fontsize / 2 : align >= 7 ? margin(2) + style.fontsize / 2 : height / 2;
		auto text = line.Text.get();
		if (auto at = text.find("\\an"); at != text.npos && at + 3 < text.size() && text[at + 3] >= '1' && text[at + 3] <= '9') {
			align = text[at + 3] - '0';
			y = align <= 3 ? height - margin(2) - style.fontsize / 2 : align >= 7 ? margin(2) + style.fontsize / 2 : height / 2;
		}
		for (auto name : {"\\pos(", "\\move("}) {
			double px, py;
			auto at = text.find(name);
			if (at != text.npos && sscanf(text.c_str() + at + strlen(name), "%lf,%lf", &px, &py) == 2) {
				x = align % 3 == 1 ? px + length / 2 : align % 3 == 0 ? px - length / 2 : px;
				y = align <= 3 ? py - style.fontsize / 2 : align >= 7 ? py + style.fontsize / 2 : py;
			}
		}
		x /= width;
		y /= height;
	}
	wxSize whole(std::lround(size.x * zoom), std::lround(size.y * zoom));
	shot.background = MakeBackground(c, scene, whole);
	if (zoom > 1) {
		shot.crop.width = size.x;
		shot.crop.height = size.y;
		shot.crop.x = std::clamp<int>(std::lround(x * whole.x - size.x / 2.), 0, whole.x - size.x);
		shot.crop.y = std::clamp<int>(std::lround(y * whole.y - size.y / 2.), 0, whole.y - size.y);
	}
}

// ------------------------------------------------------------------------

/// Nine versions of the same effect to pick from
class VariantsDialog final : public wxDialog {
	agi::Context *c;
	Recipe recipe;
	FxScene scene;
	FxWorker worker;
	std::vector<Recipe> variants{9};
	std::vector<flat::Film *> films;
	flat::Chips *changes;
	int chosen = -1;

	static void Vary(Recipe& r, std::mt19937& rng, bool colours, bool amounts, bool timing) {
		std::uniform_real_distribution<> unit(0, 1);
		double hue = 20 + unit(rng) * 320;
		for (auto& layer : r.layers)
			for (auto& param : layer.params) {
				if (param.type == FxParam::COLOUR) {
					if (colours) param.new_colour = RotateHue(param.new_colour, hue);
				}
				else if (param.type == FxParam::SCALE) {
					bool time = param.label == "Fade time";
					if (time ? !timing : !amounts) continue;
					param.value = std::clamp(std::round(param.value * (.55 + unit(rng) * 1.1) / 5) * 5, 5., param.maximum);
				}
				else if (timing && param.label == "Start time")
					param.value = std::clamp(param.value + std::round((unit(rng) - .6) * 30) * 10, param.minimum, param.maximum);
			}
	}

	void Generate() {
		worker.Clear();
		std::mt19937 rng(std::random_device{}());
		FxShot shot;
		SetPicture(c, scene, shot, films[0]->GetClientSize(), true);
		shot.count = 16;
		for (size_t i = 0; i < films.size(); ++i) {
			variants[i] = recipe;
			// The first one stays as it was so that the others can be compared to it
			if (i > 0) {
				variants[i].seed = RandomSeed();
				Vary(variants[i], rng, changes->IsActive(0), changes->IsActive(1), changes->IsActive(2));
			}
			auto film = films[i];
			film->Reset(0, 0, 1);
			film->SetText(_("Generating..."));
			auto job = scene;
			job.rows = variants[i].Rows();
			song::FillBeats(c, job.rows, nullptr);
			job.options.seed = variants[i].seed;
			worker.Add(std::move(job), shot, [=](FxEngine::Result const& result, double start, double end) {
				film->SetText(result.ok ? wxString() : _("Error"));
				if (result.ok) film->Reset(16, start, end - start);
			}, [=](int index, std::shared_ptr<VideoFrame> frame, int) { film->SetFrame(index, frame); });
		}
	}

public:
	VariantsDialog(wxWindow *parent, agi::Context *c, Recipe r, FxScene scene)
	: wxDialog(parent, -1, _("Variant wall"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE)
	, c(c), recipe(std::move(r)), scene(std::move(scene))
	{
		theme::Apply(this);
		SetIcons(GETICONS(fx_variants));
		auto top = new wxBoxSizer(wxHORIZONTAL);
		auto label = new wxStaticText(this, -1, _("Every picture uses different random numbers. Also change:"));
		label->SetForegroundColour(theme::Get().text);
		changes = new flat::Chips(this, {_("Colours"), _("Strength"), _("Times")}, true, [this] { Generate(); });
		changes->SetMinSize(wxSize(FromDIP(230), FromDIP(26)));
		auto again = new flat::Button(this, _("Nine others"), flat::Button::NORMAL, GETBUNDLE(fx_variants, 18));
		again->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Generate(); });
		top->Add(label, wxSizerFlags().Center());
		top->Add(changes, wxSizerFlags().Center().Border(wxLEFT, FromDIP(10)));
		top->AddStretchSpacer();
		top->Add(again, wxSizerFlags().Center());

		auto grid = new wxGridSizer(3, 3, FromDIP(6), FromDIP(6));
		wxSize size = FromDIP(wxSize(336, 189));
		for (int i = 0; i < 9; ++i) {
			auto film = new flat::Film(this, size);
			film->on_click = [=, this] { chosen = i; EndModal(wxID_OK); };
			if (i == 0) film->SetToolTip(_("As it was"));
			films.push_back(film);
			grid->Add(film);
		}
		auto hint = new wxStaticText(this, -1, _("Click on the one you like. It stays exactly like that, also when the effect is generated again."));
		hint->SetForegroundColour(theme::Get().dim);

		auto sizer = new wxBoxSizer(wxVERTICAL);
		sizer->Add(top, wxSizerFlags().Expand().Border(wxALL, FromDIP(12)));
		sizer->Add(grid, wxSizerFlags().Border(wxLEFT | wxRIGHT, FromDIP(12)));
		sizer->Add(hint, wxSizerFlags().Border(wxALL, FromDIP(12)));
		SetSizerAndFit(sizer);
		CentreOnParent();
		SetEscapeId(wxID_CANCEL);
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) { if (evt.GetKeyCode() == WXK_ESCAPE) EndModal(wxID_CANCEL); else evt.Skip(); });
		CallAfter([this] { Generate(); });
	}

	~VariantsDialog() { worker.Clear(); }
	Recipe const& GetResult() const { return variants[chosen]; }
};

// ------------------------------------------------------------------------

/// The effects which are combined, from bottom to top
// ------------------------------------------------------------------------

class FxStudioDialog final : public wxDialog {
	agi::Context *c;
	Recipe recipe;
	FxItem const *trying = nullptr; ///< Effect which is previewed instead of the combination
	FxItem file_item;               ///< Templates which already are in the file
	bool heavy_allowed = false;

	FxWorker worker, saver;
	wxTimer delay, filter_delay;
	std::unique_ptr<PersistLocation> persist;
	std::vector<agi::signal::Connection> connections;

	wxTextCtrl *search;
	flat::Chips *origins, *phases, *kinds, *tags;
	std::vector<wxString> tag_names;
	flat::Button *similar;
	wxStaticText *count;
	FxGallery *gallery;

	flat::Film *film;
	wxStaticText *preview_title, *status;
	flat::Button *play, *add, *fill, *zoom, *reroll, *variants, *apply, *save, *apart;
	FxBoard *board;
	FxPlace place = FxPlace::In;
	int current = -1;               ///< Chosen layer
	wxScrolledWindow *params;
	wxStaticText *seed_label;

	wxStaticText *Label(wxWindow *parent, wxString const& text, bool strong = false) {
		auto label = new wxStaticText(parent, -1, text);
		label->SetForegroundColour(strong ? theme::Get().text : theme::Get().dim);
		if (strong) label->SetFont(label->GetFont().Bold());
		return label;
	}

	void Filter() {
		std::vector<FxItem const *> items;
		int origin = origins->GetSelection(), phase = phases->GetSelection(), kind = kinds->GetSelection();
		wxString words = search->GetValue().Lower();
		for (auto const& item : FxLibrary::Get().Items()) {
			if (origin == 1 && item->origin != FxItem::Original) continue;
			if (origin == 2 && item->origin != FxItem::Mine) continue;
			bool whole = item->phase == FxItem::Whole;
			if (phase == 1 && !whole) continue;
			if (phase > 1 && (whole || static_cast<int>(GetFxPlace(*item)) != phase - 2)) continue;
			if (kind > 0 && item->kind != kind - 1) continue;
			if (similar->IsActive() && !item->like.empty()) continue;
			bool ok = true;
			for (size_t i = 0; i < tag_names.size() && ok; ++i)
				if (tags->IsActive(i)) {
					if (i == tag_names.size() - 1)
						ok = item->mod;
					else
						ok = std::find(item->tags.begin(), item->tags.end(), from_wx(tag_names[i])) != item->tags.end();
				}
			if (ok && !words.empty()) {
				wxString text = FxItemName(*item) + " " + to_wx(item->source) + " " + to_wx(item->id);
				for (auto const& tag : item->tags) text += " " + to_wx(tag);
				ok = SpokenText(text).Find(words) > 0;
			}
			if (ok) items.push_back(item.get());
		}
		count->SetLabel(wxString::Format(_("%d effects"), static_cast<int>(items.size())));
		count->Refresh();
		gallery->SetItems(std::move(items));
	}

	Recipe Previewed() const {
		if (!trying) return recipe;
		Recipe r;
		r.seed = recipe.seed;
		r.fill = recipe.fill;
		r.layers.push_back({*trying, true, {}});
		return r;
	}

	bool IsHeavy(Recipe const& r) const {
		return std::any_of(r.layers.begin(), r.layers.end(), [](Layer const& l) { return l.enabled && l.item.heavy; });
	}

	void Changed() { delay.StartOnce(180); }

	void ShowPreview() {
		worker.Clear();
		auto r = Previewed();
		auto rows = r.Rows();
		preview_title->SetLabel(trying ? _("Trying: ") + FxItemName(*trying) : _("Preview"));
		add->Enable(trying != nullptr);
		variants->Enable(!rows.empty());
		save->Enable(!recipe.layers.empty());
		UpdateApply();
		if (rows.empty()) {
			film->Reset(0, 0, 1);
			film->SetText(_("Click on an effect to try it on your line"));
			status->SetLabel("");
			return;
		}
		if (IsHeavy(r) && !heavy_allowed) {
			film->Reset(0, 0, 1);
			film->SetText(_("This effect needs gigabytes of memory.\nClick here to preview it anyway."));
			film->on_click = [this] { heavy_allowed = true; film->on_click = nullptr; ShowPreview(); };
			return;
		}
		film->on_click = nullptr;

		auto scene = MakePreviewScene(c, trying ? trying : &recipe.layers.front().item);
		scene.rows = std::move(rows);
		song::FillBeats(c, scene.rows, scene.lines.empty() ? nullptr : this);
		scene.options.seed = r.seed;
		FxShot shot;
		SetPicture(c, scene, shot, film->GetClientSize(), zoom->IsActive());
		double length = FxLineEnd(scene.lines[0]) - FxLineStart(scene.lines[0]) + 1.2;
		shot.start = std::max(0., FxLineStart(scene.lines[0]) - .6);
		shot.end = shot.start + std::min(length, 8.);
		shot.count = std::clamp(static_cast<int>((shot.end - shot.start) * 15), 8, 100);
		film->Prepare();
		status->SetLabel(_("Generating..."));
		int count = shot.count;
		auto total = std::make_shared<int>(0);
		worker.Add(std::move(scene), std::move(shot), [=, this](FxEngine::Result const& result, double start, double end) {
			if (!result.ok) {
				film->Reset(0, 0, 1);
				film->SetText(_("This doesn't work with your line:") + "\n" + to_wx(result.error.substr(0, 300)));
				status->SetLabel(_("Error"));
				return;
			}
			film->SetText("");
			film->Reset(count, start, end - start);
			status->SetLabel(wxString::Format(_("%d generated lines"), static_cast<int>(result.lines.size())));
		}, [=, this](int index, std::shared_ptr<VideoFrame> frame, int ms) {
			film->SetFrame(index, frame);
			*total += ms;
			if (index == count - 1) {
				int average = *total / count;
				status->SetLabel(status->GetLabel().BeforeFirst('|').Trim() + " | " + (average > 60 ? _("Slow when played") : _("Plays smoothly")));
				status->SetForegroundColour(average > 60 ? theme::Get().warn : theme::Get().dim);
				status->SetToolTip(average > 60 ? _("Too slow to play in real time. Use the smooth preview of the video or a lower amount.") : wxString());
			}
		});
	}

	void UpdateApply() {
		int lines = static_cast<int>(GetFxLines(c).size());
		apply->SetLabel(lines ? wxString::Format(_("Use for %d selected lines"), lines) : _("Select some lines first"));
		apply->Enable(lines > 0 && !Previewed().Rows().empty());
	}

	void Add(FxItem const& item) {
		auto& layers = recipe.layers;
		auto added = item; // May be one of those which are removed
		std::erase_if(layers, [&](Layer const& l) { return l.item.id == added.id || FxCollide(added, l.item); });
		layers.push_back({added, true, FindFxParams(added.rows)});
		current = static_cast<int>(layers.size()) - 1;
		place = GetFxPlace(added);
		trying = nullptr;
		LayersChanged(true);
	}

	/// Use the pieces of a complete effect instead of it
	void TakeApart(FxItem const& item) {
		auto pieces = FxRecipe::Read(item.recipe).pieces;
		std::vector<Layer> parts;
		for (auto const& piece : pieces) {
			auto part = piece.Item();
			if (!part) continue;
			Layer layer{*part, true, {}};
			layer.item.rows = piece.Rows();
			layer.params = FindFxParams(layer.item.rows);
			parts.push_back(std::move(layer));
		}
		if (parts.empty()) return;
		auto& layers = recipe.layers;
		auto id = item.id;
		std::erase_if(layers, [&](Layer const& l) {
			return l.item.id == id || std::any_of(parts.begin(), parts.end(), [&](Layer const& part) { return part.item.id == l.item.id || FxCollide(part.item, l.item); });
		});
		current = static_cast<int>(layers.size());
		place = GetFxPlace(parts.front().item);
		layers.insert(layers.end(), parts.begin(), parts.end());
		trying = nullptr;
		LayersChanged(true);
	}

	void ShowBoard() {
		std::vector<FxBoard::Piece> pieces;
		bool taken[4] = {};
		for (size_t i = 0; i < recipe.layers.size(); ++i) {
			auto const& layer = recipe.layers[i];
			FxBoard::Piece shown;
			shown.id = static_cast<int>(i);
			shown.place = GetFxPlace(layer.item);
			shown.length = std::max(1, GetFxLength(layer.item));
			shown.name = FxItemTitle(layer.item);
			shown.enabled = layer.enabled;
			shown.trouble = layer.item.phase != FxItem::Whole && layer.item.quality < 2;
			board->Fit(shown, taken);
			pieces.push_back(std::move(shown));
		}
		board->Set(std::move(pieces), place, current);
		apart->Enable(current >= 0 && current < static_cast<int>(recipe.layers.size()) && IsDivisible(recipe.layers[current].item));
	}

	static bool IsDivisible(FxItem const& item) { return item.phase == FxItem::Whole && !item.recipe.empty(); }

	void ChoosePlace(FxPlace chosen, int id) {
		place = chosen;
		current = id;
		if (id < 0) {
			phases->SetSelection(static_cast<int>(place) + 2);
			Filter();
		}
		LayersChanged(false);
	}

	void RemoveLayer(int id) {
		if (id < 0 || id >= static_cast<int>(recipe.layers.size())) return;
		place = GetFxPlace(recipe.layers[id].item);
		recipe.layers.erase(recipe.layers.begin() + id);
		current = -1;
		LayersChanged(true);
	}

	void LayerMenu(int id, wxPoint pos) {
		auto& layer = recipe.layers[id];
		wxMenu menu;
		menu.Append(1, layer.enabled ? _("Switch off") : _("Switch on"));
		if (IsDivisible(layer.item)) menu.Append(2, _("Take apart"));
		menu.Append(3, _("Remove"));
		switch (board->GetPopupMenuSelectionFromUser(menu, pos)) {
			case 1: layer.enabled = !layer.enabled; LayersChanged(true); break;
			case 2: TakeApart(FxItem(layer.item)); break;
			case 3: RemoveLayer(id); break;
		}
	}

	void LayersChanged(bool effect) {
		ShowBoard();
		ShowParams();
		Layout();
		if (effect || trying) {
			trying = nullptr;
			Changed();
		}
	}

	void ShowParams() {
		params->Freeze();
		params->DestroyChildren();
		auto sizer = new wxBoxSizer(wxVERTICAL);
		if (current >= 0 && current < static_cast<int>(recipe.layers.size())) {
			size_t n = current;
			auto& layer = recipe.layers[n];
			auto colours = new wxFlexGridSizer(2, FromDIP(2), FromDIP(8));
			colours->AddGrowableCol(0, 1);
			colours->AddGrowableCol(1, 1);
			for (size_t i = 0; i < layer.params.size(); ++i) {
				auto const& param = layer.params[i];
				if (param.type == FxParam::COLOUR) {
					if (colours->GetItemCount() < 16)
						colours->Add(new flat::Swatch(params, ParamName(param), param.new_colour, [=, this](std::string value) {
							recipe.layers[n].params[i].new_colour = std::move(value);
							Changed();
						}), wxSizerFlags().Expand());
				}
				else {
					bool offset = param.type == FxParam::OFFSET;
					sizer->Add(new flat::Slider(params, ParamName(param), param.value, param.minimum, param.maximum, offset ? 0 : 100, offset ? 10 : 5,
						offset ? " ms" : "%", [=, this](double value) {
							recipe.layers[n].params[i].value = value;
							Changed();
						}), wxSizerFlags().Expand());
				}
			}
			sizer->Insert(0, colours, wxSizerFlags().Expand().Border(wxBOTTOM, FromDIP(6)));
			if (layer.params.empty()) sizer->Add(Label(params, _("This effect has nothing to adjust")));
			if (layer.item.phase != FxItem::Whole && layer.item.quality < 2)
				sizer->Add(Label(params, _("This piece doesn't fit smoothly to the others")));
			if (!layer.item.note.empty()) sizer->Add(Label(params, wxString::Format(_("Note: %s"), to_wx(layer.item.note))));
		}
		else
			sizer->Add(Label(params, _("Double-click effects on the left to put them together")));
		params->SetSizer(sizer);
		params->FitInside();
		params->Layout();
		params->Thaw();
	}

	void SetSeed(int seed) {
		recipe.seed = seed;
		seed_label->SetLabel(wxString::Format(_("Random numbers: %d"), seed));
		Changed();
	}

	void Apply() {
		auto lines = GetFxLines(c);
		if (lines.empty()) return;
		worker.Clear();
		auto r = Previewed();
		auto result = ApplyFx(c, lines, r.Rows(), r.seed, this);
		if (result.ok)
			status->SetLabel(wxString::Format(_("Done: %d lines became %d. Ctrl+Z takes it back."), static_cast<int>(result.source_lines), static_cast<int>(result.generated)));
		else if (!result.cancelled)
			wxMessageBox(to_wx(result.error), _("The effect could not be generated"), wxOK | wxICON_ERROR | wxCENTER, this);
		UpdateApply();
		if (result.ok) CheckFxMeetings(c, this, true);
	}

	void Save() {
		if (recipe.layers.empty()) return;
		wxTextEntryDialog dialog(this, _("Name of your effect:"), _("Save effect"), FxItemName(recipe.layers.front().item));
		if (dialog.ShowModal() != wxID_OK || dialog.GetValue().Strip().empty()) return;
		FxItem item = recipe.layers.front().item;
		// It can be taken apart again if nothing was adjusted
		FxRecipe pieces;
		bool plain = recipe.fill;
		for (auto const& layer : recipe.layers) {
			auto known = FxLibrary::Get().Find(layer.item.id);
			auto rows = ApplyFxParams(layer.item.rows, layer.params);
			plain = plain && layer.enabled && known && known->origin != FxItem::Mine && known->phase != FxItem::Whole &&
				std::equal(rows.begin(), rows.end(), known->rows.begin(), known->rows.end(), [](FxRow const& a, FxRow const& b) { return a.effect == b.effect && a.text == b.text; });
			FxPiece piece;
			piece.id = layer.item.id;
			pieces.pieces.push_back(std::move(piece));
		}
		item.recipe = "";
		if (recipe.layers.size() > 1) {
			if (plain) item.recipe = pieces.Write();
			item.phase = FxItem::Whole;
			item.places = "iso";
			for (auto const& layer : recipe.layers) {
				item.kind = std::max(item.kind, layer.item.kind);
				item.mod = item.mod || layer.item.mod;
				item.random = item.random || layer.item.random;
				for (auto const& tag : layer.item.tags)
					if (std::find(item.tags.begin(), item.tags.end(), tag) == item.tags.end()) item.tags.push_back(tag);
			}
			item.rows = recipe.Rows();
		}
		else
			item.rows = ApplyFxParams(item.rows, recipe.layers.front().params);
		item.title = from_wx(dialog.GetValue().Strip());
		item.source = item.note = item.like = "";
		item.index = item.count = item.used = 1;
		auto saved = FxLibrary::Get().SaveMine(std::move(item));

		// Make the pictures for the gallery
		auto pictures = std::make_shared<std::vector<std::shared_ptr<VideoFrame>>>();
		saver.Add(fx_strip::MakeScene(*saved), fx_strip::MakeShot(), nullptr, [=, this, id = saved->id](int, std::shared_ptr<VideoFrame> frame, int) {
			pictures->push_back(std::move(frame));
			if (pictures->size() < static_cast<size_t>(fx_strip::frames)) return;
			auto data = fx_strip::Join(*pictures);
			std::ofstream(FxLibrary::StripFile(id), std::ios::binary).write(data.data(), data.size());
			gallery->Forget(id);
		});
		origins->SetSelection(2);
		phases->SetSelection(0);
		kinds->SetSelection(0);
		Filter();
	}

	void Menu(FxItem const& item, wxPoint pos) {
		wxMenu menu;
		menu.Append(1, _("Add to the combination"));
		if (IsDivisible(item)) menu.Append(4, _("Add its pieces"));
		menu.Append(2, _("Copy the template lines"));
		if (item.origin == FxItem::Mine) menu.Append(3, _("Delete"));
		switch (gallery->GetPopupMenuSelectionFromUser(menu, pos)) {
			case 1: Add(item); break;
			case 4: TakeApart(FxItem(item)); break;
			case 2: {
				auto lines = GetFxLines(c);
				std::string text, style = lines.empty() ? "Default" : lines[0]->Style.get();
				for (auto const& row : item.rows) text += (text.empty() ? "" : "\n") + row.ToAss(style);
				SetClipboard(text);
				status->SetLabel(_("Copied. Paste it into the list of lines."));
				break;
			}
			case 3:
				if (wxMessageBox(wxString::Format(_("Delete \"%s\" from your effects?"), FxItemName(item)), _("Delete effect"), wxYES_NO | wxICON_QUESTION | wxCENTER, this) != wxYES) break;
				if (trying == &item) { trying = nullptr; Changed(); }
				FxLibrary::Get().RemoveMine(std::string(item.id));
				Filter();
				break;
		}
	}

	/// Offer the templates which the style of the selected line has already
	void LoadFileRows() {
		auto lines = GetFxLines(c);
		if (lines.empty()) return;
		auto rows = GetFileRows(c, lines[0]->Style);
		if (std::none_of(rows.begin(), rows.end(), [](FxRow const& r) { return !r.code; })) return;
		file_item = FxItem{};
		file_item.id = "file";
		file_item.phase = FxItem::Whole;
		file_item.places = "iso";
		file_item.title = from_wx(_("Templates of this file"));
		file_item.rows = std::move(rows);
		recipe.layers.push_back({file_item, true, FindFxParams(file_item.rows)});
		current = 0;
	}

public:
	FxStudioDialog(agi::Context *c)
	: wxDialog(c->parent, -1, _("FX Studio"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX)
	, c(c)
	, delay(this, 1001)
	, filter_delay(this, 1002)
	{
		wxBusyCursor busy;
		SetIcons(GETICONS(fx_library));
		theme::Apply(this);
		auto const& p = theme::Get();
		using flat::Button;

		// Left side: the library
		auto left = new wxBoxSizer(wxVERTICAL);
		auto top = new wxBoxSizer(wxHORIZONTAL);
		search = new wxTextCtrl(this, -1, "", wxDefaultPosition, FromDIP(wxSize(200, -1)), wxBORDER_SIMPLE);
		search->SetHint(_("Search"));
		search->SetBackgroundColour(p.window);
		search->SetForegroundColour(p.text);
		origins = new flat::Chips(this, {_("Everything"), _("New ones"), _("Mine")}, false, [this] { Filter(); });
		origins->SetMinSize(wxSize(FromDIP(220), FromDIP(26)));
		similar = new Button(this, _("Hide similar"), Button::GHOST, {}, _("Hide effects which only differ in their numbers from another one"));
		similar->SetActive(true);
		similar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { similar->SetActive(!similar->IsActive()); Filter(); });
		// Always the same size, so that nothing moves when the number changes
		count = new wxStaticText(this, -1, wxString::Format(_("%d effects"), 99999), wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT | wxST_NO_AUTORESIZE);
		count->SetForegroundColour(p.dim);
		count->SetMinSize(count->GetBestSize());
		top->Add(search, wxSizerFlags().Center());
		top->Add(origins, wxSizerFlags().Center().Border(wxLEFT, FromDIP(12)));
		top->AddStretchSpacer();
		top->Add(similar, wxSizerFlags().Center());
		top->Add(count, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));

		phases = new flat::Chips(this, {_("All"), _("Complete"), FxPlaceName(FxPlace::In), FxPlaceName(FxPlace::Sing), FxPlaceName(FxPlace::Out), FxPlaceName(FxPlace::Line), FxPlaceName(FxPlace::Extra)}, false, [this] { Filter(); });
		kinds = new flat::Chips(this, {_("All"), _("Characters"), _("Shapes"), _("Particles"), _("Images")}, false, [this] { Filter(); });
		for (auto name : {"模糊", "淡入淡出", "缩放", "移动", "旋转", "变色", "发光", "抖动", "曲线", "渐变", "裁剪", "频闪", "变形"})
			tag_names.push_back(wxString::FromUTF8(name));
		tag_names.push_back(_("Needs MOD"));
		tags = new flat::Chips(this, tag_names, true, [this] { Filter(); });
		auto chips = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
		chips->AddGrowableCol(1, 1);
		for (auto [label, control] : {std::pair{_("Phase"), phases}, {_("Kind"), kinds}, {_("Contains"), tags}}) {
			chips->Add(Label(this, label), wxSizerFlags().Border(wxTOP, FromDIP(5)));
			chips->Add(control, wxSizerFlags().Expand());
		}

		gallery = new FxGallery(this);
		gallery->on_select = [this](FxItem const& item) { trying = &item; heavy_allowed = false; Changed(); };
		gallery->on_activate = [this](FxItem const& item) { Add(item); };
		gallery->on_menu = [this](FxItem const& item, wxPoint pos) { Menu(item, pos); };
		left->Add(top, wxSizerFlags().Expand());
		left->Add(chips, wxSizerFlags().Expand().Border(wxTOP | wxBOTTOM, FromDIP(10)));
		auto gallery_bar = new flat::ScrollBar(this);
		gallery_bar->Follow(gallery);
		auto gallery_sizer = new wxBoxSizer(wxHORIZONTAL);
		gallery_sizer->Add(gallery, wxSizerFlags(1).Expand());
		gallery_sizer->Add(gallery_bar, wxSizerFlags().Expand());
		left->Add(gallery_sizer, wxSizerFlags(1).Expand());

		// Right side: preview and settings
		auto right = new wxBoxSizer(wxVERTICAL);
		auto head = new wxBoxSizer(wxHORIZONTAL);
		preview_title = new wxStaticText(this, -1, _("Preview"), wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
		preview_title->SetForegroundColour(p.text);
		preview_title->SetFont(GetFont().Bold());
		add = new Button(this, _("Add"), Button::NORMAL, GETBUNDLE(fx_apply, 18), _("Add the effect to the combination. Double-clicking on it does the same."));
		add->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { if (trying) Add(*trying); });
		head->Add(preview_title, wxSizerFlags(1).Center());
		head->Add(add, wxSizerFlags().Center());
		film = new flat::Film(this, FromDIP(wxSize(432, 243)));

		auto bar = new wxBoxSizer(wxHORIZONTAL);
		play = new Button(this, _("Pause"), Button::GHOST);
		play->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { film->SetPlaying(!film->IsPlaying()); play->SetLabel(film->IsPlaying() ? _("Pause") : _("Play")); });
		fill = new Button(this, _("Fill gaps with text"), Button::GHOST, {}, _("Show the plain text in those phases of the line for which there is no text effect"));
		fill->SetActive(true);
		fill->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { recipe.fill = !recipe.fill; fill->SetActive(recipe.fill); Changed(); });
		zoom = new Button(this, _("Zoom in"), Button::GHOST, {}, _("Show the text as large as possible"));
		zoom->SetActive(true);
		zoom->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { zoom->SetActive(!zoom->IsActive()); Changed(); });
		status = new wxStaticText(this, -1, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE | wxALIGN_RIGHT);
		status->SetForegroundColour(p.dim);
		bar->Add(play, wxSizerFlags().Center());
		bar->Add(fill, wxSizerFlags().Center().Border(wxLEFT, FromDIP(4)));
		bar->Add(zoom, wxSizerFlags().Center().Border(wxLEFT, FromDIP(4)));
		bar->Add(status, wxSizerFlags(1).Center().Border(wxLEFT, FromDIP(8)));

		board = new FxBoard(this, film->GetMinSize().x);
		board->on_select = [this](FxPlace chosen, int id) { CallAfter([=, this] { ChoosePlace(chosen, id); }); };
		board->on_remove = [this](int id) { CallAfter([=, this] { RemoveLayer(id); }); };
		board->on_menu = [this](int id, wxPoint pos) { LayerMenu(id, pos); };
		apart = new Button(this, _("Take apart"), Button::GHOST, GETBUNDLE(easy_puzzle, 18), _("Replace the complete effect with its pieces, so that you can change them"));
		apart->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			if (current >= 0 && current < static_cast<int>(recipe.layers.size())) TakeApart(FxItem(recipe.layers[current].item));
		});
		params = new wxScrolledWindow(this, -1, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxBORDER_NONE);
		params->SetScrollRate(0, FromDIP(14));
		theme::Apply(params);

		auto random = new wxBoxSizer(wxHORIZONTAL);
		seed_label = Label(this, wxString::Format(_("Random numbers: %d"), 99999));
		reroll = new Button(this, _("Roll again"), Button::NORMAL, {}, _("Use other random numbers"));
		reroll->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { SetSeed(RandomSeed()); });
		variants = new Button(this, _("Nine variants"), Button::NORMAL, GETBUNDLE(fx_variants, 18), _("Compare nine versions and lock the one you like"));
		variants->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ShowVariants(); });
		random->Add(seed_label, wxSizerFlags(1).Center());
		random->Add(reroll, wxSizerFlags().Center());
		random->Add(variants, wxSizerFlags().Center().Border(wxLEFT, FromDIP(6)));

		auto buttons = new wxBoxSizer(wxHORIZONTAL);
		save = new Button(this, _("Save as mine"), Button::NORMAL);
		save->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Save(); });
		apply = new Button(this, "", Button::PRIMARY, GETBUNDLE(fx_apply, 18));
		apply->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Apply(); });
		buttons->Add(save, wxSizerFlags().Center());
		buttons->Add(apply, wxSizerFlags(1).Center().Border(wxLEFT, FromDIP(8)));

		right->Add(head, wxSizerFlags().Expand());
		right->Add(film, wxSizerFlags().Border(wxTOP, FromDIP(6)));
		right->Add(bar, wxSizerFlags().Expand().Border(wxTOP, FromDIP(4)));
		auto combination = new wxBoxSizer(wxHORIZONTAL);
		combination->Add(Label(this, _("Puzzle"), true), wxSizerFlags(1).Center());
		combination->Add(apart, wxSizerFlags().Center());
		right->Add(combination, wxSizerFlags().Expand().Border(wxTOP, FromDIP(4)));
		right->Add(board, wxSizerFlags().Expand().Border(wxTOP, FromDIP(4)));
		right->Add(Label(this, _("Settings of the selected effect"), true), wxSizerFlags().Border(wxTOP, FromDIP(10)));
		auto params_bar = new flat::ScrollBar(this);
		params_bar->Follow(params);
		auto params_sizer = new wxBoxSizer(wxHORIZONTAL);
		params_sizer->Add(params, wxSizerFlags(1).Expand());
		params_sizer->Add(params_bar, wxSizerFlags().Expand());
		right->Add(params_sizer, wxSizerFlags(1).Expand().Border(wxTOP, FromDIP(6)));
		right->Add(random, wxSizerFlags().Expand().Border(wxTOP, FromDIP(8)));
		right->Add(buttons, wxSizerFlags().Expand().Border(wxTOP, FromDIP(8)));

		auto sizer = new wxBoxSizer(wxHORIZONTAL);
		sizer->Add(left, wxSizerFlags(1).Expand().Border(wxALL, FromDIP(14)));
		sizer->Add(right, wxSizerFlags().Expand().Border(wxTOP | wxBOTTOM | wxRIGHT, FromDIP(14)));
		SetSizer(sizer);
		SetMinClientSize(FromDIP(wxSize(900, 620)));
		SetClientSize(FromDIP(wxSize(1240, 780)));
		CentreOnParent();
		persist = std::make_unique<PersistLocation>(this, "Tool/FX Studio", true);

		Bind(wxEVT_TIMER, [this](wxTimerEvent&) { ShowPreview(); }, 1001);
		Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Filter(); }, 1002);
		search->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { filter_delay.StartOnce(200); });
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) { if (evt.GetKeyCode() == WXK_ESCAPE) Close(); else evt.Skip(); });
		connections.push_back(c->selectionController->AddSelectionListener([this] { UpdateApply(); }));
		connections.push_back(c->selectionController->AddActiveLineListener([this](AssDialogue *) { Changed(); }));

		LoadFileRows();
		ShowBoard();
		recipe.seed = RandomSeed();
		SetSeed(recipe.seed);
		ShowParams();
		Filter();
		Layout();
	}

	~FxStudioDialog() {
		worker.Clear();
		saver.Clear();
	}

	/// Show an effect which was found somewhere else
	void Try(std::string const& id) {
		auto item = FxLibrary::Get().Find(id);
		if (!item) return;
		search->ChangeValue(FxItemName(*item));
		origins->SetSelection(0);
		phases->SetSelection(0);
		kinds->SetSelection(0);
		for (size_t i = 0; i < tag_names.size(); ++i) tags->SetActive(i, false);
		similar->SetActive(false);
		Filter();
		gallery->Select(id);
		trying = item;
		heavy_allowed = false;
		Changed();
	}

	void ShowVariants() {
		auto r = Previewed();
		if (r.Rows().empty()) return;
		for (auto& layer : r.layers)
			if (layer.params.empty()) layer.params = FindFxParams(layer.item.rows);
		worker.Clear();
		auto scene = MakePreviewScene(c, &r.layers.front().item);
		VariantsDialog dialog(this, c, r, scene);
		if (dialog.ShowModal() == wxID_OK) {
			recipe = dialog.GetResult();
			trying = nullptr;
			current = 0;
			ShowBoard();
			ShowParams();
			Layout();
			SetSeed(recipe.seed);
		}
		else
			Changed();
	}
};
}

void ShowFxStudio(agi::Context *c, std::string const& effect) {
	c->dialog->Show<FxStudioDialog>(c);
	if (effect.empty()) return;
	if (auto dialog = c->dialog->Get<FxStudioDialog>())
		dialog->CallAfter([=] { dialog->Try(effect); });
}

void ShowFxVariants(agi::Context *c) {
	c->dialog->Show<FxStudioDialog>(c);
	if (auto dialog = c->dialog->Get<FxStudioDialog>())
		dialog->CallAfter([=] { dialog->ShowVariants(); });
}
