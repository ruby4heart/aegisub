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
/// @file dialog_fx_mask.cpp
/// @brief Covers burned-in subtitles with a piece of a clean frame

#include "ass_dialogue.h"
#include "ass_file.h"
#include "async_video_provider.h"
#include "compat.h"
#include "dialogs.h"
#include "fx_apply.h"
#include "fx_images.h"
#include "fx_widgets.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "project.h"
#include "selection_controller.h"
#include "theme.h"
#include "video_controller.h"
#include "video_frame.h"

#include <libaegisub/format.h>
#include <libaegisub/fs.h>
#include <libaegisub/path.h>

#include <algorithm>
#include <cmath>
#include <wx/dcbuffer.h>
#include <wx/dialog.h>
#include <wx/image.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/utils.h>

namespace {
/// Shows the frame and lets the user draw a rectangle on it
class MaskCanvas final : public wxWindow {
	wxBitmap shown;
	wxImage scaled;
	double scale = 1;
	wxPoint anchor;
	enum { NOTHING, DRAWING, MOVING, RESIZING } action = NOTHING;
	wxRect old;
	int edges = 0; ///< 1 left, 2 right, 4 top, 8 bottom

	wxPoint ToVideo(wxPoint p) const {
		return wxPoint(std::clamp(static_cast<int>(std::lround(p.x / scale)), 0, frame.GetWidth()), std::clamp(static_cast<int>(std::lround(p.y / scale)), 0, frame.GetHeight()));
	}
	wxRect Screen() const {
		return wxRect(wxPoint(std::lround(rect.x * scale), std::lround(rect.y * scale)), wxPoint(std::lround((rect.x + rect.width) * scale) - 1, std::lround((rect.y + rect.height) * scale) - 1));
	}

	int EdgesAt(wxPoint p) const {
		if (rect.IsEmpty()) return 0;
		auto r = Screen();
		int reach = FromDIP(6);
		if (!wxRect(r).Inflate(reach).Contains(p)) return 0;
		return (std::abs(p.x - r.x) < reach ? 1 : std::abs(p.x - r.GetRight()) < reach ? 2 : 0) |
			(std::abs(p.y - r.y) < reach ? 4 : std::abs(p.y - r.GetBottom()) < reach ? 8 : 0);
	}

	void Mouse(wxMouseEvent& evt) {
		auto pos = evt.GetPosition();
		if (evt.LeftDown()) {
			edges = EdgesAt(pos);
			old = rect;
			anchor = ToVideo(pos);
			action = edges ? RESIZING : Screen().Contains(pos) && !rect.IsEmpty() ? MOVING : DRAWING;
			if (action == DRAWING) rect = wxRect();
			CaptureMouse();
		}
		else if (evt.Dragging() && action != NOTHING) {
			auto now = ToVideo(pos);
			if (action == DRAWING)
				rect = wxRect(std::min(anchor.x, now.x), std::min(anchor.y, now.y), std::abs(now.x - anchor.x), std::abs(now.y - anchor.y));
			else if (action == MOVING) {
				rect.x = std::clamp(old.x + now.x - anchor.x, 0, frame.GetWidth() - old.width);
				rect.y = std::clamp(old.y + now.y - anchor.y, 0, frame.GetHeight() - old.height);
			}
			else {
				int x1 = old.x, x2 = old.x + old.width, y1 = old.y, y2 = old.y + old.height;
				if (edges & 1) x1 = std::min(now.x, x2 - 4);
				if (edges & 2) x2 = std::max(now.x, x1 + 4);
				if (edges & 4) y1 = std::min(now.y, y2 - 4);
				if (edges & 8) y2 = std::max(now.y, y1 + 4);
				rect = wxRect(x1, y1, x2 - x1, y2 - y1);
			}
			Update();
		}
		else if (evt.LeftUp() && action != NOTHING) {
			if (HasCapture()) ReleaseMouse();
			action = NOTHING;
			if (rect.width < 4 || rect.height < 4) rect = wxRect();
			Update();
			on_rect();
		}
		else if (evt.Moving()) {
			int e = EdgesAt(pos);
			SetCursor(wxCursor(e == 5 || e == 10 ? wxCURSOR_SIZENWSE : e == 6 || e == 9 ? wxCURSOR_SIZENESW : e & 3 ? wxCURSOR_SIZEWE : e & 12 ? wxCURSOR_SIZENS :
				!rect.IsEmpty() && Screen().Contains(pos) ? wxCURSOR_SIZING : wxCURSOR_CROSS));
		}
	}

public:
	wxImage frame;  ///< Frame with the subtitles
	wxImage patch;  ///< Clean frame
	wxRect rect;    ///< In pixels of the video
	int feather = 6;
	std::function<void()> on_rect;

	MaskCanvas(wxWindow *parent, wxImage image, wxSize area) : wxWindow(parent, -1), frame(std::move(image)) {
		SetBackgroundStyle(wxBG_STYLE_PAINT);
		scale = std::min(static_cast<double>(area.x) / frame.GetWidth(), static_cast<double>(area.y) / frame.GetHeight());
		wxSize size(frame.GetWidth() * scale, frame.GetHeight() * scale);
		SetMinSize(size);
		SetSize(size);
		scaled = frame.Scale(size.x, size.y, wxIMAGE_QUALITY_BILINEAR);
		for (auto type : {wxEVT_LEFT_DOWN, wxEVT_LEFT_UP, wxEVT_MOTION}) Bind(type, &MaskCanvas::Mouse, this);
		Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) { action = NOTHING; });
		Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
			auto const& p = theme::Get();
			wxAutoBufferedPaintDC dc(this);
			dc.DrawBitmap(shown, 0, 0);
			if (rect.IsEmpty()) {
				wxString text = _("Draw a rectangle around the subtitles you want to cover");
				wxSize extent = dc.GetTextExtent(text);
				wxRect box((GetClientSize().x - extent.x) / 2 - 12, 14, extent.x + 24, extent.y + 12);
				flat::Round(dc, box, 6, p.panel);
				dc.SetTextForeground(p.text);
				dc.DrawText(text, box.x + 12, box.y + 6);
				return;
			}
			auto r = Screen();
			dc.SetBrush(*wxTRANSPARENT_BRUSH);
			dc.SetPen(wxPen(p.accent, FromDIP(1) + 1, wxPENSTYLE_SHORT_DASH));
			dc.DrawRectangle(r);
			dc.SetPen(*wxTRANSPARENT_PEN);
			dc.SetBrush(wxBrush(p.accent));
			int s = FromDIP(3);
			for (int x : {r.x, r.x + r.width / 2, r.GetRight()})
				for (int y : {r.y, r.y + r.height / 2, r.GetBottom()})
					if (x != r.x + r.width / 2 || y != r.y + r.height / 2) dc.DrawRectangle(x - s, y - s, 2 * s + 1, 2 * s + 1);
		});
		Update();
	}

	/// The part of the clean frame with soft edges
	wxImage Cut() const {
		auto image = patch.GetSubImage(rect);
		image.InitAlpha();
		for (int y = 0; y < rect.height; ++y)
			for (int x = 0; x < rect.width; ++x) {
				// No soft edge where the rectangle touches the border of the video
				int d = feather;
				if (rect.x > 0) d = std::min(d, x + 1);
				if (rect.y > 0) d = std::min(d, y + 1);
				if (rect.GetRight() < frame.GetWidth() - 1) d = std::min(d, rect.width - x);
				if (rect.GetBottom() < frame.GetHeight() - 1) d = std::min(d, rect.height - y);
				image.SetAlpha(x, y, feather ? static_cast<unsigned char>(255. * d / feather) : 255);
			}
		return image;
	}

	void Update() {
		wxImage image = scaled.Copy();
		if (!rect.IsEmpty() && patch.IsOk() && action != DRAWING) {
			auto r = Screen();
			auto cut = Cut().Scale(std::max(1, r.width), std::max(1, r.height), wxIMAGE_QUALITY_BILINEAR);
			image.Paste(cut, r.x, r.y, wxIMAGE_ALPHA_BLEND_COMPOSE);
		}
		shown = wxBitmap(image);
		Refresh(false);
	}
};

class MaskDialog final : public wxDialog {
	agi::Context *c;
	std::vector<AssDialogue *> lines;
	int current, source;
	MaskCanvas *canvas;
	wxStaticText *info;
	flat::Button *ok;

	wxImage Frame(int n) {
		return GetImage(*c->project->VideoProvider()->GetFrame(n, c->videoController->TimeAtFrame(n) / 1000., true));
	}

	void SetSource(int n) {
		source = std::clamp(n, 0, c->project->VideoProvider()->GetFrameCount() - 1);
		wxBusyCursor busy;
		canvas->patch = Frame(source);
		canvas->Update();
		info->SetLabel(wxString::Format(_("Clean picture: frame %d (%+d)"), source, source - current));
	}

	/// Difference between the surroundings of the rectangle in two frames
	double Difference(wxImage const& a, wxImage const& b) const {
		auto r = canvas->rect;
		auto outer = wxRect(r).Inflate(14).Intersect(wxRect(a.GetSize()));
		double sum = 0;
		int count = 0;
		for (int y = outer.y; y <= outer.GetBottom(); y += 2)
			for (int x = outer.x; x <= outer.GetRight(); x += 2) {
				if (r.Contains(x, y)) continue;
				sum += std::abs(a.GetRed(x, y) - b.GetRed(x, y)) + std::abs(a.GetGreen(x, y) - b.GetGreen(x, y)) + std::abs(a.GetBlue(x, y) - b.GetBlue(x, y));
				++count;
			}
		return count ? sum / count : 0;
	}

	/// Look for a frame before or after the lines where the background is the same
	void FindSource() {
		if (canvas->rect.IsEmpty()) return;
		wxBusyCursor busy;
		int start = 1 << 30, end = 0, last = c->project->VideoProvider()->GetFrameCount() - 1;
		for (auto line : lines) {
			start = std::min(start, c->videoController->FrameAtTime(line->Start, agi::vfr::START));
			end = std::max(end, c->videoController->FrameAtTime(line->End, agi::vfr::END));
		}
		double best = 1e9;
		int found = source;
		for (int d : {1, 2, 3, 5, 8, 12, 18, 26})
			for (int n : {start - d, end + d}) {
				if (n < 0 || n > last) continue;
				double diff = Difference(canvas->frame, Frame(n)) + d * .05;
				if (diff < best) best = diff, found = n;
			}
		SetSource(found);
	}

	void Finish() {
		auto folder = c->path->Decode("?script");
		agi::fs::CreateDirectory(folder / "images");
		std::string name;
		for (int n = 1;; ++n) {
			name = agi::format("images/mask_%03d.png", n);
			if (!agi::fs::FileExists(folder / name)) break;
		}
		if (!canvas->Cut().SaveFile((folder / name).wstring(), wxBITMAP_TYPE_PNG)) {
			wxMessageBox(_("The image could not be saved."), _("Error"), wxOK | wxICON_ERROR | wxCENTER, this);
			return;
		}

		int res_x, res_y;
		c->ass->GetResolution(res_x, res_y);
		double sx = static_cast<double>(res_x) / canvas->frame.GetWidth(), sy = static_cast<double>(res_y) / canvas->frame.GetHeight();
		auto r = canvas->rect;
		// The renderer draws images one to one in the pixels of the video, two
		// pixels too low. Drawings are in 1/8 pixels to be exact in any case.
		auto text = agi::format("{\\an7\\pos(%g,%g)\\bord0\\shad0\\fscx100\\fscy100\\frz0\\1img(%s,0,-2)\\p4}m 0 0 l %d 0 %d %d 0 %d",
			r.x * sx, r.y * sy, name, std::lround(r.width * sx * 8), std::lround(r.width * sx * 8), std::lround(r.height * sy * 8), std::lround(r.height * sy * 8));
		for (auto line : lines) {
			auto mask = new AssDialogue;
			mask->Layer = line->Layer;
			mask->Start = line->Start;
			mask->End = line->End;
			mask->Style = line->Style;
			mask->Actor = "fx mask";
			mask->Text = text;
			// In front of the line in the file means behind it in the picture
			c->ass->Events.insert(c->ass->iterator_to(*line), *mask);
		}
		c->ass->Commit(_("cover burned-in subtitles"), AssFile::COMMIT_DIAG_ADDREM);
		EndModal(wxID_OK);
	}

public:
	MaskDialog(agi::Context *c)
	: wxDialog(c->parent, -1, _("Cover burned-in subtitles"))
	, c(c)
	, lines(GetFxLines(c))
	, current(c->videoController->GetFrameN())
	, source(current)
	{
		theme::Apply(this);
		auto const& p = theme::Get();
		// Use a frame in the middle of the line if the video is somewhere else
		if (!lines.empty()) {
			int time = c->videoController->TimeAtFrame(current);
			if (time < lines[0]->Start || time >= lines[0]->End)
				current = source = std::clamp(c->videoController->FrameAtTime((lines[0]->Start + lines[0]->End) / 2), 0, c->project->VideoProvider()->GetFrameCount() - 1);
		}

		wxSize area = wxGetClientDisplayRect().GetSize();
		area = wxSize(std::min(area.x - FromDIP(80), FromDIP(1100)), std::min(area.y - FromDIP(240), FromDIP(620)));
		canvas = new MaskCanvas(this, Frame(current), area);
		canvas->on_rect = [this] { ok->Enable(!canvas->rect.IsEmpty()); FindSource(); };

		info = new wxStaticText(this, -1, "", wxDefaultPosition, FromDIP(wxSize(210, -1)), wxST_NO_AUTORESIZE);
		info->SetForegroundColour(p.text);
		auto bar = new wxBoxSizer(wxHORIZONTAL);
		bar->Add(info, wxSizerFlags().Center());
		for (auto [label, step] : {std::pair{"-10", -10}, {"-1", -1}, {"+1", 1}, {"+10", 10}}) {
			auto button = new flat::Button(this, label, flat::Button::NORMAL, {}, _("Use another frame as clean picture"));
			button->Bind(wxEVT_BUTTON, [=, this](wxCommandEvent&) { SetSource(source + step); });
			bar->Add(button, wxSizerFlags().Center().Border(wxLEFT, FromDIP(4)));
		}
		auto find = new flat::Button(this, _("Find automatically"), flat::Button::NORMAL, {}, _("Look for a frame without the line but with the same background"));
		find->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { FindSource(); });
		bar->Add(find, wxSizerFlags().Center().Border(wxLEFT, FromDIP(4)));
		auto feather = new flat::Slider(this, _("Soft edge"), canvas->feather, 0, 40, 6, 1, " px", [this](double value) { canvas->feather = static_cast<int>(value); canvas->Update(); });
		feather->SetMinSize(FromDIP(wxSize(300, 28)));
		bar->Add(feather, wxSizerFlags(1).Center().Border(wxLEFT, FromDIP(16)));

		auto hint = new wxStaticText(this, -1, wxString::Format(_("The picture is shown during the %d selected lines and stored in the folder \"images\" next to the subtitles."), static_cast<int>(lines.size())));
		hint->SetForegroundColour(p.dim);
		auto buttons = new wxBoxSizer(wxHORIZONTAL);
		auto cancel = new flat::Button(this, _("Cancel"));
		cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
		ok = new flat::Button(this, _("Cover it"), flat::Button::PRIMARY, GETBUNDLE(fx_mask, 18));
		ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Finish(); });
		ok->Enable(false);
		buttons->Add(hint, wxSizerFlags(1).Center());
		buttons->Add(cancel, wxSizerFlags().Center());
		buttons->Add(ok, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));

		auto sizer = new wxBoxSizer(wxVERTICAL);
		sizer->Add(canvas, wxSizerFlags().Center().Border(wxALL, FromDIP(12)));
		sizer->Add(bar, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, FromDIP(12)));
		sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(12)));
		SetSizerAndFit(sizer);
		CentreOnParent();
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) { if (evt.GetKeyCode() == WXK_ESCAPE) EndModal(wxID_CANCEL); else evt.Skip(); });
		SetSource(source);
	}
};
}

void ShowFxMaskDialog(agi::Context *c) {
	if (GetFxLines(c).empty()) {
		wxMessageBox(_("Select the lines which are shown at the same time as the burned-in subtitles first."), _("Cover burned-in subtitles"), wxOK | wxICON_INFORMATION | wxCENTER, c->parent);
		return;
	}
	if (!HasScriptFolder(c)) return;
	c->videoController->Stop();
	MaskDialog(c).ShowModal();
}
