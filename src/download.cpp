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
/// @file download.cpp
/// @see download.h

#include "download.h"

#include "compat.h"
#include "format.h"

#include <libaegisub/background_runner.h>

#include <chrono>
#include <fstream>
#include <wx/intl.h>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#endif

#ifdef _WIN32
namespace {
/// Closes handles of WinHTTP
struct Handle {
	HINTERNET handle;
	Handle(HINTERNET handle) : handle(handle) { }
	~Handle() { if (handle) WinHttpCloseHandle(handle); }
	Handle(Handle const&) = delete;
	operator HINTERNET() const { return handle; }
};

wxString Reason(DWORD code) {
	switch (code) {
		case ERROR_WINHTTP_NAME_NOT_RESOLVED:
		case ERROR_WINHTTP_CANNOT_CONNECT: return _("The server can't be reached.");
		case ERROR_WINHTTP_TIMEOUT:
		case ERROR_WINHTTP_CONNECTION_ERROR: return _("The connection was lost.");
		case ERROR_WINHTTP_SECURE_FAILURE: return _("The connection isn't secure.");
	}
	return fmt_tl("Network error %d", static_cast<int>(code));
}

/// Shows how far it is
class Meter {
	agi::ProgressSink *ps;
	int64_t all, first = -1;
	std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now(), shown;
public:
	Meter(agi::ProgressSink *ps, int64_t all) : ps(ps), all(all) { }
	void Show(int64_t done) {
		auto now = std::chrono::steady_clock::now();
		if (first < 0) first = done;
		else if (now - shown < std::chrono::milliseconds(300)) return;
		shown = now;
		ps->SetProgress(done, all);
		double seconds = std::chrono::duration<double>(now - begin).count(), speed = (done - first) / std::max(.1, seconds);
		auto text = fmt_tl("%d of %d MB", done / 1000000, all / 1000000);
		if (seconds > 2 && speed > 1000) {
			int left = static_cast<int>((all - done) / speed);
			text += wxString::FromUTF8("  ·  ") + (left < 60 ? _("less than a minute left") : fmt_tl("about %d more minutes", (left + 30) / 60));
		}
		ps->SetMessage(from_wx(text));
	}
};

std::string LoadFrom(std::string const& place, agi::fs::path const& part, int64_t size, agi::ProgressSink *ps) {
	int64_t have = agi::fs::FileExists(part) ? static_cast<int64_t>(agi::fs::Size(part)) : 0;
	if (have == size) return "";
	if (have > size) agi::fs::Remove(part), have = 0;

	auto fail = [] { return from_wx(Reason(GetLastError())); };
	auto address = to_wx(place).ToStdWstring();
	URL_COMPONENTS parts{};
	wchar_t host[256], path[2048];
	parts.dwStructSize = sizeof(parts);
	parts.lpszHostName = host;
	parts.dwHostNameLength = 256;
	parts.lpszUrlPath = path;
	parts.dwUrlPathLength = 2048;
	if (!WinHttpCrackUrl(address.c_str(), 0, 0, &parts)) return fail();

	// WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, which Windows 7 doesn't know
	Handle session = WinHttpOpen(L"Mozilla/5.0", 4, nullptr, nullptr, 0);
	if (!session) session.handle = WinHttpOpen(L"Mozilla/5.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
	if (!session) return fail();
	WinHttpSetTimeouts(session, 10000, 10000, 20000, 30000);
	Handle connection = WinHttpConnect(session, host, parts.nPort, 0);
	if (!connection) return fail();
	Handle request = WinHttpOpenRequest(connection, L"GET", path, nullptr, nullptr, nullptr, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
	if (!request) return fail();
	auto range = L"Range: bytes=" + std::to_wstring(have) + L"-";
	if (!WinHttpSendRequest(request, have ? range.c_str() : nullptr, have ? static_cast<DWORD>(-1) : 0, nullptr, 0, 0, 0)) return fail();
	if (ps->IsCancelled()) return "";
	if (!WinHttpReceiveResponse(request, nullptr)) return fail();
	DWORD status = 0, length = sizeof(status);
	WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &length, nullptr);
	if (status != 200 && status != 206) return from_wx(fmt_tl("The server answered with error %d.", static_cast<int>(status)));
	if (status == 200) have = 0;

	std::ofstream out(part, std::ios::binary | (have ? std::ios::app : std::ios::trunc));
	if (!out) return from_wx(_("The file can't be written."));
	std::vector<char> buffer(256 * 1024);
	Meter meter(ps, size);
	while (have < size) {
		DWORD got = 0;
		if (!WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &got)) return fail();
		if (!got) break;
		out.write(buffer.data(), got);
		if (!out) return from_wx(_("The file can't be written. Is the disk full?"));
		have += got;
		meter.Show(have);
		if (ps->IsCancelled()) return "";
	}
	return have == size ? "" : from_wx(_("The connection was lost."));
}
}

std::string HashFile(agi::fs::path const& file, agi::ProgressSink *ps) {
	std::ifstream in(file, std::ios::binary);
	if (!in) return "";
	BCRYPT_ALG_HANDLE algorithm;
	BCRYPT_HASH_HANDLE hash;
	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return "";
	std::string ret;
	if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
		std::vector<char> buffer(1 << 20);
		int64_t done = 0, all = agi::fs::Size(file);
		bool good = true;
		while (good && in) {
			in.read(buffer.data(), buffer.size());
			good = BCryptHashData(hash, reinterpret_cast<unsigned char *>(buffer.data()), static_cast<ULONG>(in.gcount()), 0) >= 0;
			done += in.gcount();
			if (ps) {
				ps->SetProgress(done, std::max<int64_t>(1, all));
				if (ps->IsCancelled()) good = false;
			}
		}
		unsigned char result[32];
		if (good && BCryptFinishHash(hash, result, sizeof(result), 0) >= 0)
			for (unsigned char byte : result) ret += agi::format("%02x", static_cast<int>(byte));
		BCryptDestroyHash(hash);
	}
	BCryptCloseAlgorithmProvider(algorithm, 0);
	return ret;
}

std::string RunDownload(Download const& download, agi::ProgressSink *ps) {
	agi::fs::CreateDirectory(download.target.parent_path());
	auto part = download.target;
	part += ".part";
	std::string error;
	for (auto const& place : download.places) {
		ps->SetMessage(from_wx(_("Connecting...")));
		// Connections are lost now and then, the rest can still be loaded after that
		for (int attempt = 0; attempt < 4; ++attempt) {
			int64_t before = agi::fs::FileExists(part) ? static_cast<int64_t>(agi::fs::Size(part)) : 0;
			error = LoadFrom(place, part, download.size, ps);
			if (ps->IsCancelled()) return "";
			if (error.empty() || !agi::fs::FileExists(part) || static_cast<int64_t>(agi::fs::Size(part)) == before) break;
		}
		if (!error.empty()) continue;
		ps->SetMessage(from_wx(_("Checking the file...")));
		auto hash = HashFile(part, ps);
		if (ps->IsCancelled()) return "";
		if (hash == download.sha256) {
			if (agi::fs::FileExists(download.target)) agi::fs::Remove(download.target);
			agi::fs::Rename(part, download.target);
			return "";
		}
		error = from_wx(_("The file was damaged on the way."));
		agi::fs::Remove(part);
	}
	return error;
}
#else
std::string HashFile(agi::fs::path const&, agi::ProgressSink *) { return ""; }
std::string RunDownload(Download const&, agi::ProgressSink *) { return from_wx(_("This only works on Windows.")); }
#endif
