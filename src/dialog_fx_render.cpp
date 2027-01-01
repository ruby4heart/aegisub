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
/// @file dialog_fx_render.cpp
/// @brief Encodes a video with the subtitles drawn by the renderer in use

#include "ass_dialogue.h"
#include "ass_file.h"
#include "async_video_provider.h"
#include "ass_dialogue.h"
#include "ass_file.h"
#include "compat.h"
#include "dialog_listen.h"
#include "dialog_progress.h"
#include "dialogs.h"
#include "format.h"
#include "fx_apply.h"
#include "fx_widgets.h"
#include "include/aegisub/context.h"
#include "include/aegisub/subtitles_provider.h"
#include "libresrc/libresrc.h"
#include "listen/listen.h"
#include "options.h"
#include "project.h"
#include "subs_controller.h"
#include "theme.h"
#include "utils.h"
#include "video_controller.h"
#include "video_frame.h"

#include <libaegisub/audio/provider.h>
#include <libaegisub/background_runner.h>
#include <libaegisub/format.h>
#include <libaegisub/fs.h>
#include <libaegisub/path.h>
#include <libaegisub/ycbcr.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <future>
#include <sstream>
#include <wx/dialog.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/utils.h>

#ifdef _WIN32
#include <windows.h>
#undef min
#undef max
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {
/// A program which reads from a pipe and writes its messages to a file
class Encoder {
#ifdef _WIN32
	HANDLE pipe = nullptr, process = nullptr;

	static std::wstring Quote(std::wstring const& arg) {
		if (!arg.empty() && arg.find_first_of(L" \t\"") == arg.npos) return arg;
		std::wstring ret = L"\"";
		size_t slashes = 0;
		for (wchar_t ch : arg) {
			if (ch == L'\\') { ++slashes; continue; }
			ret.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
			slashes = 0;
			ret += ch;
		}
		return ret.append(slashes * 2, L'\\') + L"\"";
	}
#else
	int pipe = -1;
	pid_t process = -1;
#endif

public:
	Encoder(std::vector<std::string> const& args, agi::fs::path const& log) {
#ifdef _WIN32
		std::wstring command;
		for (auto const& arg : args) command += (command.empty() ? L"" : L" ") + Quote(to_wx(arg).ToStdWstring());
		SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
		HANDLE read = nullptr;
		if (!CreatePipe(&read, &pipe, &inherit, 8 << 20)) throw agi::EnvironmentError("Could not create a pipe");
		SetHandleInformation(pipe, HANDLE_FLAG_INHERIT, 0);
		HANDLE messages = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		STARTUPINFOW start{};
		start.cb = sizeof(start);
		start.dwFlags = STARTF_USESTDHANDLES;
		start.hStdInput = read;
		start.hStdOutput = start.hStdError = messages;
		PROCESS_INFORMATION info{};
		bool ok = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &start, &info);
		CloseHandle(read);
		if (messages != INVALID_HANDLE_VALUE) CloseHandle(messages);
		if (!ok) {
			CloseHandle(pipe);
			throw agi::EnvironmentError("Could not start " + args[0]);
		}
		CloseHandle(info.hThread);
		process = info.hProcess;
#else
		int fds[2];
		if (::pipe(fds)) throw agi::EnvironmentError("Could not create a pipe");
		signal(SIGPIPE, SIG_IGN);
		process = fork();
		if (process == 0) {
			int messages = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
			dup2(fds[0], 0);
			dup2(messages, 1);
			dup2(messages, 2);
			close(fds[0]);
			close(fds[1]);
			std::vector<char *> argv;
			for (auto const& arg : args) argv.push_back(const_cast<char *>(arg.c_str()));
			argv.push_back(nullptr);
			execvp(argv[0], argv.data());
			_exit(127);
		}
		close(fds[0]);
		pipe = fds[1];
#endif
	}

	bool Write(const char *data, size_t size) {
		while (size) {
#ifdef _WIN32
			DWORD written = 0;
			if (!WriteFile(pipe, data, static_cast<DWORD>(std::min<size_t>(size, 1 << 22)), &written, nullptr)) return false;
#else
			auto written = write(pipe, data, size);
			if (written <= 0) return false;
#endif
			data += written;
			size -= written;
		}
		return true;
	}

	/// Close the input and wait for the program to finish
	bool Finish() {
#ifdef _WIN32
		if (pipe) CloseHandle(pipe);
		pipe = nullptr;
		if (!process) return false;
		WaitForSingleObject(process, INFINITE);
		DWORD code = 1;
		GetExitCodeProcess(process, &code);
		CloseHandle(process);
		process = nullptr;
		return code == 0;
#else
		if (pipe >= 0) close(pipe);
		pipe = -1;
		if (process < 0) return false;
		int code = 1;
		waitpid(process, &code, 0);
		process = -1;
		return WIFEXITED(code) && WEXITSTATUS(code) == 0;
#endif
	}

	void Kill() {
#ifdef _WIN32
		if (process) TerminateProcess(process, 1);
#else
		if (process > 0) kill(process, SIGKILL);
#endif
		Finish();
	}

	~Encoder() { Kill(); }
};

/// All pictures have to fit into the memory to find their colours
constexpr int most_gif = 20000;

struct Settings {
	agi::fs::path target;
	int start = 0, end = 0;   ///< In milliseconds
	bool everything = true;
	std::string rate;         ///< As fraction
	double fps = 0;
	bool original_rate = true; ///< Every frame of the video is used exactly once
	int crf = 18;
	std::string preset = "medium";
	bool audio = true;
	bool music_only = false;  ///< Without the voice
	FxOutput output = FxOutput::VIDEO;
};

/// Exact fraction for a frame rate
std::string Fraction(double fps) {
	for (int base : {24, 25, 30, 48, 50, 60, 100, 120, 144, 240}) {
		if (std::abs(fps - base) < base * 2e-4) return agi::format("%d/1", base);
		if (std::abs(fps - base / 1.001) < base * 2e-4) return agi::format("%d/1001", base * 1000);
	}
	return agi::format("%d/100000", static_cast<int>(std::lround(fps * 100000)));
}

/// Frame rate as a fraction, or empty if it isn't constant
///
/// Many files only have times in milliseconds, so they look like they have a
/// variable frame rate at first.
std::string ConstantRate(agi::vfr::Framerate const& timecodes, int frames) {
	if (!timecodes.IsVFR()) return Fraction(timecodes.FPS());
	if (frames < 2) return "";
	int first = timecodes.TimeAtFrame(0);
	auto rate = Fraction((frames - 1) * 1000. / std::max(1, timecodes.TimeAtFrame(frames - 1) - first));
	auto slash = rate.find('/');
	double fps = std::stod(rate.substr(0, slash)) / std::stod(rate.substr(slash + 1));
	for (int n = 0; n < frames; ++n)
		if (std::abs(timecodes.TimeAtFrame(n) - first - n * 1000. / fps) > 3) return "";
	return rate;
}

double Value(std::string const& fraction) {
	auto slash = fraction.find('/');
	return std::stod(fraction.substr(0, slash)) / std::stod(fraction.substr(slash + 1));
}

std::string LastLines(agi::fs::path const& log) {
	std::ifstream in(log);
	std::stringstream all;
	all << in.rdbuf();
	auto text = all.str();
	return text.size() > 1500 ? text.substr(text.size() - 1500) : text;
}

/// What to do about the error, for the reasons which are common
wxString Explain(std::string const& message, agi::fs::path const& target) {
	wxDiskspaceSize_t room;
	if (wxGetDiskSpace(target.parent_path().wstring(), nullptr, &room) && room < 20 * 1024 * 1024 || message.find("No space left") != std::string::npos)
		return _("The disk is full. Make some room or save the video somewhere else, then try again.");
	// The file is moved to its place at the end, which fails when a player has it open
	if (message.find("ermission denied") != std::string::npos || message.find("ccess denied") != std::string::npos || message.find("being used") != std::string::npos)
		return _("The video can't be saved here. Is it open in a player at the moment? Close it, or use another name or folder.");
	return _("The video could not be encoded:") + "\n\n" + to_wx(message);
}

class Render {
	agi::Context *c;
	Settings& settings;
	std::string error;
	agi::fs::path sound;

	agi::fs::path Program() const {
#ifdef _WIN32
		for (auto path : {"?data/ffmpeg.exe", "?user/ffmpeg.exe"})
			if (agi::fs::FileExists(c->path->Decode(path))) return c->path->Decode(path);
		return "ffmpeg.exe";
#else
		return "ffmpeg";
#endif
	}

	std::vector<std::string> Arguments(agi::fs::path const& output) const {
		auto provider = c->project->VideoProvider();
		bool mp4 = agi::fs::HasExtension(settings.target, "mp4"), transparent = settings.output == FxOutput::OVERLAY;
		std::vector<std::string> args{Program().string(), "-hide_banner", "-loglevel", "warning", "-y",
			"-f", "rawvideo", "-pix_fmt", transparent ? "bgra" : "bgr0", "-video_size", agi::format("%dx%d", provider->GetWidth(), provider->GetHeight()),
			"-framerate", settings.rate, "-i", "-"};
		auto add = [&](std::initializer_list<std::string> more) { args.insert(args.end(), more); };

		if (transparent) {
			// What all programs for cutting videos know
			add({"-vf", "scale=out_color_matrix=bt709:out_range=tv:flags=accurate_rnd+full_chroma_int,format=yuva444p10le,setparams=colorspace=bt709:range=tv:color_primaries=bt709:color_trc=bt709",
				"-c:v", "prores_ks", "-profile:v", "4444", "-vendor", "apl0", "-alpha_bits", "16", "-qscale:v", "9", "-f", "mov", output.string()});
			return args;
		}
		if (settings.output == FxOutput::GIF) {
			// Small enough for every chat
			int width = std::min(540, provider->GetWidth()), height = provider->GetHeight() * width / std::max(1, provider->GetWidth());
			if (height > 540) width = width * 540 / height, height = 540;
			add({"-filter_complex", agi::format("[0:v]scale=%d:%d:flags=lanczos,split[a][b];[a]palettegen=stats_mode=diff[p];[b][p]paletteuse=dither=sierra2_4a:diff_mode=rectangle", width, height),
				"-loop", "0", "-f", "gif", output.string()});
			return args;
		}

		if (!sound.empty())
			add({"-i", sound.string(), "-map", "0:v:0", "-map", "1:a:0?", "-c:a", "aac", "-b:a", settings.crf < 15 ? "320k" : "256k"});

		// The colours are converted back with the matrix which was used for
		// decoding, so that everything without subtitles stays as it was. The
		// file is marked with the matrix the video really has.
		using agi::ycbcr_matrix;
		auto name = [](ycbcr_matrix matrix, bool tag) -> std::string {
			switch (matrix) {
				case ycbcr_matrix::BT709: return "bt709";
				case ycbcr_matrix::FCC: return "fcc";
				case ycbcr_matrix::SMPTE170M: return tag ? "smpte170m" : "bt601";
				case ycbcr_matrix::BT470BG: return tag ? "bt470bg" : "bt601";
				case ycbcr_matrix::SMPTE240M: return "smpte240m";
				case ycbcr_matrix::BT2020_NCL: return "bt2020nc";
				default: return "";
			}
		};
		auto used = provider->GetColorSpace(), real = provider->GetRealColorSpace();
		bool hd = provider->GetWidth() > 1024 || provider->GetHeight() > 576;
		auto matrix = name(used.matrix, false), tag = name(real.matrix, true);
		if (matrix.empty()) matrix = hd ? "bt709" : "bt601";
		if (tag.empty()) tag = hd ? "bt709" : "smpte170m";
		// Pictures and plain backgrounds have no range. The usual one works everywhere.
		bool full = used.range == agi::ycbcr_range::JPEG && used.matrix != ycbcr_matrix::RGB;
		std::string filter = agi::format("scale=out_color_matrix=%s:out_range=%s:flags=bicubic+accurate_rnd+full_chroma_int+full_chroma_inp", matrix, full ? "pc" : "tv");
		// The size has to be even for the usual kind of video
		if (provider->GetWidth() % 2 || provider->GetHeight() % 2) filter += ":w=trunc(iw/2)*2:h=trunc(ih/2)*2";
		filter += ",format=yuv420p";
		filter += agi::format(",setparams=colorspace=%s:range=%s", tag, full ? "pc" : "tv");
		if (tag == "bt709") filter += ":color_primaries=bt709:color_trc=bt709";
		add({"-vf", filter, "-c:v", "libx264", "-preset", settings.preset, "-crf", std::to_string(settings.crf), "-pix_fmt", "yuv420p"});
		double dar = provider->GetDAR();
		if (dar > 0 && std::abs(dar / (static_cast<double>(provider->GetWidth()) / provider->GetHeight()) - 1) > .005)
			add({"-aspect", agi::format("%.6f", dar)});
		if (mp4) add({"-movflags", "+faststart"});
		add({"-f", mp4 ? "mp4" : "matroska", output.string()});
		return args;
	}

	/// Draws only the subtitles
	///
	/// Renderers can't tell how transparent something is, but what is on black
	/// and on white can only look different where the background is visible.
	class Transparent {
		SubtitlesProvider& subs;
		VideoFrame black, white;
		std::vector<std::pair<int, int>> times;
	public:
		Transparent(SubtitlesProvider& subs, agi::Context *c, int width, int height) : subs(subs) {
			black.width = width;
			black.height = height;
			black.pitch = width * 4;
			black.flipped = false;
			white = black;
			for (auto const& line : c->ass->Events)
				if (!line.Comment && line.End > line.Start) times.emplace_back(line.Start, line.End);
			std::sort(times.begin(), times.end());
		}

		VideoFrame const& Draw(double time) {
			size_t size = static_cast<size_t>(black.pitch) * black.height;
			black.data.assign(size, 0);
			double ms = time * 1000;
			bool any = false;
			for (auto [start, end] : times) {
				if (start > ms + 50) break;
				if (end >= ms - 50) { any = true; break; }
			}
			if (!any) return black;
			white.data.assign(size, 255);
			subs.DrawSubtitles(black, time);
			subs.DrawSubtitles(white, time);
			auto b = black.data.data();
			auto w = white.data.data();
			for (size_t i = 0; i < size; i += 4) {
				int seen = 0;
				for (int k = 0; k < 3; ++k) seen += std::max(0, w[i + k] - b[i + k]);
				int alpha = 255 - (seen + 1) / 3;
				if (alpha <= 0) { b[i] = b[i + 1] = b[i + 2] = b[i + 3] = 0; continue; }
				for (int k = 0; k < 3; ++k) b[i + k] = static_cast<unsigned char>(std::min(255, (b[i + k] * 255 + alpha / 2) / alpha));
				b[i + 3] = static_cast<unsigned char>(alpha);
			}
			return black;
		}
	};

	bool Work(agi::ProgressSink *ps, SubtitlesProvider& subs, Encoder& encoder) {
		auto provider = c->project->VideoProvider();
		auto const& timecodes = c->project->Timecodes();
		int first = c->videoController->FrameAtTime(settings.start, agi::vfr::START);
		if (settings.everything) first = 0;
		int64_t count;
		if (settings.original_rate) {
			int last = settings.everything ? provider->GetFrameCount() - 1 : c->videoController->FrameAtTime(settings.end, agi::vfr::END);
			first = std::clamp(first, 0, provider->GetFrameCount() - 1);
			count = std::clamp(last, first, provider->GetFrameCount() - 1) - first + 1;
		}
		else
			count = std::max<int64_t>(1, std::llround((settings.end - settings.start) / 1000. * settings.fps));

		// Frame of the video and exact time in seconds
		auto position = [&](int64_t n) {
			if (settings.original_rate) {
				int frame = first + static_cast<int>(n);
				return std::pair(frame, timecodes.TimeAtFrame(frame) / 1000.);
			}
			double time = settings.start / 1000. + n / settings.fps;
			return std::pair(std::clamp(timecodes.FrameAtTime(static_cast<int>(time * 1000 + .5)), 0, provider->GetFrameCount() - 1), time);
		};
		// One frame is decoded while the subtitles of the one before are drawn
		auto fetch = [&](int64_t n) { return std::async(std::launch::async, [=] {
			auto [frame, time] = position(n);
			return *provider->GetFrame(frame, time * 1000, true);
		}); };

		bool simple = OPT_GET("App/Simple")->GetBool();
		bool transparent = settings.output == FxOutput::OVERLAY;
		Transparent only(subs, c, provider->GetWidth(), provider->GetHeight());
		auto begin = std::chrono::steady_clock::now(), shown = begin;
		std::future<VideoFrame> next;
		if (!transparent) next = fetch(0);
		for (int64_t n = 0; n < count; ++n) {
			VideoFrame decoded;
			if (!transparent) decoded = next.get();
			if (ps->IsCancelled()) return false;
			if (!transparent) {
				if (n + 1 < count) next = fetch(n + 1);
				subs.DrawSubtitles(decoded, position(n).second);
			}
			auto const& frame = transparent ? only.Draw(position(n).second) : decoded;
			size_t row = static_cast<size_t>(frame.width) * 4;
			bool ok = true;
			if (!frame.flipped && static_cast<size_t>(frame.pitch) == row)
				ok = encoder.Write(reinterpret_cast<const char *>(frame.data.data()), row * frame.height);
			else
				for (int y = 0; y < frame.height && ok; ++y)
					ok = encoder.Write(reinterpret_cast<const char *>(frame.data.data()) + static_cast<size_t>(frame.flipped ? frame.height - 1 - y : y) * frame.pitch, row);
			if (!ok) {
				if (next.valid()) next.wait();
				error = "ffmpeg";
				return false;
			}
			auto now = std::chrono::steady_clock::now();
			ps->SetProgress(n + 1, count);
			if (now - shown > std::chrono::milliseconds(500)) {
				shown = now;
				double seconds = std::chrono::duration<double>(now - begin).count(), speed = (n + 1) / seconds;
				int left = static_cast<int>((count - n - 1) / speed);
				ps->SetMessage(from_wx(
					!simple ? fmt_tl("Frame %d of %d, %.1f frames per second, %d:%02d left", n + 1, count, speed, left / 60, left % 60) :
					left >= 60 ? fmt_tl("%d%% done, about %d more minutes", (n + 1) * 100 / count, (left + 30) / 60) :
					fmt_tl("%d%% done, less than a minute left", (n + 1) * 100 / count)));
			}
		}
		ps->SetMessage(from_wx(_("Finishing the file...")));
		return true;
	}

	/// Give the finished file its name
	void Keep(agi::fs::path const& output) {
		try { return agi::fs::Rename(output, settings.target); }
		catch (agi::Exception const&) {
			// Most likely the old video is open in a player. Nobody wants to
			// wait for the new one again, so it gets another name.
			for (int n = 2; n < 20; ++n) {
				auto other = settings.target;
				other.replace_filename(agi::format("%s (%d)%s", settings.target.stem().string(), n, settings.target.extension().string()));
				if (agi::fs::FileExists(other)) continue;
				agi::fs::Rename(output, other);
				settings.target = other;
				return;
			}
			throw;
		}
	}

public:
	/// @param settings The target changes if that file can't be replaced
	Render(agi::Context *c, Settings& settings) : c(c), settings(settings) { }

	/// @return Did it work? Shows the error if there was one.
	bool Run(wxWindow *parent) {
		auto output = settings.target;
		output.replace_filename(settings.target.stem().string() + ".encoding" + settings.target.extension().string());
		auto log = c->path->Decode("?temp/aegisub_fx_encode.log");
		std::string message;
		bool done = false, cancelled = false;
		auto audio = settings.audio && settings.output == FxOutput::VIDEO ? c->project->AudioProvider() : nullptr;
		if (audio) sound = c->path->Decode("?temp/aegisub_fx_encode.wav");
		// Without loaded audio there is nothing to be in sync with
		else if (settings.audio && settings.output == FxOutput::VIDEO && settings.everything && c->project->VideoProvider()->HasAudio() && agi::fs::FileExists(c->project->VideoName()))
			sound = c->project->VideoName();

		DialogProgress progress(parent, _("Encode video"), _("Loading the subtitles..."));
		auto subs = SubtitlesProviderFactory::GetProvider(&progress);
		subs->LoadSubtitles(c->ass.get());
		auto work = [&](agi::ProgressSink *ps) {
			try {
				// This is exactly what can be heard in the program, so it can't be out of sync
				if (audio && settings.music_only) {
					ps->SetMessage(from_wx(_("Taking the voice out of the music...")));
					SaveMusicOnly(c, sound, settings.start, settings.end, ps);
				}
				else if (audio) {
					ps->SetMessage(from_wx(_("Preparing the sound...")));
					agi::SaveAudioClip(*audio, sound, settings.start, settings.end);
				}
				Encoder encoder(Arguments(output), log);
				done = Work(ps, *subs, encoder);
				if (done || !error.empty()) {
					bool ok = encoder.Finish();
					done = done && ok;
					if (!done) message = LastLines(log);
				}
				else {
					cancelled = true;
					encoder.Kill();
				}
			}
			catch (hearing::Cancelled const&) { cancelled = true; }
			catch (agi::Exception const& e) { message = e.GetMessage(); done = false; }
			catch (std::exception const& e) { message = e.what(); done = false; }
		};
		try { progress.Run(work); }
		catch (agi::UserCancelException const&) { cancelled = true; done = false; }

		try {
			if (audio && agi::fs::FileExists(sound)) agi::fs::Remove(sound);
			if (done) Keep(output);
			else if (agi::fs::FileExists(output)) agi::fs::Remove(output);
		}
		catch (agi::Exception const& e) { message = e.GetMessage(); done = false; }
		if (!done && !cancelled)
			wxMessageBox(Explain(message, settings.target), _("Encode video"), wxOK | wxICON_ERROR | wxCENTER, parent);
		return done;
	}
};

class RenderDialog final : public wxDialog {
	agi::Context *c;
	flat::Chips *format, *range, *rate, *quality, *speed, *sound;
	std::vector<AssDialogue *> lines;
	std::string constant; ///< Frame rate of the video, or empty

	void Start() {
		auto provider = c->project->VideoProvider();
		Settings s;
		auto name = c->subsController->Filename().empty() ? c->project->VideoName().stem().string() : c->subsController->Filename().stem().string();
		s.output = static_cast<FxOutput>(format->GetSelection());
		bool video = s.output == FxOutput::VIDEO;
		std::string type = video ? "mp4" : s.output == FxOutput::GIF ? "gif" : "mov";
		s.target = SaveFileSelector(c, _("Save video"), "Path/Last/Video", name + "_fx." + type, type,
			video ? "MP4 (*.mp4)|*.mp4|Matroska (*.mkv)|*.mkv" : s.output == FxOutput::GIF ? "GIF (*.gif)|*.gif" : "QuickTime (*.mov)|*.mov", this);
		if (s.target.empty()) return;
		if (sound->GetSelection() == 1 && video && !PrepareListening(this, c, false)) return;
		// Windows adds the extension of the chosen type to names which have another one
		if (video && agi::fs::HasExtension(s.target.stem(), "mkv")) s.target.replace_filename(s.target.stem());
		if (!agi::fs::HasExtension(s.target, type) && !(video && agi::fs::HasExtension(s.target, "mkv"))) s.target += "." + type;
		if (s.target == c->project->VideoName() || s.target == c->project->AudioName()) {
			wxMessageBox(_("The video can't replace the file it's made from. Choose another name."), _("Encode video"), wxOK | wxICON_ERROR | wxCENTER, this);
			return;
		}

		s.everything = range->GetSelection() == 0 || lines.empty();
		s.end = c->videoController->TimeAtFrame(provider->GetFrameCount());
		if (!s.everything) {
			int start = 1 << 30, end = 0;
			for (auto line : lines) start = std::min<int>(start, line->Start), end = std::max<int>(end, line->End);
			s.start = std::max(0, start - 1000);
			s.end = std::min(s.end, end + 1000);
		}
		double fps = provider->GetFPS().FPS();
		s.rate = rate->GetSelection() == 1 ? (std::abs(fps * 1.001 - std::round(fps * 1.001)) < std::abs(fps - std::round(fps)) ? "60000/1001" : "60/1") :
			constant.empty() ? "60000/1001" : constant;
		s.fps = Value(s.rate);
		s.original_rate = rate->GetSelection() == 0 && !constant.empty();
		static constexpr int crf[] = {23, 19, 15, 10};
		static const char *presets[] = {"veryfast", "medium", "slow"};
		s.crf = crf[quality->GetSelection()];
		s.preset = presets[speed->GetSelection()];
		s.audio = sound->GetSelection() < 2;
		s.music_only = sound->GetSelection() == 1;
		if (s.output == FxOutput::GIF) {
			s.rate = "20/1";
			s.fps = 20;
			s.original_rate = false;
			if (s.end - s.start > most_gif) {
				wxMessageBox(_("Animated pictures can't be longer than 20 seconds. Select a few lines and choose the part around them."), _("Encode video"), wxOK | wxICON_INFORMATION | wxCENTER, this);
				return;
			}
		}

		if (!Render(c, s).Run(this)) return;
		if (wxMessageBox(_("The video is ready.") + "\n" + to_wx(s.target.string()) + "\n\n" + _("Open its folder?"), _("Encode video"), wxYES_NO | wxICON_INFORMATION | wxCENTER, this) == wxYES)
			wxLaunchDefaultApplication(to_wx(s.target.parent_path().string()));
		EndModal(wxID_OK);
	}

public:
	RenderDialog(agi::Context *c)
	: wxDialog(c->parent, -1, _("Encode video"))
	, c(c)
	, lines(GetFxLines(c))
	{
		theme::Apply(this);
		auto const& p = theme::Get();
		auto provider = c->project->VideoProvider();
		constant = ConstantRate(c->project->Timecodes(), provider->GetFrameCount());
		auto grid = new wxFlexGridSizer(2, FromDIP(12), FromDIP(16));
		grid->AddGrowableCol(1, 1);
		auto add = [&](wxString const& label, std::vector<wxString> options, size_t selected) {
			auto text = new wxStaticText(this, -1, label);
			text->SetForegroundColour(p.dim);
			auto chips = new flat::Chips(this, std::move(options), false, [] { });
			chips->SetSelection(selected);
			chips->SetMinSize(FromDIP(wxSize(400, 26)));
			grid->Add(text, wxSizerFlags().Border(wxTOP, FromDIP(5)));
			grid->Add(chips, wxSizerFlags().Expand());
			return chips;
		};
		std::vector<wxString> ranges{_("Everything")};
		if (!lines.empty()) ranges.push_back(wxString::Format(_("Around the %d selected lines"), static_cast<int>(lines.size())));
		format = add(_("Format"), {_("Video"), _("Only subtitles, transparent"), _("Animated picture")}, 0);
		range = add(_("Part"), ranges, 0);
		rate = add(_("Frame rate"), {constant.empty() ? _("Constant 59.94") : fmt_tl("Like the video (%.3f)", Value(constant)), _("60 (smoother effects)")}, 0);
		quality = add(_("Quality"), {_("Small file"), _("Good"), _("Very good"), _("Nearly lossless")}, 1);
		speed = add(_("Speed"), {_("Fast"), _("Medium"), _("Thorough")}, 1);
		sound = add(_("Sound"), {_("With sound"), _("Without the voice"), _("Without sound")}, 0);

		auto info = new wxStaticText(this, -1, fmt_tl("%d × %d. The video is going to look exactly like the preview.", provider->GetWidth(), provider->GetHeight()));
		info->SetForegroundColour(p.text);
		wxString warning;
		if (provider->IsHDRorWCG()) warning = _("This is an HDR video. The result only has 8 bits per colour and will look different.");
		else if (constant.empty()) warning = _("The video has a variable frame rate. The result gets a constant one with the same timing.");
		auto note = new wxStaticText(this, -1, warning);
		note->SetForegroundColour(p.warn);

		auto buttons = new wxBoxSizer(wxHORIZONTAL);
		auto cancel = new flat::Button(this, _("Cancel"));
		cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
		auto start = new flat::Button(this, _("Choose file and start"), flat::Button::PRIMARY, GETBUNDLE(fx_render, 18));
		start->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Start(); });
		buttons->AddStretchSpacer();
		buttons->Add(cancel);
		buttons->Add(start, wxSizerFlags().Border(wxLEFT, FromDIP(8)));

		auto sizer = new wxBoxSizer(wxVERTICAL);
		sizer->Add(info, wxSizerFlags().Border(wxALL, FromDIP(16)));
		sizer->Add(grid, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, FromDIP(16)));
		sizer->Add(note, wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(16)).ReserveSpaceEvenIfHidden());
		if (warning.empty()) note->Hide();
		sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(16)));
		SetSizerAndFit(sizer);
		CentreOnParent();
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) { if (evt.GetKeyCode() == WXK_ESCAPE) EndModal(wxID_CANCEL); else evt.Skip(); });
	}
};
}

void ShowFxRenderDialog(agi::Context *c) {
	c->videoController->Stop();
	RenderDialog(c).ShowModal();
}

bool ExportFx(agi::Context *c, FxExport& wanted, wxWindow *parent) {
	c->videoController->Stop();
	int quality = wanted.quality;
	auto provider = c->project->VideoProvider();
	auto constant = ConstantRate(c->project->Timecodes(), provider->GetFrameCount());
	Settings s;
	s.target = wanted.target;
	s.output = wanted.output;
	s.music_only = wanted.music_only;
	std::string type = s.output == FxOutput::VIDEO ? "mp4" : s.output == FxOutput::GIF ? "gif" : "mov";
	if (!agi::fs::HasExtension(s.target, type) && !(s.output == FxOutput::VIDEO && agi::fs::HasExtension(s.target, "mkv"))) s.target += "." + type;
	s.end = c->videoController->TimeAtFrame(provider->GetFrameCount());
	if (wanted.end > wanted.start) {
		s.everything = false;
		s.start = std::clamp(wanted.start, 0, s.end);
		s.end = std::clamp(wanted.end, s.start, s.end);
	}
	s.rate = constant.empty() ? "60000/1001" : constant;
	s.fps = Value(s.rate);
	s.original_rate = !constant.empty();
	static constexpr int crf[] = {24, 18, 13};
	s.crf = crf[std::clamp(quality, 0, 2)];
	s.preset = quality == 2 ? "slow" : "medium";
	if (s.output == FxOutput::GIF) {
		s.rate = "20/1";
		s.fps = 20;
		s.original_rate = false;
		s.end = std::min(s.end, s.start + most_gif);
	}
	bool ok = Render(c, s).Run(parent);
	wanted.target = s.target;
	return ok;
}
