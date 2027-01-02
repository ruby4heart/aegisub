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
#include "child_process.h"
#include "compat.h"
#include "dialog_listen.h"
#include "dialog_progress.h"
#include "dialogs.h"
#include "draw_helper.h"
#include "format.h"
#include "frame_maker.h"
#include "fx_apply.h"
#include "fx_widgets.h"
#include "include/aegisub/context.h"
#include "include/aegisub/subtitles_provider.h"
#include "libresrc/libresrc.h"
#include "listen/listen.h"
#include "options.h"
#include "project.h"
#include "yuv_convert.h"
#include "subs_controller.h"
#include "theme.h"
#include "utils.h"
#include "video_controller.h"
#include "video_encoder.h"
#include "video_frame.h"

#include <libaegisub/audio/provider.h>
#include <libaegisub/background_runner.h>
#include <libaegisub/format.h>
#include <libaegisub/fs.h>
#include <libaegisub/log.h>
#include <libaegisub/path.h>
#include <libaegisub/ycbcr.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <sstream>
#include <thread>
#include <wx/dialog.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/timer.h>
#include <wx/utils.h>

#ifdef _WIN32
#include <windows.h>
#undef min
#undef max
#endif

namespace {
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
	int effort = 1;           ///< 0: fast, 1: medium, 2: thorough
	bool gpu = true;          ///< Use the graphics card if it can do that
	int drawers = 0;          ///< How many draw at the same time, 0 to find out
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

/// A name for a temporary file which no other window of this program uses,
/// because people do export two videos at the same time
std::string WorkName(std::string const& name) {
	return agi::format("aegisub_fx_%d_%s", static_cast<long long>(wxGetProcessId()), name);
}

/// Remove what was left behind when the computer or the program was stopped
/// while exporting. The sound of a whole film is large.
void RemoveOldWork(agi::fs::path const& temp) {
	std::vector<std::string> names;
	try {
		for (auto const& name : agi::fs::DirectoryIterator(temp, "aegisub_fx_*")) names.push_back(name);
	}
	catch (agi::Exception const&) { }
	for (auto const& name : names) {
		try {
			if (std::filesystem::file_time_type::clock::now() - agi::fs::ModifiedTime(temp / name) > std::chrono::hours(48))
				agi::fs::Remove(temp / name);
		}
		catch (std::exception const&) { }
		catch (agi::Exception const&) { }
	}
}

/// What to do about the error, for the reasons which are common
wxString Explain(std::string const& message, agi::fs::path const& target) {
	wxDiskspaceSize_t room;
	if (wxGetDiskSpace(target.parent_path().wstring(), nullptr, &room) && room < 20 * 1024 * 1024 || message.find("No space left") != std::string::npos)
		return _("The disk is full. Make some room or save the video somewhere else, then try again.");
	// The file is moved to its place at the end, which fails when a player has it open
	if (message.find("ermission denied") != std::string::npos || message.find("ccess denied") != std::string::npos || message.find("being used") != std::string::npos)
		return _("The video can't be saved here. Is it open in a player at the moment? Close it, or use another name or folder.");
	if (message.find_first_not_of(" \r\n\t") == message.npos)
		return _("The program which makes the video has stopped without giving a reason. Please try again. If it happens every time, an antivirus program may be blocking ffmpeg.exe.");
	return _("The video could not be encoded:") + "\n\n" + to_wx(message);
}

agi::fs::path GetEncoderProgram(agi::Context *c) {
#ifdef _WIN32
	for (auto path : {"?data/ffmpeg.exe", "?user/ffmpeg.exe"})
		if (agi::fs::FileExists(c->path->Decode(path))) return c->path->Decode(path);
	return "ffmpeg.exe";
#else
	return "ffmpeg";
#endif
}

class Render {
	agi::Context *c;
	Settings& settings;
	std::string error;
	agi::fs::path sound;
	/// Where the time goes, in seconds
	struct { double decode = 0, draw = 0, write = 0, all = 0; int64_t frames = 0; int drawers = 1; } spent;
	VideoEncoder encoder;

	/// Colours of the finished video
	struct Colours {
		RgbToYuv::Matrix matrix;
		std::string name, tag; ///< What ffmpeg calls the matrix, and the one the video really has
	};

	/// The colours are converted back with the matrix which was used for
	/// decoding, so that everything without subtitles stays as it was. The
	/// file is marked with the matrix the video really has.
	Colours GetColours() const {
		using agi::ycbcr_matrix;
		auto provider = c->project->VideoProvider();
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
		Colours ret;
		ret.name = name(used.matrix, false);
		ret.tag = name(real.matrix, true);
		if (ret.name.empty()) ret.name = hd ? "bt709" : "bt601";
		if (ret.tag.empty()) ret.tag = hd ? "bt709" : "smpte170m";
		if (ret.name == "bt601") ret.matrix = {.299, .114};
		else if (ret.name == "fcc") ret.matrix = {.3, .11};
		else if (ret.name == "smpte240m") ret.matrix = {.212, .087};
		else if (ret.name == "bt2020nc") ret.matrix = {.2627, .0593};
		// Pictures and plain backgrounds have no range. The usual one works everywhere.
		ret.matrix.full = used.range == agi::ycbcr_range::JPEG && used.matrix != ycbcr_matrix::RGB;
		return ret;
	}

	/// The size has to be even for the usual kind of video
	bool IsEven() const {
		auto provider = c->project->VideoProvider();
		return provider->GetWidth() % 2 == 0 && provider->GetHeight() % 2 == 0;
	}

	std::vector<std::string> Arguments(agi::fs::path const& output, VideoEncoder const& encoder) const {
		auto provider = c->project->VideoProvider();
		bool mp4 = agi::fs::HasExtension(settings.target, "mp4"), transparent = settings.output == FxOutput::OVERLAY;
		bool video = settings.output == FxOutput::VIDEO, ready = video && IsEven();
		std::vector<std::string> args{GetEncoderProgram(c).string(), "-hide_banner", "-loglevel", "warning", "-y",
			"-f", "rawvideo", "-pix_fmt", transparent ? "bgra" : ready ? "yuv420p" : "bgr0", "-video_size", agi::format("%dx%d", provider->GetWidth(), provider->GetHeight()),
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

		auto colours = GetColours();
		std::string range = colours.matrix.full ? "pc" : "tv", filter;
		if (!ready)
			filter = agi::format("scale=out_color_matrix=%s:out_range=%s:flags=bicubic+accurate_rnd+full_chroma_int+full_chroma_inp:w=trunc(iw/2)*2:h=trunc(ih/2)*2,format=yuv420p,", colours.name, range);
		filter += agi::format("setparams=colorspace=%s:range=%s", colours.tag, range);
		if (colours.tag == "bt709") filter += ":color_primaries=bt709:color_trc=bt709";
		add({"-vf", filter});
		auto options = encoder.Arguments(settings.crf, settings.effort, provider->GetWidth(), provider->GetHeight(), settings.fps);
		args.insert(args.end(), options.begin(), options.end());
		double dar = provider->GetDAR();
		if (dar > 0 && std::abs(dar / (static_cast<double>(provider->GetWidth()) / provider->GetHeight()) - 1) > .005)
			add({"-aspect", agi::format("%.6f", dar)});
		if (mp4) add({"-movflags", "+faststart"});
		add({"-f", mp4 ? "mp4" : "matroska", output.string()});
		return args;
	}

	bool Work(agi::ProgressSink *ps, SubtitlesProvider& subs, std::string const& renderer, ChildProcess& encoder) {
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

		FrameMaker::Options options;
		options.count = count;
		options.transparent = settings.output == FxOutput::OVERLAY;
		if (settings.output == FxOutput::VIDEO && IsEven()) options.yuv = GetColours().matrix;
		options.most = settings.drawers;
		options.position = [=, this, &timecodes](int64_t n) {
			if (settings.original_rate) {
				int frame = first + static_cast<int>(n);
				return std::pair(frame, timecodes.TimeAtFrame(frame) / 1000.);
			}
			double time = settings.start / 1000. + n / settings.fps;
			return std::pair(std::clamp(timecodes.FrameAtTime(static_cast<int>(time * 1000 + .5)), 0, provider->GetFrameCount() - 1), time);
		};

		bool simple = OPT_GET("App/Simple")->GetBool();
		auto begin = std::chrono::steady_clock::now(), shown = begin;
		FrameMaker pictures(provider, subs, renderer, *c->ass, std::move(options));
		ps->SetMessage("");
		for (int64_t n = 0; n < count; ++n) {
			const std::vector<unsigned char> *picture = nullptr;
			while (!picture) {
				if (ps->IsCancelled()) return false;
				picture = pictures.Next();
			}
			auto before = std::chrono::steady_clock::now();
			if (!encoder.Write(picture->data(), picture->size())) {
				error = "ffmpeg";
				return false;
			}
			auto now = std::chrono::steady_clock::now();
			spent.write += std::chrono::duration<double>(now - before).count();
			spent.decode = pictures.WaitedForVideo();
			spent.draw = pictures.WaitedForDrawing();
			spent.drawers = pictures.Drawers();
			spent.frames = n + 1;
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

	/// Find out if the graphics card can help
	/// @return false if it was cancelled
	bool ChooseEncoder(agi::ProgressSink *ps) {
		if (!settings.gpu || settings.output != FxOutput::VIDEO) return true;
		auto provider = c->project->VideoProvider();
		int width = provider->GetWidth(), height = provider->GetHeight();
		auto program = GetEncoderProgram(c), temp = c->path->Decode("?temp/");
		if (!KnowsGpuEncoder(width, height)) {
			ps->SetMessage(from_wx(_("Trying out the graphics card...")));
			PrepareGpuEncoder(program, temp, width, height);
		}
		while (!KnowsGpuEncoder(width, height)) {
			if (ps->IsCancelled()) return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
		auto gpu = FindGpuEncoder(program, temp, width, height);
		// The log only takes short messages
		std::istringstream lines(gpu.log);
		for (std::string line; std::getline(lines, line);) LOG_I("video/encoder/gpu") << line.substr(0, 400);
		if (gpu.works) encoder = gpu.encoder;
		ps->SetTitle(from_wx(gpu.works ? fmt_tl("Encode video with %s", encoder.name) : _("Encode video")));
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

	/// For finding out what is slow
	std::string Report() const {
		return agi::format("frames %d\nseconds %.2f\nfps %.2f\nwaiting for the video %.2f\nwaiting for drawing %.2f\nwaiting for the encoder %.2f\ndrawing at the same time %d\nencoder %d %d %s\n",
			spent.frames, spent.all, spent.frames / std::max(.001, spent.all), spent.decode, spent.draw, spent.write, spent.drawers, static_cast<int>(encoder.kind), encoder.variant, encoder.name);
	}

	/// How long it took, for people
	wxString Took() const {
		int seconds = static_cast<int>(std::lround(spent.all));
		auto time = seconds < 60 ? fmt_tl("%d seconds", seconds) : fmt_tl("%d:%02d minutes", seconds / 60, seconds % 60);
		return encoder.kind == VideoEncoder::PROCESSOR ? fmt_tl("It took %s.", time) : fmt_tl("It took %s with the help of %s.", time, encoder.name);
	}

	/// @return Did it work? Shows the error if there was one.
	bool Run(wxWindow *parent) {
		auto output = settings.target;
		for (int n = 1; n < 20; ++n) {
			output.replace_filename(agi::format("%s.encoding%s%s", settings.target.stem().string(), n > 1 ? std::to_string(n) : "", settings.target.extension().string()));
			// Is another window just making the same video?
			try { if (agi::fs::FileExists(output)) agi::fs::Remove(output); break; }
			catch (agi::Exception const&) { }
		}
		auto temp = c->path->Decode("?temp/");
		RemoveOldWork(temp);
		auto log = temp / WorkName("encode.log");
		std::string message;
		bool done = false, cancelled = false;
		auto audio = settings.audio && settings.output == FxOutput::VIDEO ? c->project->AudioProvider() : nullptr;
		if (audio) sound = temp / WorkName("encode.wav");
		// Without loaded audio there is nothing to be in sync with
		else if (settings.audio && settings.output == FxOutput::VIDEO && settings.everything && c->project->VideoProvider()->HasAudio() && agi::fs::FileExists(c->project->VideoName()))
			sound = c->project->VideoName();

		DialogProgress progress(parent, _("Encode video"), _("Loading the subtitles..."));
		std::string renderer;
		auto subs = SubtitlesProviderFactory::GetProvider(&progress, &renderer);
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
				if (!ChooseEncoder(ps)) { cancelled = true; return; }
				auto started = std::chrono::steady_clock::now();
				for (;;) {
					error.clear();
					ChildProcess program(Arguments(output, encoder), log);
					done = Work(ps, *subs, renderer, program);
					if (!done && error.empty()) {
						cancelled = true;
						program.Kill();
						break;
					}
					done = program.Finish() && done;
					if (done) break;
					message = LastLines(log);
					// Some drivers give up in the middle. The processor can always do it.
					if (encoder.kind == VideoEncoder::PROCESSOR || message.find("No space left") != message.npos) break;
					LOG_W("video/encoder/gpu") << "The graphics card has failed: " << message.substr(0, 1000);
					ForgetGpuEncoder();
					encoder = {};
					ps->SetTitle(from_wx(_("Encode video")));
					ps->SetMessage(from_wx(_("The graphics card has a problem. Starting again without it...")));
				}
				spent.all = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
			}
			catch (hearing::Cancelled const&) { cancelled = true; }
			catch (agi::Exception const& e) { message = e.GetMessage(); done = false; }
			catch (std::exception const& e) { message = e.what(); done = false; }
		};
		// This made everything twice as slow
		c->videoController->PausePrefetch(true);
		try { progress.Run(work); }
		catch (agi::UserCancelException const&) { cancelled = true; done = false; }
		c->videoController->PausePrefetch(false);

		try {
			if (audio && agi::fs::FileExists(sound)) agi::fs::Remove(sound);
			if (agi::fs::FileExists(log)) agi::fs::Remove(log);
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
	flat::Chips *format, *range, *rate, *quality, *speed, *encoder, *sound;
	wxStaticText *card;
	wxTimer look;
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
		s.crf = crf[quality->GetSelection()];
		s.effort = speed->GetSelection();
		s.gpu = encoder->GetSelection() == 0;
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

		Render render(c, s);
		if (!render.Run(this)) return ShowCard();
		if (wxMessageBox(_("The video is ready.") + " " + render.Took() + "\n" + to_wx(s.target.string()) + "\n\n" + _("Open its folder?"), _("Encode video"), wxYES_NO | wxICON_INFORMATION | wxCENTER, this) == wxYES)
			wxLaunchDefaultApplication(to_wx(s.target.parent_path().string()));
		EndModal(wxID_OK);
	}

	/// Who is going to encode it?
	void ShowCard() {
		bool known = true;
		card->SetLabel(
			format->GetSelection() != 0 ? _("The processor does this kind of file.") :
			encoder->GetSelection() != 0 ? _("The processor encodes the video. That takes longer.") : DescribeGraphicsCard(c, known));
		if (!known) look.StartOnce(300);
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
		auto add = [&](wxString const& label, std::vector<wxString> options, size_t selected, std::function<void ()> change = [] { }) {
			auto text = new wxStaticText(this, -1, label);
			text->SetForegroundColour(p.dim);
			auto chips = new flat::Chips(this, std::move(options), false, std::move(change));
			chips->SetSelection(selected);
			chips->SetMinSize(FromDIP(wxSize(400, 26)));
			grid->Add(text, wxSizerFlags().Border(wxTOP, FromDIP(5)));
			grid->Add(chips, wxSizerFlags().Expand());
			return chips;
		};
		std::vector<wxString> ranges{_("Everything")};
		if (!lines.empty()) ranges.push_back(wxString::Format(_("Around the %d selected lines"), static_cast<int>(lines.size())));
		format = add(_("Format"), {_("Video"), _("Only subtitles, transparent"), _("Animated picture")}, 0, [this] { ShowCard(); });
		range = add(_("Part"), ranges, 0);
		rate = add(_("Frame rate"), {constant.empty() ? _("Constant 59.94") : fmt_tl("Like the video (%.3f)", Value(constant)), _("60 (smoother effects)")}, 0);
		quality = add(_("Quality"), {_("Small file"), _("Good"), _("Very good"), _("Nearly lossless")}, 1);
		speed = add(_("Speed"), {_("Fast"), _("Medium"), _("Thorough")}, 1);
		sound = add(_("Sound"), {_("With sound"), _("Without the voice"), _("Without sound")}, 0);
		encoder = add(_("Encode with"), {_("Graphics card"), _("Processor")}, OPT_GET("Video/Export/Graphics Card")->GetBool() ? 0 : 1, [this] {
			OPT_SET("Video/Export/Graphics Card")->SetBool(encoder->GetSelection() == 0);
			ShowCard();
		});
		// Long enough for everything it can say
		card = new wxStaticText(this, -1, "", wxDefaultPosition, FromDIP(wxSize(400, 34)), wxST_NO_AUTORESIZE);
		card->SetForegroundColour(p.dim);
		grid->AddSpacer(0);
		grid->Add(card, wxSizerFlags().Expand());
		look.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { ShowCard(); });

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
		ShowCard();
		CentreOnParent();
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) { if (evt.GetKeyCode() == WXK_ESCAPE) EndModal(wxID_CANCEL); else evt.Skip(); });
	}
};
}

wxString DescribeGraphicsCard(agi::Context *c, bool& known, wxString *brief) {
	auto provider = c->project->VideoProvider();
	known = true;
	if (!provider) return "";
	auto say = [&](wxString const& few, wxString const& all) {
		if (brief) *brief = few;
		return all;
	};
	int width = provider->GetWidth(), height = provider->GetHeight();
	auto program = GetEncoderProgram(c), temp = c->path->Decode("?temp/");
	if (!KnowsGpuEncoder(width, height)) {
		PrepareGpuEncoder(program, temp, width, height);
		known = false;
		return say(_("Trying it out..."), _("Trying out if the graphics card can help..."));
	}
	auto gpu = FindGpuEncoder(program, temp, width, height);
	if (gpu.works) return say(to_wx(gpu.encoder.name), fmt_tl("%s helps, so it goes a lot faster.", gpu.encoder.name));
	if (gpu.old_driver) return say(_("Needs a newer driver"), _("The graphics card could help, but its driver is too old. The processor does it until the driver is updated."));
	return say(_("Not possible here"), _("The graphics card of this computer can't do this, so the processor does it."));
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
	s.drawers = wanted.drawers;
	s.gpu = OPT_GET("Video/Export/Graphics Card")->GetBool();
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
	s.effort = quality == 2 ? 2 : 1;
	if (s.output == FxOutput::GIF) {
		s.rate = "20/1";
		s.fps = 20;
		s.original_rate = false;
		s.end = std::min(s.end, s.start + most_gif);
	}
	Render render(c, s);
	bool ok = render.Run(parent);
	wanted.target = s.target;
	wanted.report = render.Report();
	wanted.took = render.Took();
	return ok;
}
