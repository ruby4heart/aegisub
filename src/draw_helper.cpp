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
/// @file draw_helper.cpp
/// @see draw_helper.h

#include "draw_helper.h"

#include "ass_file.h"
#include "child_process.h"
#include "include/aegisub/subtitles_provider.h"
#include "video_frame.h"

#include <libaegisub/exception.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#undef min
#undef max
#endif

namespace {
/// Begin of the shared memory. The script follows at first, then the pictures.
struct Header {
	uint32_t magic;
	int32_t width, height;
	uint32_t script_size;
	char provider[240];
};
constexpr uint32_t magic = 0x32465846;
/// What the helper answers
enum : char { READY = 'r', DRAWN = 'd' };

class ScriptText final : public SubtitlesProvider {
	void LoadSubtitles(const char *data, size_t len) override { text.assign(data, len); }
public:
	std::string text;
	void DrawSubtitles(VideoFrame&, double) override { }
	using SubtitlesProvider::LoadSubtitles;
};
}

std::string DrawHelper::GetScript(AssFile& subs) {
	ScriptText script;
	script.LoadSubtitles(&subs);
	// LoadText adds the mark at the beginning again
	return script.text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? script.text.substr(3) : script.text;
}

bool DrawHelper::IsPossible([[maybe_unused]] std::string const& provider) {
#ifdef _WIN32
	// The others can draw in several threads, or aren't slow
	return provider.compare(0, 4, "CSRI") == 0;
#else
	return false;
#endif
}

#ifdef _WIN32
DrawHelper::DrawHelper(std::string const& provider, std::string const& script, int width, int height) {
	Header header{magic, width, height, static_cast<uint32_t>(script.size()), {}};
	if (provider.size() >= sizeof(header.provider)) throw agi::InternalError("Name of the renderer is too long");
	memcpy(header.provider, provider.data(), provider.size());

	uint64_t size = sizeof(header) + std::max<uint64_t>(script.size(), static_cast<uint64_t>(width) * height * 4);
	SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
	mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &inheritable, PAGE_READWRITE, static_cast<DWORD>(size >> 32), static_cast<DWORD>(size), nullptr);
	if (mapping) shared = static_cast<unsigned char *>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0));
	if (!shared) {
		if (mapping) CloseHandle(mapping);
		throw agi::EnvironmentError("Not enough memory to draw in parallel");
	}
	memcpy(shared, &header, sizeof(header));
	memcpy(shared + sizeof(header), script.data(), script.size());

	try {
		std::wstring program(32768, 0);
		program.resize(GetModuleFileNameW(nullptr, program.data(), static_cast<DWORD>(program.size())));
		process = std::make_unique<ChildProcess>(std::vector<std::string>{agi::fs::path(program).string(), draw_helper_argument, std::to_string(reinterpret_cast<uintptr_t>(mapping))}, "", mapping);
		char answer = 0;
		if (!process->Read(&answer, 1) || answer != READY) throw agi::EnvironmentError("The helper for drawing could not be started");
	}
	catch (...) {
		process.reset();
		UnmapViewOfFile(shared);
		CloseHandle(mapping);
		throw;
	}
}

DrawHelper::~DrawHelper() {
	process.reset();
	UnmapViewOfFile(shared);
	CloseHandle(mapping);
}

bool DrawHelper::Draw(VideoFrame& frame, double time) {
	size_t size = static_cast<size_t>(frame.width) * frame.height * 4;
	auto header = reinterpret_cast<const Header *>(shared);
	if (header->width != frame.width || header->height != frame.height || frame.data.size() < size) return false;
	memcpy(shared + sizeof(Header), frame.data.data(), size);
	char answer = 0;
	if (!process->Write(&time, sizeof(time)) || !process->Read(&answer, 1) || answer != DRAWN) return false;
	memcpy(frame.data.data(), shared + sizeof(Header), size);
	return true;
}

void DrawHelper::Stop() { process->Stop(); }
size_t DrawHelper::Memory() const { return process->Memory(); }

void RunDrawHelper(std::string const& argument) {
	// Nobody should see it when this process has a problem, the main one goes
	// on without it
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	SetUnhandledExceptionFilter([](EXCEPTION_POINTERS *) -> LONG { TerminateProcess(GetCurrentProcess(), 3); return EXCEPTION_EXECUTE_HANDLER; });

	auto in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
	auto shared = static_cast<unsigned char *>(MapViewOfFile(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(std::stoull(argument))), FILE_MAP_ALL_ACCESS, 0, 0, 0));
	if (!shared) return;
	auto const& header = *reinterpret_cast<const Header *>(shared);
	if (header.magic != magic) return;
	auto answer = [&](char what) {
		DWORD written = 0;
		return WriteFile(out, &what, 1, &written, nullptr) && written == 1;
	};

	auto subs = SubtitlesProviderFactory::GetExactly(header.provider);
	subs->LoadText(std::string(reinterpret_cast<const char *>(shared + sizeof(Header)), header.script_size));
	VideoFrame frame;
	frame.width = header.width;
	frame.height = header.height;
	frame.pitch = header.width * 4;
	frame.flipped = false;
	frame.data.resize(static_cast<size_t>(frame.pitch) * frame.height);
	if (!answer(READY)) return;
	for (;;) {
		double time = 0;
		DWORD read = 0;
		if (!ReadFile(in, &time, sizeof(time), &read, nullptr) || read != sizeof(time)) return;
		memcpy(frame.data.data(), shared + sizeof(Header), frame.data.size());
		subs->DrawSubtitles(frame, time);
		memcpy(shared + sizeof(Header), frame.data.data(), frame.data.size());
		if (!answer(DRAWN)) return;
	}
}
#else
DrawHelper::DrawHelper(std::string const&, std::string const&, int, int) { throw agi::EnvironmentError("Not available"); }
DrawHelper::~DrawHelper() = default;
bool DrawHelper::Draw(VideoFrame&, double) { return false; }
void DrawHelper::Stop() { }
size_t DrawHelper::Memory() const { return 0; }
void RunDrawHelper(std::string const&) { }
#endif
