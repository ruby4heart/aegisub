// Copyright (c) 2005, Rodrigo Braz Monteiro, Niels Martin Hansen
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
//   * Redistributions of source code must retain the above copyright notice,
//     this list of conditions and the following disclaimer.
//   * Redistributions in binary form must reproduce the above copyright notice,
//     this list of conditions and the following disclaimer in the documentation
//     and/or other materials provided with the distribution.
//   * Neither the name of the Aegisub Group nor the names of its contributors
//     may be used to endorse or promote products derived from this software
//     without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
// Aegisub Project http://www.aegisub.org/

#include "audio_box.h"

#include "include/aegisub/context.h"
#include "include/aegisub/toolbar.h"

#include "audio_controller.h"
#include "audio_display.h"
#include "audio_karaoke.h"
#include "audio_timing.h"
#include "options.h"
#include "fx_widgets.h"
#include "libresrc/libresrc.h"
#include "theme.h"
#include "project.h"
#include "toggle_bitmap.h"
#include "utils.h"

#include <cmath>
#include <wx/panel.h>
#include <wx/slider.h>
#include <wx/scrolbar.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/string.h>

wxWindow *AudioBox::Level::Window() const { return slider ? static_cast<wxWindow *>(slider) : fader; }
// The sliders of the system count from the top
int AudioBox::Level::GetValue() const { return slider ? -slider->GetValue() : fader->GetValue(); }
void AudioBox::Level::SetValue(int value) { slider ? slider->SetValue(-value) : fader->SetValue(value); }

AudioBox::Level AudioBox::MakeLevel(int value, int minimum, int maximum, wxBitmapBundle const& icon, wxString const& tip, void (AudioBox::*on_change)(int)) {
	Level level;
	if (theme::IsModern())
		level.fader = new flat::Fader(panel, value, minimum, maximum, icon, tip, [=, this](int pos) { (this->*on_change)(pos); });
	else {
		level.slider = new wxSlider(panel, -1, -value, -maximum, -minimum, wxDefaultPosition, wxDefaultSize, wxSL_VERTICAL | wxSL_BOTH);
		level.slider->SetToolTip(tip);
		auto call = [=, this](wxScrollEvent& event) { (this->*on_change)(-event.GetPosition()); };
		for (auto type : {wxEVT_SCROLL_TOP, wxEVT_SCROLL_BOTTOM, wxEVT_SCROLL_LINEUP, wxEVT_SCROLL_LINEDOWN, wxEVT_SCROLL_PAGEUP, wxEVT_SCROLL_PAGEDOWN, wxEVT_SCROLL_THUMBTRACK, wxEVT_SCROLL_THUMBRELEASE, wxEVT_SCROLL_CHANGED})
			level.slider->Bind(type, call);
	}
	return level;
}

AudioBox::AudioBox(wxWindow *parent, agi::Context *context)
: wxSashWindow(parent, -1, wxDefaultPosition, wxDefaultSize, (theme::IsModern() ? 0 : wxSW_3D) | wxCLIP_CHILDREN)
, controller(context->audioController.get())
, context(context)
, audio_open_connection(context->audioController->AddAudioPlayerOpenListener(&AudioBox::OnAudioOpen, this))
, panel(new wxPanel(this, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | (theme::IsModern() ? wxBORDER_NONE : wxBORDER_RAISED)))
, audioDisplay(new AudioDisplay(panel, context->audioController.get(), context))
, HorizontalZoom(MakeLevel(OPT_GET("Audio/Zoom/Horizontal")->GetInt(), -30, 50, GETBUNDLE(fx_zoom_time, 16), _("Horizontal zoom"), &AudioBox::SetHorizontalZoom))
, VerticalZoom(MakeLevel(OPT_GET("Audio/Zoom/Vertical")->GetInt(), 0, 100, GETBUNDLE(fx_zoom_level, 16), _("Vertical zoom"), &AudioBox::OnVerticalZoom))
, VolumeBar(MakeLevel(OPT_GET("Audio/Volume")->GetInt(), 0, 100, GETBUNDLE(fx_volume, 16), _("Audio Volume"), &AudioBox::OnVolume))
{
	SetSashVisible(wxSASH_BOTTOM, true);
	Bind(wxEVT_SASH_DRAGGED, &AudioBox::OnSashDrag, this);

	bool link = OPT_GET("Audio/Link")->GetBool();
	if (link) {
		VolumeBar.SetValue(VerticalZoom.GetValue());
		VolumeBar.Enable(false);
	}

	// VertVol sider
	wxSizer *VertVol = new wxBoxSizer(wxHORIZONTAL);
	VertVol->Add(VerticalZoom.Window(),1,wxEXPAND,0);
	VertVol->Add(VolumeBar.Window(),1,wxEXPAND,0);
	wxSizer *VertVolArea = new wxBoxSizer(wxVERTICAL);
	VertVolArea->Add(VertVol,1,wxEXPAND,0);

	auto link_btn = new ToggleBitmap(panel, context, "audio/opt/vertical_link", 16, "Audio", theme::IsModern() ? FromDIP(wxSize(24, 22)) : FromDIP(wxSize(20, -1)));
	link_btn->SetMaxSize(wxDefaultSize);
	VertVolArea->Add(link_btn, 0, wxEXPAND, 0);
	BindConnection(OPT_SUB("Audio/Link", &AudioBox::OnVerticalLink, this));

	// Top sizer
	wxSizer *TopSizer = new wxBoxSizer(wxHORIZONTAL);
	TopSizer->Add(audioDisplay,1,wxEXPAND,0);
	if (theme::IsModern()) {
		// As high as the other two
		auto area = new wxBoxSizer(wxVERTICAL);
		area->Add(HorizontalZoom.Window(), 1, wxEXPAND);
		area->AddSpacer(link_btn->GetMinSize().y);
		TopSizer->Add(area, 0, wxEXPAND);
	}
	else
		TopSizer->Add(HorizontalZoom.Window(),0,wxEXPAND,0);
	TopSizer->Add(VertVolArea,0,wxEXPAND,0);

	context->karaoke = new AudioKaraoke(panel, context);

	// Main sizer
	auto MainSizer = new wxBoxSizer(wxVERTICAL);
	MainSizer->Add(TopSizer,1,wxEXPAND|wxALL,3);
	MainSizer->Add(toolbar::GetToolbar(panel, "audio", context, "Audio", false, true),0,wxEXPAND|wxLEFT|wxRIGHT,3);
	MainSizer->Add(context->karaoke,0,wxEXPAND|wxALL,3);
	MainSizer->Show(context->karaoke, false);
	panel->SetSizer(MainSizer);

	wxSizer *audioSashSizer = new wxBoxSizer(wxHORIZONTAL);
	audioSashSizer->Add(panel, 1, wxEXPAND);
	SetSizerAndFit(audioSashSizer);
	int height = OPT_GET("Audio/Display Height")->GetInt();
	SetMinSize(wxSize(-1, theme::IsModern() ? FromDIP(height) : height));
	SetMinimumSizeY(panel->GetSize().GetHeight());

	audioDisplay->Bind(wxEVT_MOUSEWHEEL, &AudioBox::OnMouseWheel, this);

	audioDisplay->SetZoomLevel(HorizontalZoom.GetValue());
	audioDisplay->SetAmplitudeScale(pow(mid(1, VerticalZoom.GetValue(), 100) / 50.0, 3));
}

void AudioBox::OnMouseWheel(wxMouseEvent &evt) {
	if (!ForwardMouseWheelEvent(audioDisplay, evt))
		return;
	bool zoom = evt.CmdDown() != OPT_GET("Audio/Wheel Default to Zoom")->GetBool();
	if (!zoom) {
		int amount = -evt.GetWheelRotation();
		// If the user did a horizontal scroll the amount should be inverted
		// for it to be natural.
		if (evt.GetWheelAxis() == 1) amount = -amount;

		// Reset any accumulated zoom
		mouse_zoom_accum = 0;

		audioDisplay->ScrollBy(amount);
	}
	else if (evt.GetWheelAxis() == 0) {
		mouse_zoom_accum += evt.GetWheelRotation();
		int zoom_delta = mouse_zoom_accum / evt.GetWheelDelta();
		mouse_zoom_accum %= evt.GetWheelDelta();
		SetHorizontalZoom(audioDisplay->GetZoomLevel() + zoom_delta);
	}
}

void AudioBox::OnSashDrag(wxSashEvent &event) {
	if (event.GetDragStatus() == wxSASH_STATUS_OUT_OF_RANGE)
		return;

	int new_height = std::min(event.GetDragRect().GetHeight(), GetParent()->GetSize().GetHeight() - 1);

	SetMinSize(wxSize(-1, new_height));
	GetParent()->Layout();

	// Karaoke mode is always disabled when the audio box is first opened, so
	// the initial height shouldn't include it
	if (context->karaoke->IsEnabled())
		new_height -= context->karaoke->GetSize().GetHeight() + 6;

	OPT_SET("Audio/Display Height")->SetInt(theme::IsModern() ? ToDIP(new_height) : new_height);
}

void AudioBox::SetHorizontalZoom(int new_zoom) {
	audioDisplay->SetZoomLevel(new_zoom);
	HorizontalZoom.SetValue(new_zoom);
	OPT_SET("Audio/Zoom/Horizontal")->SetInt(new_zoom);
}

void AudioBox::OnVerticalZoom(int pos) {
	pos = mid(1, pos, 100);
	OPT_SET("Audio/Zoom/Vertical")->SetInt(pos);
	double value = pow(pos / 50.0, 3);
	audioDisplay->SetAmplitudeScale(value);
	if (!VolumeBar.IsEnabled()) {
		VolumeBar.SetValue(pos);
		controller->SetVolume(value);
	}
}

void AudioBox::OnVolume(int pos) {
	pos = mid(1, pos, 100);
	OPT_SET("Audio/Volume")->SetInt(pos);
	controller->SetVolume(pow(pos / 50.0, 3));
}

void AudioBox::OnVerticalLink(agi::OptionValue const& opt) {
	if (opt.GetBool()) {
		int pos = mid(1, VerticalZoom.GetValue(), 100);
		double value = pow(pos / 50.0, 3);
		controller->SetVolume(value);
		VolumeBar.SetValue(pos);
	}
	VolumeBar.Enable(!opt.GetBool());
}

void AudioBox::OnAudioOpen() {
	controller->SetVolume(pow(mid(1, VolumeBar.GetValue(), 100) / 50.0, 3));
}

void AudioBox::ShowKaraokeBar(bool show) {
	wxSizer *panel_sizer = panel->GetSizer();
	if (panel_sizer->IsShown(context->karaoke) == show) return;

	int new_height = GetSize().GetHeight();
	int kara_height = context->karaoke->GetSize().GetHeight() + 6;

	if (show)
		new_height += kara_height;
	else
		new_height -= kara_height;

	panel_sizer->Show(context->karaoke, show);
	SetMinSize(wxSize(-1, new_height));
	auto parent = GetParent();
	parent->Layout();
	// Moved controls can bring old contents of the window with them
	parent->Refresh();
	parent->CallAfter([=] { parent->Refresh(); });
}

void AudioBox::ScrollAudioBy(int pixel_amount) {
	audioDisplay->ScrollBy(pixel_amount);
}

void AudioBox::ScrollToActiveLine(ScrollMode mode) {
	if (controller->GetTimingController()) {
		switch (mode) {
			case ScrollMode::Range:
				audioDisplay->ScrollTimeRangeInView(controller->GetTimingController()->GetIdealVisibleTimeRange());
				break;
			case ScrollMode::Start:
				audioDisplay->ScrollTimeToCenter(controller->GetTimingController()->GetActiveLineRange().begin());
				break;
			case ScrollMode::End:
				audioDisplay->ScrollTimeToCenter(controller->GetTimingController()->GetActiveLineRange().end());
				break;
		}
	}
}
