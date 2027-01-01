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

/// @file frame_main.cpp
/// @brief Main window creation and control management
/// @ingroup main_ui

#include "frame_main.h"

#include "include/aegisub/context.h"
#include "include/aegisub/menu.h"
#include "include/aegisub/toolbar.h"
#include "include/aegisub/hotkey.h"

#include "ass_file.h"
#include "async_video_provider.h"
#include "audio_controller.h"
#include "audio_box.h"
#include "base_grid.h"
#include "ass_dialogue.h"
#include "compat.h"
#include "format.h"
#include "fx_widgets.h"
#include "selection_controller.h"
#include "theme.h"
#include "command/command.h"
#include "dialog_detached_video.h"
#include "dialog_manager.h"
#include "libresrc/libresrc.h"
#include "main.h"
#include "options.h"
#include "project.h"
#include "subs_controller.h"
#include "simple_view.h"
#include "subs_edit_box.h"
#include "utils.h"
#include "version.h"
#include "video_box.h"
#include "video_controller.h"
#include "video_display.h"

#include <libaegisub/dispatch.h>
#include <libaegisub/log.h>

#include <wx/dnd.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/settings.h>

enum {
	ID_APP_TIMER_STATUSCLEAR = 12002
};

#ifdef WITH_STARTUPLOG
#define StartupLog(a) MessageBox(0, a, "Aegisub startup log", 0)
#else
#define StartupLog(a) LOG_I("frame_main/init") << a
#endif

/// Handle files drag and dropped onto Aegisub
class AegisubFileDropTarget final : public wxFileDropTarget {
	FrameMain *frame;
public:
	AegisubFileDropTarget(FrameMain *frame) : frame(frame) { }
	bool OnDropFiles(wxCoord, wxCoord, wxArrayString const& filenames) override {
		std::vector<agi::fs::path> files;
		for (wxString const& fn : filenames)
			files.push_back(from_wx(fn));
		agi::dispatch::Main().Async([=, this] { frame->OpenFiles(files); });
		return true;
	}
};

FrameMain::FrameMain()
: wxFrame(nullptr, -1, "")
, context(std::make_unique<agi::Context>())
{
	StartupLog("Entering FrameMain constructor");

	SetSize(FromDIP(wxSize(1280, 800)));

#ifdef __WXGTK__
	// XXX HACK XXX
	// We need to set LC_ALL to "" here for input methods to work reliably.
	setlocale(LC_ALL, "");

	// However LC_NUMERIC must be "C", otherwise some parsing fails.
	setlocale(LC_NUMERIC, "C");
#endif

	StartupLog("Initializing context controls");
	BindConnection(context->ass->AddCommitListener(&FrameMain::UpdateTitle, this));
	BindConnection(context->subsController->AddFileOpenListener(&FrameMain::OnSubtitlesOpen, this));
	BindConnection(context->subsController->AddFileSaveListener(&FrameMain::UpdateTitle, this));
	BindConnection(context->project->AddAudioProviderListener(&FrameMain::OnAudioOpen, this));
	BindConnection(context->audioController->AddSilenceListener([this] {
		StatusTimeout(_("No sound device was found, so you can't hear anything. Plug in headphones or speakers and play it again. Everything else works without them."), 15000);
	}));
	BindConnection(context->project->AddVideoProviderListener(&FrameMain::OnVideoOpen, this));

	StartupLog("Initializing context frames");
	context->parent = this;
	context->frame = this;

	StartupLog("Apply saved Maximized state");
	if (OPT_GET("App/Maximized")->GetBool()) Maximize(true);

	StartupLog("Initialize menu bar");
	menu::GetMenuBar("main", this, (wxID_HIGHEST + 1) + 10000, context.get());

	StartupLog("Create status bar");
	CreateStatusBar(2);

	StartupLog("Set icon");
#ifdef _WIN32
	SetIcon(wxICON(wxicon));
#else
	wxIcon icon;
	icon.CopyFromBitmap(GETIMAGE(wxicon));
	SetIcon(icon);
#endif

	StartupLog("Create views and inner main window controls");
	InitContents();
	BindConnection(OPT_SUB("Video/Detached/Enabled", &FrameMain::OnVideoDetach, this));
	BindConnection(OPT_SUB("App/Show Toolbar", &FrameMain::EnableToolBar, this));
	if (theme::IsModern()) {
		BindConnection(context->ass->AddCommitListener([this](int type, const AssDialogue *) {
			if (type == AssFile::COMMIT_NEW || type & AssFile::COMMIT_DIAG_ADDREM) UpdateStatus();
		}));
		BindConnection(context->selectionController->AddSelectionListener(&FrameMain::UpdateStatus, this));
		BindConnection(context->project->AddVideoProviderListener([this](AsyncVideoProvider *) { UpdateStatus(); }));
		BindConnection(context->project->AddTimecodesListener([this](agi::vfr::Framerate const&) { UpdateStatus(); }));
	}

	StartupLog("Set up drag/drop target");
	SetDropTarget(new AegisubFileDropTarget(this));

	StartupLog("Load default file");
	context->project->CloseSubtitles();

	StartupLog("Display main window");
	AddFullScreenButton(this);
	BindConnection(OPT_SUB("App/Simple", [this](agi::OptionValue const& opt) { SetSimple(opt.GetBool()); }));
	if (OPT_GET("App/Simple")->GetBool()) SetSimple(true);
	Show();
	SetDisplayMode(1, 1);

	StartupLog("Leaving FrameMain constructor");
}

FrameMain::~FrameMain () {
	if (simple) {
		delete simple;
		simple = nullptr;
		delete menuBar;
	}
	context->project->CloseAudio();
	context->project->CloseVideo();

	DestroyChildren();
}

void FrameMain::SetSimple(bool on) {
	if (on == !!simple) return;
	Freeze();
	context->videoController->Stop();
	if (on) {
		if (auto detached = context->dialog->Get<DialogDetachedVideo>()) detached->Close();
		context->dialog->HideAll(true);
		menuBar = GetMenuBar();
		SetMenuBar(nullptr);
		GetStatusBar()->Hide();
		contents->Hide();
		simple = new SimpleView(this, context.get());
		GetSizer()->Add(simple, wxSizerFlags(1).Expand());
		SetMinSize(FromDIP(wxSize(1060, 640)));
	}
	else {
		delete simple;
		simple = nullptr;
		SetMinSize(wxDefaultSize);
		contents->Show();
		SetMenuBar(menuBar);
		menuBar = nullptr;
		GetStatusBar()->Show();
	}
	SendSizeEvent();
	Thaw();
	if (!on) {
		// Nothing of this was followed while it wasn't visible
		showVideo = showAudio = true;
		ArrangeContents();
		SetDisplayMode(1, 1);
		if (context->project->VideoProvider()) ResetZoom();
		UpdateStatus();
		context->videoController->JumpToFrame(context->videoController->GetFrameN());
		context->dialog->HideAll(false);
		context->subsGrid->SetFocus();
	}
	try {
		config::opt->Flush();
	}
	catch (agi::Exception const&) { /* only the choice is forgotten */ }
}

void FrameMain::OpenFiles(std::vector<agi::fs::path> const& files) {
	if (simple) simple->Open(files);
	else context->project->LoadList(files);
}

void FrameMain::EnableToolBar(agi::OptionValue const& opt) {
	topBar->Show(opt.GetBool());
	contents->Layout();
}

void FrameMain::UpdateStatus() {
	size_t lines = context->ass->Events.size(), selected = context->selectionController->GetSelectedSet().size();
	wxString text = fmt_tl("%d lines", lines);
	if (selected > 1) text += wxS("  \u00b7  ") + fmt_tl("%d selected", selected);
	if (auto video = context->project->VideoProvider())
		text += wxS("  \u00b7  ") + fmt_wx("%d \u00d7 %d", video->GetWidth(), video->GetHeight()) + wxS("  \u00b7  ") + wxString::Format(wxS("%.5g fps"), context->project->Timecodes().FPS());
	SetStatusText(text);
}

void FrameMain::InitContents() {
	StartupLog("Create background panel");
	contents = new wxPanel(this, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN);

	StartupLog("Initialize toolbar");
	topBar = new wxPanel(contents);
	auto bar = new wxBoxSizer(wxHORIZONTAL);
	auto tools = toolbar::GetToolbar(topBar, theme::IsModern() ? "main" : "classic", context.get(), "Default", false, true);
	bar->Add(tools, wxSizerFlags(1).Expand().Border(wxLEFT, FromDIP(theme::IsModern() ? 4 : 0)));
	if (theme::IsModern()) {
		static const std::string names[] = {"timing", "fx", "proof"};
		auto workspaces = new flat::Segments(topBar, {_("Timing"), _("Effects"), _("Proofreading")},
			{_("Audio next to the video, as in the original Aegisub"), _("Video on the left, edit box and a tall list of lines on the right"), _("Video and a large edit box, without the audio display")},
			[](int i) { OPT_SET("App/Workspace")->SetString(names[i]); });
		auto update = [=](agi::OptionValue const& opt) { workspaces->SetSelection(opt.GetString() == "fx" ? 1 : opt.GetString() == "proof" ? 2 : 0); };
		update(*OPT_GET("App/Workspace"));
		BindConnection(OPT_SUB("App/Workspace", update));
		bar->Add(workspaces, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));
		auto easy = new flat::Button(topBar, _("Simple mode"), flat::Button::NORMAL, GETBUNDLE(easy_magic, 18), _("Write, set the times, choose an effect, done. Nothing gets lost."));
		easy->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { cmd::call("app/simple", context.get()); });
		bar->Add(easy, wxSizerFlags().Center().Border(wxLEFT | wxRIGHT, FromDIP(8)));
	}
	auto edge = new wxPanel(topBar, -1, wxDefaultPosition, wxSize(-1, 1));
	edge->SetBackgroundColour(theme::IsModern() ? theme::Get().border : wxSystemSettings::GetColour(wxSYS_COLOUR_3DLIGHT));
	auto bar_rows = new wxBoxSizer(wxVERTICAL);
	bar_rows->Add(bar, wxSizerFlags().Expand().Border(wxTOP | wxBOTTOM, FromDIP(theme::IsModern() ? 4 : 1)));
	bar_rows->Add(edge, wxSizerFlags().Expand());
	topBar->SetSizer(bar_rows);
	topBar->Show(OPT_GET("App/Show Toolbar")->GetBool());

	StartupLog("Create subtitles grid");
	context->subsGrid = new BaseGrid(contents, context.get());

	StartupLog("Create video box");
	videoBox = new VideoBox(contents, false, context.get());

	StartupLog("Create audio box");
	context->audioBox = audioBox = new AudioBox(contents, context.get());

	StartupLog("Create subtitle editing box");
	editBox = new SubsEditBox(contents, context.get());

	StartupLog("Arrange main sizers");
	ArrangeContents();
	BindConnection(OPT_SUB("App/Workspace", [this](agi::OptionValue const&) { ArrangeContents(); }));
	BindConnection(OPT_SUB("App/Theme", [this](agi::OptionValue const&) { Refresh(); }));

	// With more than one child the frame doesn't do this on its own
	auto frame_sizer = new wxBoxSizer(wxVERTICAL);
	frame_sizer->Add(contents, wxSizerFlags(1).Expand());
	SetSizer(frame_sizer);

	StartupLog("Leaving InitContents");
}

void FrameMain::ArrangeContents() {
	auto const workspace = OPT_GET("App/Workspace")->GetString();

	contents->Freeze();
	contents->SetSizer(nullptr);
	videoBox->Show(showVideo);
	audioBox->Show(showAudio && workspace != "proof");

	wxSizer *main;
	if (workspace == "fx" && showVideo) {
		// Large video on the left, everything else gets the full height on the right
		auto left = new wxBoxSizer(wxVERTICAL);
		left->Add(videoBox, wxSizerFlags().Expand());
		left->Add(audioBox, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT));
		auto right = new wxBoxSizer(wxVERTICAL);
		right->Add(editBox, wxSizerFlags(2).Expand().Border(wxLEFT | wxRIGHT | wxBOTTOM));
		right->Add(context->subsGrid, wxSizerFlags(5).Expand());
		auto columns = new wxBoxSizer(wxHORIZONTAL);
		columns->Add(left, wxSizerFlags().Expand());
		columns->Add(right, wxSizerFlags(1).Expand());
		main = new wxBoxSizer(wxVERTICAL);
		main->Add(topBar, wxSizerFlags().Expand());
		main->Add(columns, wxSizerFlags(1).Expand());
	}
	else {
		auto tools = new wxBoxSizer(wxVERTICAL);
		tools->Add(audioBox, wxSizerFlags().Expand());
		tools->Add(editBox, wxSizerFlags(1).Expand());
		auto top = new wxBoxSizer(wxHORIZONTAL);
		top->Add(videoBox, wxSizerFlags().Expand());
		top->Add(tools, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxBOTTOM));
		main = new wxBoxSizer(wxVERTICAL);
		main->Add(topBar, wxSizerFlags().Expand());
		main->Add(top, wxSizerFlags().Expand());
		main->Add(context->subsGrid, wxSizerFlags(1).Expand());
	}

	contents->SetSizer(main);
	contents->Thaw();
	contents->Layout();
	Layout();
	contents->Refresh();
	// Moved controls can bring old contents of the window with them
	CallAfter([this] { contents->Refresh(); });
}

void FrameMain::SetDisplayMode(int video, int audio) {
	if (!IsShownOnScreen() || simple) return;

	bool sv = false, sa = false;

	if (video == -1) sv = showVideo;
	else if (video)  sv = context->project->VideoProvider() && !context->dialog->Get<DialogDetachedVideo>();

	if (audio == -1) sa = showAudio;
	else if (audio)  sa = !!context->project->AudioProvider();

	// See if anything changed
	if (sv == showVideo && sa == showAudio) return;

	showVideo = sv;
	showAudio = sa;

	bool didFreeze = !IsFrozen();
	if (didFreeze) Freeze();

	context->videoController->Stop();

	ArrangeContents();

	if (didFreeze) Thaw();
}

void FrameMain::UpdateTitle() {
	wxString newTitle;
	if (context->subsController->IsModified()) newTitle << "* ";
	newTitle << context->subsController->Filename().filename().wstring();

#ifndef __WXMAC__
	newTitle << " - Aegisub " << GetAegisubLongVersionString();
#endif

#if defined(__WXMAC__)
	// On Mac, set the mark in the close button
	OSXSetModified(context->subsController->IsModified());
#endif

	if (GetTitle() != newTitle) SetTitle(newTitle);
}

void FrameMain::ResetZoom() {
	auto provider = context->project->VideoProvider();
	double width = GetSize().x * .5, height = GetSize().y * .55, zoom = 1;
	while (zoom > .125 && (provider->GetWidth() * zoom > width || provider->GetHeight() * zoom > height)) zoom -= .125;
	context->videoDisplay->SetWindowZoom(zoom);
}

void FrameMain::OnVideoOpen(AsyncVideoProvider *provider) {
	if (simple) return;
	if (!provider) {
		SetDisplayMode(0, -1);
		return;
	}

	Freeze();
	int vidx = provider->GetWidth(), vidy = provider->GetHeight();

	// Set zoom level based on video resolution and window size
	double zoom = context->videoDisplay->GetWindowZoom();
	wxSize windowSize = GetSize();
	if (vidx*3*zoom > windowSize.GetX()*4 || vidy*4*zoom > windowSize.GetY()*6)
		context->videoDisplay->SetWindowZoom(zoom * .25);
	else if (vidx*3*zoom > windowSize.GetX()*2 || vidy*4*zoom > windowSize.GetY()*3)
		context->videoDisplay->SetWindowZoom(zoom * .5);

	SetDisplayMode(1,-1);

	if (OPT_GET("Video/Detached/Enabled")->GetBool() && !context->dialog->Get<DialogDetachedVideo>())
		cmd::call("video/detach", context.get());
	Thaw();
}

void FrameMain::OnVideoDetach(agi::OptionValue const& opt) {
	if (opt.GetBool())
		SetDisplayMode(0, -1);
	else if (context->project->VideoProvider())
		SetDisplayMode(1, -1);
}

void FrameMain::StatusTimeout(wxString text,int ms) {
	if (simple) return;
	SetStatusText(text,1);
	StatusClear.SetOwner(this, ID_APP_TIMER_STATUSCLEAR);
	StatusClear.Start(ms,true);
}

BEGIN_EVENT_TABLE(FrameMain, wxFrame)
	EVT_TIMER(ID_APP_TIMER_STATUSCLEAR, FrameMain::OnStatusClear)
	EVT_CLOSE(FrameMain::OnCloseWindow)
	EVT_CHAR_HOOK(FrameMain::OnKeyDown)
	EVT_MOUSEWHEEL(FrameMain::OnMouseWheel)
END_EVENT_TABLE()

void FrameMain::OnCloseWindow(wxCloseEvent &event) {
	wxEventBlocker blocker(this, wxEVT_CLOSE_WINDOW);

	context->videoController->Stop();
	context->audioController->Stop();

	if (simple) simple->Settle();

	// Ask user if he wants to save first
	if (context->subsController->TryToClose(event.CanVeto()) == wxCANCEL) {
		event.Veto();
		return;
	}

	context->dialog.reset();

	// Store maximization state
	OPT_SET("App/Maximized")->SetBool(IsMaximized());

	Destroy();
}

void FrameMain::OnStatusClear(wxTimerEvent &) {
	SetStatusText("",1);
}

void FrameMain::OnAudioOpen(agi::AudioProvider *provider) {
	if (provider)
		SetDisplayMode(-1, 1);
	else
		SetDisplayMode(-1, 0);
}

void FrameMain::OnSubtitlesOpen() {
	UpdateTitle();
	SetDisplayMode(1, 1);
}

void FrameMain::OnKeyDown(wxKeyEvent &event) {
	if (simple) {
		if (!simple->OnKey(event)) event.Skip();
		return;
	}
	hotkey::check("Main Frame", context.get(), event);
}

void FrameMain::OnMouseWheel(wxMouseEvent &evt) {
	ForwardMouseWheelEvent(this, evt);
}
