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
/// @file dialog_listen.cpp
/// @see dialog_listen.h

#include "dialog_listen.h"

#include "compat.h"
#include "dialog_progress.h"
#include "download.h"
#include "format.h"
#include "include/aegisub/context.h"
#include "karaoke_split.h"
#include "libresrc/libresrc.h"
#include "listen/listen.h"
#include "options.h"
#include "project.h"
#include "simple_widgets.h"

#include <libaegisub/audio/provider.h>
#include <libaegisub/background_runner.h>
#include <libaegisub/path.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <thread>
#include <wx/filedlg.h>
#include <wx/utils.h>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {
/// SenseVoice small with 8 bits
const Download model{{
	// In China first, where most people who use this are
	"https://modelscope.cn/models/pengzhendong/sherpa-onnx-sense-voice-zh-en-ja-ko-yue/resolve/master/model.int8.onnx",
	"https://hf-mirror.com/csukuangfj/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-2024-07-17/resolve/main/model.int8.onnx",
	"https://huggingface.co/csukuangfj/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-2024-07-17/resolve/main/model.int8.onnx",
}, {}, 239233841, "c71f0ce00bec95b07744e116345e33d8cbbe08cef896382cf907bf4b51a2cd51"};
const char model_page[] = "https://modelscope.cn/models/pengzhendong/sherpa-onnx-sense-voice-zh-en-ja-ko-yue/files";

agi::fs::path ModelTarget() { return config::path->Decode("?user/listen/model.int8.onnx"); }

agi::fs::path FindModel() {
	for (auto path : {config::path->Decode("?data/listen/model.int8.onnx"), ModelTarget()})
		if (agi::fs::FileExists(path) && static_cast<int64_t>(agi::fs::Size(path)) == model.size) return path;
	return {};
}

hearing::Files GetFiles() {
	auto folder = config::path->Decode("?data/listen");
	return {folder / "onnxruntime.dll", folder / "voice.onnx", folder / "music.onnx", FindModel(), folder / "tokens.txt"};
}

bool HasBasics() {
	auto files = GetFiles();
	for (auto const& file : {files.runtime, files.voice, files.music, files.tokens})
		if (!std::filesystem::is_regular_file(file)) return false;
	return true;
}

/// Windows comes without the library Microsoft's programs need, but nearly
/// every computer has it because of some other program
bool HasRuntime() {
#ifdef _WIN32
	for (auto name : {L"vcruntime140.dll", L"vcruntime140_1.dll", L"msvcp140.dll"}) {
		auto library = LoadLibraryW(name);
		if (!library) return false;
		FreeLibrary(library);
	}
#endif
	return true;
}

std::u32string Simplify(std::u32string const& text) {
#ifdef _WIN32
	std::wstring wide;
	for (char32_t c : text) {
		if (c >= 0x10000) wide += static_cast<wchar_t>(0xD7C0 + (c >> 10)), wide += static_cast<wchar_t>(0xDC00 | (c & 0x3FF));
		else wide += static_cast<wchar_t>(c);
	}
	std::wstring out(wide.size() + 2, 0);
	int length = LCMapStringEx(L"zh-CN", LCMAP_SIMPLIFIED_CHINESE, wide.data(), static_cast<int>(wide.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr, 0);
	if (length <= 0) return text;
	std::u32string ret;
	for (int i = 0; i < length; ++i) {
		char32_t c = out[i];
		if (c >= 0xD800 && c < 0xDC00 && i + 1 < length) c = 0x10000 + ((c - 0xD800) << 10) + (out[++i] - 0xDC00);
		ret += c;
	}
	return ret;
#else
	return text;
#endif
}

hearing::Source MakeSource(agi::AudioProvider *audio) {
	return {audio->GetSampleRate(), audio->GetNumSampleFrames(), [audio](int64_t start, int64_t count, float *left, float *right) {
		int channels = audio->GetChannels(), bytes = audio->GetBytesPerSample();
		std::vector<char> raw(count * channels * bytes);
		audio->GetAudio(raw.data(), start, count);
		auto value = [&](int64_t at) -> float {
			if (bytes == 2) return reinterpret_cast<int16_t *>(raw.data())[at] / 32768.f;
			if (bytes == 1) return (static_cast<unsigned char>(raw[at]) - 128) / 128.f;
			return audio->AreSamplesFloat() && bytes == 4 ? reinterpret_cast<float *>(raw.data())[at] : 0.f;
		};
		for (int64_t i = 0; i < count; ++i) {
			left[i] = value(i * channels);
			right[i] = channels > 1 ? value(i * channels + 1) : left[i];
		}
	}};
}

/// The sound may still be loading in the background
void WaitForSound(agi::AudioProvider *audio, int64_t until, agi::ProgressSink *ps) {
	until = std::min(until, audio->GetNumSampleFrames());
	for (bool first = true; audio->GetDecodedSampleFrames() < until; first = false) {
		if (first) ps->SetMessage(from_wx(_("Loading the sound...")));
		if (ps->IsCancelled()) throw hearing::Cancelled();
		ps->SetProgress(audio->GetDecodedSampleFrames(), std::max<int64_t>(1, until));
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
}

/// What was heard the last time, because taking out the voice takes a while
struct Memory {
	agi::fs::path name;
	int64_t length = 0;
	int start = 0, end = 0;
	hearing::Heard heard;
} memory;

/// Do something with what can be heard
/// @return Was it finished?
bool Listen(wxWindow *parent, agi::Context *c, wxString const& title, wxString const& doing, int start, int end, std::function<void (hearing::Listener&, hearing::Heard const&, hearing::Progress const&)> const& work) {
	auto audio = c->project->AudioProvider();
	if (!audio) return false;
	int length = static_cast<int>(audio->GetNumSampleFrames() * 1000 / audio->GetSampleRate());
	if (end <= start) start = 0, end = length;
	start = std::clamp(start, 0, length);
	end = std::clamp(end, start, length);
	bool known = memory.name == c->project->AudioName() && memory.length == audio->GetNumSampleFrames() && memory.start == start && memory.end == end && !memory.heard.empty();
	std::string error;
	bool done = false;
	DialogProgress progress(parent, title, _("Getting ready..."));
	try {
		progress.Run([&](agi::ProgressSink *ps) {
			try {
				auto step = [&](double from, double to) -> hearing::Progress {
					return [=](double part) {
						ps->SetProgress(std::lround((from + (to - from) * part) * 1000), 1000);
						return !ps->IsCancelled();
					};
				};
				WaitForSound(audio, static_cast<int64_t>(end) * audio->GetSampleRate() / 1000, ps);
				hearing::Listener listener(GetFiles());
				double first = known ? 0 : .35;
				if (!known) {
					ps->SetMessage(from_wx(_("Taking the voice out of the music...")));
					memory.heard = {};
					memory.heard = listener.Hear(MakeSource(audio), start / 1000., end / 1000., step(0, first));
					memory.name = c->project->AudioName();
					memory.length = audio->GetNumSampleFrames();
					memory.start = start;
					memory.end = end;
				}
				ps->SetMessage(from_wx(doing));
				work(listener, memory.heard, step(first, 1));
				done = true;
			}
			catch (hearing::Cancelled const&) { }
			catch (std::bad_alloc const&) { error = "memory"; }
			catch (std::exception const& e) { error = e.what(); }
		});
	}
	catch (agi::UserCancelException const&) { done = false; }
	if (!error.empty()) {
		wxString text = error == "long" ? _("The sound is too long to do everything at once. Choose some of the sentences and try it again.") :
			error == "memory" ? _("There is not enough memory for it. Close some other programs and try it again.") : to_wx(error);
		flat::Ask(parent, GETBUNDLE(easy_warning, 24), _("The computer could not listen to it"), text, {_("OK")});
	}
	return done && error.empty();
}

/// Let people choose the file when they have it already
bool ChooseModel(wxWindow *parent) {
	wxFileDialog dialog(parent, _("Choose the file for listening"), "", "model.int8.onnx", "ONNX (*.onnx)|*.onnx", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (dialog.ShowModal() != wxID_OK) return false;
	agi::fs::path file(dialog.GetPath().ToStdWstring());
	std::string error;
	DialogProgress progress(parent, _("Learning to listen"), _("Checking the file..."));
	try {
		progress.Run([&](agi::ProgressSink *ps) {
			try {
				if (static_cast<int64_t>(agi::fs::Size(file)) != model.size || HashFile(file, ps) != model.sha256) {
					if (!ps->IsCancelled()) error = "wrong";
					return;
				}
				agi::fs::CreateDirectory(ModelTarget().parent_path());
				agi::fs::Copy(file, ModelTarget());
			}
			catch (agi::Exception const& e) { error = e.GetMessage(); }
		});
	}
	catch (agi::UserCancelException const&) { return false; }
	if (!error.empty()) {
		flat::Ask(parent, GETBUNDLE(easy_warning, 24), _("This file doesn't fit"),
			error == "wrong" ? fmt_tl("It has to be the file model.int8.onnx with %d MB.", model.size / 1000000) : to_wx(error), {_("OK")});
		return false;
	}
	return !FindModel().empty();
}

bool GetModel(wxWindow *parent) {
	wxString title = _("The computer has to learn to listen first"),
		text = fmt_tl("This needs a file with %d MB, which is loaded only once. After that everything works without internet, and your songs never leave this computer.", model.size / 1000000);
	wxString yes = _("Download it");
	while (true) {
		int answer = flat::Ask(parent, GETBUNDLE(easy_listen, 24), title, text, {yes, _("I have the file"), _("Not now")});
		if (answer == 1) {
			if (ChooseModel(parent)) return true;
			continue;
		}
		if (answer != 0) return false;
		std::string error;
		auto download = model;
		download.target = ModelTarget();
		DialogProgress progress(parent, _("Learning to listen"), _("Connecting..."));
		try {
			progress.Run([&](agi::ProgressSink *ps) {
				try { error = RunDownload(download, ps); }
				catch (agi::Exception const& e) { error = e.GetMessage(); }
			});
		}
		catch (agi::UserCancelException const&) { }
		if (!FindModel().empty()) return true;
		if (error.empty()) return false; // Cancelled. What is there stays for the next time.
		title = _("The download didn't work");
		text = to_wx(error) + "\n" + _("What is already here stays. You can also get the file model.int8.onnx with a browser from this address and choose it here:") + "\n" + model_page;
		yes = _("Try again");
	}
}
}

bool CanListen() { return HasBasics() && HasRuntime() && !FindModel().empty(); }

bool PrepareListening(wxWindow *parent, agi::Context *c, bool words) {
	if (!c->project->AudioProvider()) {
		flat::Ask(parent, GETBUNDLE(easy_listen, 24), _("There is nothing to listen to"), _("Open a video with sound or a song first."), {_("OK")});
		return false;
	}
	if (!HasBasics()) {
		flat::Ask(parent, GETBUNDLE(easy_warning, 24), _("Some files of the program are missing"), _("The folder \"listen\" isn't complete. Please install the program again."), {_("OK")});
		return false;
	}
	while (!HasRuntime()) {
		int answer = flat::Ask(parent, GETBUNDLE(easy_warning, 24), _("Windows is missing a library"),
			_("Listening needs the \"Visual C++ Redistributable\" from Microsoft. It's free and nearly every computer has it. Install it once and try it again."),
			{_("Get it from Microsoft"), _("Try again"), _("Cancel")});
		if (answer == 0) wxLaunchDefaultBrowser("https://aka.ms/vs/17/release/vc_redist.x64.exe");
		else if (answer != 1) return false;
	}
	return !words || !FindModel().empty() || GetModel(parent);
}

bool ListenForTimes(wxWindow *parent, agi::Context *c, std::vector<hearing::Line>& lines, int start, int end) {
	return Listen(parent, c, _("Listening to the song"), _("Finding every sentence and every word..."), start, end, [&](auto& listener, auto const& heard, auto const& progress) {
		listener.Align(heard, lines, Simplify, progress);
	});
}

std::optional<std::vector<hearing::Line>> ListenForText(wxWindow *parent, agi::Context *c) {
	std::vector<hearing::Line> ret;
	bool done = Listen(parent, c, _("Listening to the song"), _("Writing down what can be heard..."), 0, 0, [&](auto& listener, auto const& heard, auto const& progress) {
		ret = listener.Write(heard, hearing::Language::AUTO, progress);
	});
	return done ? std::optional(std::move(ret)) : std::nullopt;
}

std::string MakeKaraoke(hearing::Line const& line) {
	std::vector<int> durations;
	for (size_t i = 0; i < line.times.size(); ++i)
		durations.push_back(std::max(0, (i + 1 < line.times.size() ? line.times[i + 1] : line.end) - line.times[i]));
	return MakeKaraoke(line.syllables, durations, line.times.empty() ? 0 : std::max(0, line.times.front() - line.start));
}

bool IsDoubtful(hearing::Line const& line) { return line.end > line.start && line.fit < -9.2f; }

void SaveMusicOnly(agi::Context *c, agi::fs::path const& target, int start, int end, agi::ProgressSink *ps) {
	auto audio = c->project->AudioProvider();
	if (!audio) throw hearing::Error("no sound");
	WaitForSound(audio, static_cast<int64_t>(end) * audio->GetSampleRate() / 1000, ps);
	std::ofstream out(target, std::ios::binary);
	auto number = [&](uint32_t value, int bytes) { for (int i = 0; i < bytes; ++i) out.put(static_cast<char>(value >> 8 * i & 255)); };
	uint32_t frames = 0;
	auto head = [&] {
		out.seekp(0);
		out << "RIFF";
		number(36 + frames * 4, 4);
		out << "WAVEfmt ";
		number(16, 4), number(1, 2), number(2, 2), number(44100, 4), number(44100 * 4, 4), number(4, 2), number(16, 2);
		out << "data";
		number(frames * 4, 4);
	};
	head();
	auto files = GetFiles();
	hearing::Listener listener(files);
	std::vector<int16_t> samples;
	listener.Separate(MakeSource(audio), start / 1000., end / 1000., {}, [&](const float *left, const float *right, size_t count) {
		samples.resize(count * 2);
		for (size_t i = 0; i < count; ++i) {
			samples[2 * i] = static_cast<int16_t>(std::clamp<long>(std::lround(left[i] * 32767), -32768, 32767));
			samples[2 * i + 1] = static_cast<int16_t>(std::clamp<long>(std::lround(right[i] * 32767), -32768, 32767));
		}
		out.write(reinterpret_cast<char *>(samples.data()), samples.size() * 2);
		frames += static_cast<uint32_t>(count);
	}, [&](double part) {
		ps->SetProgress(std::lround(part * 1000), 1000);
		return !ps->IsCancelled();
	});
	head();
	if (!out) throw hearing::Error("WAV");
}
