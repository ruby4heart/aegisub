// Copyright (c) 2005, Rodrigo Braz Monteiro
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

/// @file main.cpp
/// @brief Main entry point, as well as crash handling
/// @ingroup main
///

#include "main.h"

#include "ass_file.h"

#include "command/command.h"
#include "include/aegisub/hotkey.h"

#include "auto4_base.h"
#include "auto4_lua_factory.h"
#include "compat.h"
#include "crash_writer.h"
#include "dialogs.h"
#include "draw_helper.h"
#include "export_fixstyle.h"
#include "export_framerate.h"
#include "format.h"
#include "frame_main.h"
#include "fx_strips.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "options.h"
#include "project.h"
#include "simple_model.h"
#include "simple_widgets.h"
#include "subs_controller.h"
#include "subtitles_provider_libass.h"
#include "utils.h"
#include "theme.h"
#include "value_event.h"
#include "version.h"
#include "xdg_desktop_portal_utils.h"

#include <libaegisub/cajun/elements.h>
#include <libaegisub/cajun/writer.h>
#include <libaegisub/dispatch.h>
#include <libaegisub/format_path.h>
#include <libaegisub/fs.h>
#include <libaegisub/io.h>
#include <libaegisub/json.h>
#include <libaegisub/log.h>
#include <libaegisub/path.h>
#include <libaegisub/util.h>

#include <boost/interprocess/streams/bufferstream.hpp>
#include <filesystem>
#include <fstream>
#include <optional>
#include <wx/clipbrd.h>
#include <wx/fontenum.h>
#include <wx/msgdlg.h>
#include <wx/settings.h>
#include <wx/stackwalk.h>
#include <wx/utils.h>
#ifdef _WIN32
#include <wx/msw/private.h>
#endif

namespace config {
	agi::Options *opt = nullptr;
	agi::MRUManager *mru = nullptr;
	agi::Path *path = nullptr;
	Automation4::AutoloadScriptManager *global_scripts;
}

wxIMPLEMENT_APP(AegisubApp);

[[maybe_unused]] static const char *LastStartupState = nullptr;

/// Get an absolute path from an environment variable, if it's set and non-empty
/// @param directory Whether the path should be a directory, so that it's
///                  ignored if it's a file (which agi::Path would treat as
///                  meaning its parent directory)
static std::optional<agi::fs::path> PathFromEnv(const char *name, bool directory) {
	auto value = agi::util::GetEnv(name);
	if (!value || value->empty())
		return std::nullopt;
	auto absolute = agi::fs::Absolute(agi::fs::path(*value));
	if (directory && agi::fs::FileExists(absolute)) {
		LOG_W("main") << name << " is set to " << absolute << ", which is a file rather than a directory; ignoring it";
		return std::nullopt;
	}
	return absolute;
}

#ifdef WITH_STARTUPLOG
#define StartupLog(a) MessageBox(0, L ## a, L"Aegisub startup log", 0)
#else
#define StartupLog(a) LastStartupState = a
#endif

void AegisubApp::OnAssertFailure(const wxChar *file, int line, const wxChar *func, const wxChar *cond, const wxChar *msg) {
	LOG_A("wx/assert") << wxString(file) << ":" << line << ":" << wxString(func) << "() " << wxString(cond) << ": " << wxString(msg);
	wxApp::OnAssertFailure(file, line, func, cond, msg);
}

AegisubApp::AegisubApp() {
	// http://trac.wxwidgets.org/ticket/14302
	wxSetEnv("UBUNTU_MENUPROXY", "0");

	// Fallback to X11 if wxGTK implementation is build without Wayland EGL support
	// Fix https://github.com/TypesettingTools/Aegisub/issues/233
	#if defined(__WXGTK__) && !wxUSE_GLCANVAS_EGL && !wxHAS_EGL
		std::string xdg_session_type = agi::util::GetEnv("XDG_SESSION_TYPE").value_or("");
		std::string wayland_display  = agi::util::GetEnv("WAYLAND_DISPLAY").value_or("");
		std::string gdk_backend  = agi::util::GetEnv("GDK_BACKEND").value_or("");	// Do not override GDK_BACKEND if it's already manually set

		if ((xdg_session_type == "wayland" || wayland_display.find("wayland") != std::string::npos) && gdk_backend != "x11") {
			printf("Warning: Running on Wayland, but wxWidgets is not compiled with EGL support.");
			if (gdk_backend.empty()) {
				printf(" Falling back to X11.");
				wxSetEnv("GDK_BACKEND", "x11");
			} else {
				printf(" Set GDK_BACKEND=x11 to run Aegisub under X11.");
			}
			printf("\n");
		}
	#endif

}

#ifdef __WXMSW__
/// Copy styles, hotkeys, scripts and dictionaries of an official Aegisub when
/// this one is started for the first time. The original files aren't touched.
static void ImportOfficialFiles() {
	namespace fs = std::filesystem;
	std::error_code err;
	fs::path target = config::path->Decode("?user").wstring();
	fs::path source = target.parent_path() / L"Aegisub";
	if (fs::exists(target / L"config.json", err) || !fs::is_directory(source, err)) return;

	fs::create_directories(target, err);
	fs::copy_file(source / L"hotkey.json", target / L"hotkey.json", fs::copy_options::skip_existing, err);
	fs::path bundled = config::path->Decode("?data").wstring();
	for (auto folder : {L"catalog", L"automation", L"dictionaries"}) {
		for (fs::recursive_directory_iterator it(source / folder, err), end; !err && it != end; it.increment(err)) {
			if (!it->is_regular_file(err)) continue;
			auto relative = fs::relative(it->path(), source, err);
			// Scripts which are included in this version would show up twice
			if (err || fs::exists(bundled / relative, err)) continue;
			fs::create_directories((target / relative).parent_path(), err);
			fs::copy_file(it->path(), target / relative, fs::copy_options::skip_existing, err);
			err.clear();
		}
		err.clear();
	}

	// Without the list of upgrades the shortcuts went through already, removed ones would come back
	try {
		auto config = agi::json_util::parse(*agi::io::Open(agi::fs::path(source / L"config.json")));
		json::Object& app = static_cast<json::Object&>(config)["App"];
		auto upgrades = app.find("Hotkey Migrations");
		if (upgrades == app.end()) return;
		json::Object kept, root;
		kept["Hotkey Migrations"] = std::move(upgrades->second);
		root["App"] = std::move(kept);
		agi::JsonWriter::Write(root, agi::io::Save(agi::fs::path(target / L"config.json")).Get());
	}
	catch (agi::Exception const&) { }
	catch (json::Exception const&) { }
}
#endif

#ifdef __MINGW32__
// GCC keeps thread_local objects in memory which is freed by the destructor of
// one thread specific key, and destroys the objects with the one of another
// key. Keys are destroyed in the order they were made in. Without this the
// memory is always the first one, so that the destructors use memory which may
// already belong to another thread, and some of the starts end with a crash.
extern "C" int __cxa_thread_atexit(void (*)(void *), void *, void *);
__attribute__((constructor(101))) static void DestroyObjectsBeforeTheirMemory() {
	__cxa_thread_atexit([](void *) { }, nullptr, nullptr);
}
#endif

namespace {
wxDEFINE_EVENT(EVT_CALL_THUNK, ValueEvent<agi::dispatch::Thunk>);
}

/// Message displayed when an exception has occurred.
static wxString exception_message = "Oops, Aegisub has crashed!\n\nAn attempt has been made to save a copy of your file to:\n\n%s\n\nAegisub will now close.";

/// @brief Gets called when application starts.
/// @return bool
#ifdef _WIN32
/// Use the font made for Chinese for the whole interface, even if Windows itself isn't Chinese
///
/// Otherwise Windows takes each character from the first of several Japanese and
/// Chinese fonts which has it, so that every sentence is a mix of them.
static void UseChineseFont(std::string const& language) {
	wxString name = language == "zh_CN" ? "Microsoft YaHei UI" : language == "zh_TW" ? "Microsoft JhengHei UI" : "";
	if (name.empty() || !wxFontEnumerator::IsValidFacename(name)) return;

	// wxWidgets has no way to set the default font, but all copies of it share
	// their data until one is changed. No window exists yet.
	auto font = wxSystemSettings::GetFont(wxSYS_DEFAULT_GUI_FONT);
	auto data = font.GetRefData();
	if (!data || font.GetFaceName() == name) return;
	int others = data->GetRefCount() - 1;
	for (int i = 0; i < others; ++i) data->DecRef();
	font.SetFaceName(name);
	for (int i = 0; i < others; ++i) data->IncRef();
}
#endif

/// OnExit isn't called if there is no window in the end
static bool GiveUp() {
	crash_writer::Cleanup();
	return false;
}

bool AegisubApp::OnInit() {
	// App name (yeah, this is a little weird to get rid of an odd warning)
#if defined(__WXMSW__) || defined(__WXMAC__)
	SetAppName("Aegisub");
#else
	SetAppName("aegisub");
#endif

	// The logger isn't created on demand on background threads, so force it to
	// be created now
	(void)wxLog::GetActiveTarget();

	agi::util::InitLocale();

	// Started by another Aegisub which draws faster with some help
	if (auto const& args = argv.GetArguments(); args.size() == 3 && args[1] == draw_helper_argument) {
		try { RunDrawHelper(from_wx(args[2])); }
		catch (...) { }
		SetErrorExitCode(0);
		return false;
	}

	agi::dispatch::Init([](agi::dispatch::Thunk f) {
		auto evt = new ValueEvent<agi::dispatch::Thunk>(EVT_CALL_THUNK, -1, std::move(f));
		wxTheApp->QueueEvent(evt);
	});

	wxTheApp->Bind(EVT_CALL_THUNK, [this](ValueEvent<agi::dispatch::Thunk>& evt) {
		try {
			evt.Get()();
		}
		catch (...) {
			OnExceptionInMainLoop();
		}
	});

	config::path = new agi::Path;

	agi::log::log = new agi::log::LogSink;
#ifdef _DEBUG
	agi::log::log->Subscribe(std::make_unique<agi::log::EmitSTDOUT>());
#endif

	// Let the environment relocate Aegisub's files, e.g. to run an uninstalled
	// build against the source tree or to start with a clean profile:
	// AEGISUB_DATA_DIR replaces ?data (the bundled files), AEGISUB_USER_DIR
	// is used for all per-user files instead of the platform's default
	// locations (or the install dir in portable mode), and AEGISUB_CONFIG is
	// the config file to use instead of the one in the user dir
	if (auto data_dir = PathFromEnv("AEGISUB_DATA_DIR", true))
		config::path->SetToken("?data", *data_dir);
	auto user_dir = PathFromEnv("AEGISUB_USER_DIR", true);
	if (user_dir)
		config::path->SetUserDir(*user_dir);
	auto config_file = PathFromEnv("AEGISUB_CONFIG", false);

	// Set config file
	StartupLog("Load local configuration");
#ifdef __WXMSW__
	// Try loading configuration from the install dir if one exists there,
	// unless the user dir has explicitly been put somewhere else
	if (!user_dir) {
		try {
			auto conf_local(config::path->Decode("?data/config.json"));
			std::unique_ptr<std::istream> localConfig(agi::io::Open(conf_local));
			config::opt = new agi::Options(config_file.value_or(conf_local), GET_DEFAULT_CONFIG(default_config));

			// Local config, so place all user files in the install dir
			config::path->SetUserDir(config::path->Decode("?data"));
		} catch (agi::fs::FileSystemError const&) {
			// File doesn't exist or we can't read it
			// Might be worth displaying an error in the second case
			if (!config_file) ImportOfficialFiles();
		}
	}
#endif
	crash_writer::Initialize(config::path->Decode("?state"));

	StartupLog("Create log writer");
	auto path_log = config::path->Decode("?state/log/");
	agi::log::log->Subscribe(std::make_unique<agi::log::JsonEmitter>(path_log));
	CleanCache(path_log, "*.json", 10, 100);

	LOG_D("path/init") << "Filled platform paths:";
	for (auto const token : { "?data", "?user", "?state", "?cache", "?dictionary" }) {
		LOG_D("path/init") << agi::format("  %s = %s", token, config::path->Decode(token).string());
	}

	StartupLog("Load user configuration");
	try {
		if (!config::opt)
			config::opt = new agi::Options(config_file.value_or(config::path->Decode("?user/config.json")), GET_DEFAULT_CONFIG(default_config));
	} catch (agi::Exception& e) {
		LOG_E("config/init") << "Caught exception: " << e.GetMessage();
	}

	try {
		config::opt->ConfigUser();
	}
	catch (agi::Exception const& err) {
		wxMessageBox(fmt_tl("Configuration file is invalid. Error reported:\n%s", err.GetMessage()), _("Error"));
	}

#ifdef _WIN32
	StartupLog("Load installer configuration");
	if (OPT_GET("App/First Start")->GetBool()) {
		try {
			auto installer_config = agi::io::Open(config::path->Decode("?data/installer_config.json"));
			config::opt->ConfigNext(*installer_config.get());
		} catch (agi::fs::FileSystemError const&) {
			// Not an error obviously as the user may not have used the installer
		}
	}
#endif

	// Init commands.
	cmd::init_builtin_commands();

	// Init hotkeys
	hotkey::init();

	StartupLog("Load MRU");
	config::mru = new agi::MRUManager(config::path->Decode("?state/mru.json"), GET_DEFAULT_CONFIG(default_mru), config::opt);

	agi::util::SetThreadName("AegiMain");

	StartupLog("Inside OnInit");
	try {
		// Initialize randomizer
		StartupLog("Initialize random generator");
		srand(time(nullptr));

		// locale for loading options
		StartupLog("Set initial locale");
		setlocale(LC_NUMERIC, "C");
		setlocale(LC_CTYPE, "C");

		// Crash handling
#if (!defined(_DEBUG) || defined(WITH_EXCEPTIONS)) && (wxUSE_ON_FATAL_EXCEPTION+0)
		StartupLog("Install exception handler");
		wxHandleFatalExceptions(true);
#endif

		StartupLog("Store options back");
		OPT_SET("Version/Last Version")->SetInt(GetSVNRevision());

		StartupLog("Initialize final locale");

		// Set locale
		auto lang = OPT_GET("App/Language")->GetString();
		if (lang.empty() || (lang != "en_US" && !locale.HasLanguage(lang))) {
			lang = locale.PickLanguage();
			OPT_SET("App/Language")->SetString(lang);
		}
		locale.Init(lang);
#ifdef _WIN32
		UseChineseFont(lang);
#endif

#ifdef __APPLE__
		// When run from an app bundle, LC_CTYPE defaults to "C", which breaks on
		// anything involving unicode and in some cases number formatting.
		// The right thing to do here would be to query CoreFoundation for the user's
		// locale and add .UTF-8 to that, but :effort:
		setlocale(LC_CTYPE, "en_US.UTF-8");
#endif

		exception_message = _("Oops, Aegisub has crashed!\n\nAn attempt has been made to save a copy of your file to:\n\n%s\n\nAegisub will now close.");

		agi::xdp_utils::Initialize();

		// Load plugins
		Automation4::ScriptFactory::Register(std::make_unique<Automation4::LuaScriptFactory>());
		libass::CacheFonts();

		// Load Automation scripts
		StartupLog("Load global Automation scripts");
		config::global_scripts = new Automation4::AutoloadScriptManager(OPT_GET("Path/Automation/Autoload")->GetString());

		// Load export filters
		StartupLog("Register export filters");
		AssExportFilterChain::Register(std::make_unique<AssFixStylesFilter>());
		AssExportFilterChain::Register(std::make_unique<AssTransformFramerateFilter>());

		StartupLog("Install PNG handler");
		wxImage::AddHandler(new wxPNGHandler);
		wxImage::AddHandler(new wxJPEGHandler);

		// Used to make the pictures of the effect library
		wxString strips;
		if (wxGetEnv("AEGISUB_FX_STRIPS", &strips)) {
			fx_strip::BuildLibrary(from_wx(strips));
			SetErrorExitCode(0);
			return GiveUp();
		}
		// Used to find out which pieces fit together
		if (wxGetEnv("AEGISUB_FX_CHECK", &strips)) {
			CheckFxPieces(from_wx(strips));
			SetErrorExitCode(0);
			return GiveUp();
		}
		// Used to find out if effects can be made shorter
		if (wxGetEnv("AEGISUB_FX_ROOM", &strips)) {
			CheckFxRoom(from_wx(strips));
			SetErrorExitCode(0);
			return GiveUp();
		}

		StartupLog("Load theme");
		theme::Init();

		// Open main frame
		StartupLog("Create main window");
		NewProjectContext();

		// Version checker
		StartupLog("Possibly perform automatic updates check");
		if (OPT_GET("App/First Start")->GetBool()) {
			OPT_SET("App/First Start")->SetBool(false);
#ifdef WITH_UPDATE_CHECKER
			int result = wxMessageBox(_("Do you want Aegisub to check for updates whenever it starts? You can still do it manually via the Help menu."),_("Check for updates?"), wxYES_NO | wxCENTER);
			OPT_SET("App/Auto/Check For Updates")->SetBool(result == wxYES);
			try {
				config::opt->Flush();
			}
			catch (agi::fs::FileSystemError const& e) {
				wxMessageBox(to_wx(e.GetMessage()), _("Error saving config file"), wxOK | wxICON_ERROR | wxCENTER);
			}
#endif
		}

#ifdef WITH_UPDATE_CHECKER
		PerformVersionCheck(false);
#endif

		// Get parameter subs
		StartupLog("Parse command line");
		auto const& args = argv.GetArguments();
		if (args.size() > 1)
			OpenFiles(wxArrayStringsAdapter(args.size() - 1, &args[1]));
		else if (!OPT_GET("App/Simple")->GetBool())
			CallAfter([this] {
				// The simple mode has this on its first page
				auto all = SubsController::FindUnfinished();
				if (all.empty() || frames.empty()) return;
				auto const& file = all.front();
				auto name = (file.original.empty() ? file.copy.stem().stem().stem() : file.original.filename()).wstring();
				int answer = flat::Ask(frames[0], GETBUNDLE(easy_history, 24), _("Your last work wasn't saved. Go on with it?"), name, {_("Go on with it"), _("Don't need it")});
				if (answer == 0 && frames[0]->context->project->LoadUnfinished(file.marker, file.copy, file.original)) SettleEffects(frames[0]->context.get());
				if (answer == 1)
					for (auto const& other : all) agi::fs::Remove(other.marker);
			});
		// Used to find out how long it takes: "quality,drawers,kind;file", makes a video of the files and ends
		if (wxString wanted; wxGetEnv("AEGISUB_FX_ENCODE", &wanted))
			CallAfter([=, this] {
				auto c = frames[0]->context.get();
				FxExport what;
				int output = 0;
				sscanf(from_wx(wanted).c_str(), "%d,%d,%d", &what.quality, &what.drawers, &output);
				what.output = static_cast<FxOutput>(output);
				what.target = from_wx(wanted.AfterFirst(';'));
				bool ok = c->project->VideoProvider() && ExportFx(c, what, frames[0]);
				std::ofstream(agi::fs::path(what.target) += ".txt") << (ok ? "done\n" : "failed\n") << what.report;
				SetErrorExitCode(ok ? 0 : 1);
				ExitMainLoop();
			});
	}
	catch (agi::Exception const& e) {
		wxMessageBox(to_wx(e.GetMessage()), _("Fatal error while initializing"));
		return GiveUp();
	}
	catch (std::exception const& e) {
		wxMessageBox(to_wx(e.what()), _("Fatal error while initializing"));
		return GiveUp();
	}
#ifndef _DEBUG
	catch (...) {
		wxMessageBox(_("Unhandled exception"), _("Fatal error while initializing"));
		return GiveUp();
	}
#endif

	StartupLog("Clean old autosave files");
	CleanCache(config::path->Decode(OPT_GET("Path/Auto/Save")->GetString()), "*.AUTOSAVE.ass", 100, 1000);

	StartupLog("Initialization complete");
	return true;
}

int AegisubApp::FilterEvent(wxEvent& evt) {
#ifdef _WIN32
	// Keys which are pressed in a window of the system, e.g. while typing the
	// name of a file, are offered to the window which opened it first. Our
	// shortcuts must not take them away.
	if (evt.GetEventType() == wxEVT_CHAR_HOOK) {
		HWND active = ::GetActiveWindow();
		if (active && !wxFindWinFromHandle(active)) return Event_Ignore;
	}
#endif
	return wxApp::FilterEvent(evt);
}

int AegisubApp::OnExit() {
	for (auto frame : frames)
		delete frame;
	frames.clear();

	if (wxTheClipboard->Open()) {
		wxTheClipboard->Flush();
		wxTheClipboard->Close();
	}

	delete config::opt;
	delete config::mru;
	hotkey::clear();
	cmd::clear();

	delete config::global_scripts;

	AssExportFilterChain::Clear();

	agi::xdp_utils::Cleanup();

	// Keep this last!
	delete agi::log::log;
	crash_writer::Cleanup();

	return wxApp::OnExit();
}

agi::Context& AegisubApp::NewProjectContext() {
	auto frame = new FrameMain;
	frame->Bind(wxEVT_DESTROY, [=, this](wxWindowDestroyEvent& evt) {
		if (evt.GetWindow() != frame) {
			evt.Skip();
			return;
		}

		frames.erase(remove(begin(frames), end(frames), frame), end(frames));
		if (frames.empty()) {
			ExitMainLoop();
		}
	});
	frames.push_back(frame);
	return *frame->context;
}

void AegisubApp::CloseAll() {
	for (auto frame : frames) {
		if (!frame->Close())
			break;
	}
}

void AegisubApp::UnhandledException([[maybe_unused]] bool stackWalk) {
#if (!defined(_DEBUG) || defined(WITH_EXCEPTIONS)) && (wxUSE_ON_FATAL_EXCEPTION+0)
	bool any = false;
	agi::fs::path path;
	for (auto& frame : frames) {
		auto c = frame->context.get();
		if (!c || !c->ass || !c->subsController) continue;

		path = config::path->Decode("?state/recovered");
		agi::fs::CreateDirectory(path);

		auto original = c->subsController->Filename();
		auto filename = original.stem();
		filename.replace_extension(agi::format("%s.ass", agi::util::strftime("%Y-%m-%d-%H-%M-%S")));
		path /= filename;
		if (c->project) c->project->KeepPaths(c->ass->Properties);
		c->subsController->Save(path);
		c->subsController->Remember(path, original.has_parent_path() ? original : agi::fs::path());

		any = true;
	}

	if (stackWalk)
		crash_writer::Write();

	if (any) {
		// Inform user of crash.
		wxMessageBox(agi::wxformat(exception_message, path), _("Program error"), wxOK | wxICON_ERROR | wxCENTER, nullptr);
	}
	else if (LastStartupState) {
		wxMessageBox(fmt_tl("Aegisub has crashed while starting up!\n\nThe last startup step attempted was: %s.", LastStartupState), _("Program error"), wxOK | wxICON_ERROR | wxCENTER);
	}
#endif
}

void AegisubApp::OnUnhandledException() {
	UnhandledException(false);
}

void AegisubApp::OnFatalException() {
	UnhandledException(true);
}

#define SHOW_EXCEPTION(str) \
	wxMessageBox(fmt_tl("An unexpected error has occurred. Please save your work and restart Aegisub.\n\nError Message: %s", str), \
				_("Exception in event handler"), wxOK | wxICON_ERROR | wxCENTER | wxSTAY_ON_TOP)
bool AegisubApp::OnExceptionInMainLoop() {
	try {
		throw;
	}
	catch (const agi::Exception &e) {
		SHOW_EXCEPTION(to_wx(e.GetMessage()));
	}
	catch (const std::exception &e) {
		SHOW_EXCEPTION(to_wx(e.what()));
	}
	catch (...) {
		SHOW_EXCEPTION("Unknown error");
	}
	return true;
}

#undef SHOW_EXCEPTION

int AegisubApp::OnRun() {
	std::string error;

	try {
		return MainLoop();
	}
	catch (const std::exception &e) { error = std::string("std::exception: ") + e.what(); }
	catch (const agi::Exception &e) { error = "agi::exception: " + e.GetMessage(); }
	catch (...) { error = "Program terminated in error."; }

	// Report errors
	if (!error.empty()) {
		crash_writer::Write(error);
		OnUnhandledException();
	}

	ExitMainLoop();
	return 1;
}

void AegisubApp::MacOpenFiles(wxArrayString const& filenames) {
	OpenFiles(filenames);
}

void AegisubApp::OpenFiles(wxArrayStringsAdapter filenames) {
	std::vector<agi::fs::path> files;
	for (size_t i = 0; i < filenames.GetCount(); ++i)
		files.push_back(from_wx(filenames[i]));
	if (!files.empty())
		frames[0]->OpenFiles(files);
}
