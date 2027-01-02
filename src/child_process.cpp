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
/// @file child_process.cpp
/// @see child_process.h

#include "child_process.h"

#include "compat.h"

#include <libaegisub/exception.h>

#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#undef min
#undef max
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifdef _WIN32
namespace {
std::wstring Quote(std::wstring const& arg) {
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

struct Handle {
	HANDLE h = nullptr;
	~Handle() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
	HANDLE Take() { auto ret = h; h = nullptr; return ret; }
};
}

ChildProcess::ChildProcess(std::vector<std::string> const& args, agi::fs::path const& log, void *inherit) {
	std::wstring command;
	for (auto const& arg : args) command += (command.empty() ? L"" : L" ") + Quote(to_wx(arg).ToStdWstring());

	SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
	Handle child_in, child_out, our_in, our_out;
	if (!CreatePipe(&child_in.h, &our_in.h, &inheritable, 8 << 20)) throw agi::EnvironmentError("Could not create a pipe");
	SetHandleInformation(our_in.h, HANDLE_FLAG_INHERIT, 0);
	if (log.empty()) {
		if (!CreatePipe(&our_out.h, &child_out.h, &inheritable, 0)) throw agi::EnvironmentError("Could not create a pipe");
		SetHandleInformation(our_out.h, HANDLE_FLAG_INHERIT, 0);
	}
	else
		child_out.h = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, &inheritable, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

	// Several of them can be started at the same time, and none of them may
	// get the pipes of the others, because those would never be closed then
	std::vector<HANDLE> handles{child_in.h};
	if (child_out.h && child_out.h != INVALID_HANDLE_VALUE) handles.push_back(child_out.h);
	if (inherit) handles.push_back(inherit);
	SIZE_T size = 0;
	InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
	std::vector<char> memory(size);
	auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
	if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size)) throw agi::EnvironmentError("Could not start " + args[0]);
	UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), handles.size() * sizeof(HANDLE), nullptr, nullptr);

	STARTUPINFOEXW start{};
	start.StartupInfo.cb = sizeof(start);
	start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
	start.StartupInfo.hStdInput = child_in.h;
	start.StartupInfo.hStdOutput = child_out.h;
	start.StartupInfo.hStdError = log.empty() ? nullptr : child_out.h;
	start.lpAttributeList = attributes;
	PROCESS_INFORMATION info{};
	bool ok = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &start.StartupInfo, &info);
	DeleteProcThreadAttributeList(attributes);
	if (!ok) throw agi::EnvironmentError("Could not start " + args[0]);
	CloseHandle(info.hThread);
	process = info.hProcess;
	in = our_in.Take();
	out = our_out.Take();
}

bool ChildProcess::Write(const void *data, size_t size) {
	for (auto bytes = static_cast<const char *>(data); size;) {
		DWORD written = 0;
		if (!in || !WriteFile(in, bytes, static_cast<DWORD>(std::min<size_t>(size, 1 << 22)), &written, nullptr)) return false;
		bytes += written;
		size -= written;
	}
	return true;
}

bool ChildProcess::Read(void *data, size_t size) {
	for (auto bytes = static_cast<char *>(data); size;) {
		DWORD read = 0;
		if (!out || !ReadFile(out, bytes, static_cast<DWORD>(std::min<size_t>(size, 1 << 22)), &read, nullptr) || !read) return false;
		bytes += read;
		size -= read;
	}
	return true;
}

void ChildProcess::CloseInput() {
	if (in) CloseHandle(in);
	in = nullptr;
}

bool ChildProcess::Wait(int timeout) {
	if (out) CloseHandle(out);
	out = nullptr;
	if (!process) return false;
	if (WaitForSingleObject(process, timeout < 0 ? INFINITE : static_cast<DWORD>(timeout)) == WAIT_TIMEOUT) {
		TerminateProcess(process, 1);
		WaitForSingleObject(process, 5000);
	}
	DWORD code = 1;
	GetExitCodeProcess(process, &code);
	CloseHandle(process);
	process = nullptr;
	return code == 0;
}

void ChildProcess::Stop() {
	if (process) TerminateProcess(process, 1);
}

size_t ChildProcess::Memory() const {
	PROCESS_MEMORY_COUNTERS_EX used{};
	used.cb = sizeof(used);
	if (!process || !GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&used), sizeof(used))) return 0;
	return used.PrivateUsage;
}
#else
ChildProcess::ChildProcess(std::vector<std::string> const& args, agi::fs::path const& log, void *) {
	int to[2], from[2] = {-1, -1};
	if (::pipe(to) || (log.empty() && ::pipe(from))) throw agi::EnvironmentError("Could not create a pipe");
	signal(SIGPIPE, SIG_IGN);
	process = fork();
	if (process == 0) {
		int messages = log.empty() ? from[1] : open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
		dup2(to[0], 0);
		dup2(messages, 1);
		if (!log.empty()) dup2(messages, 2);
		for (int fd = 3; fd < 256; ++fd) close(fd);
		std::vector<char *> argv;
		for (auto const& arg : args) argv.push_back(const_cast<char *>(arg.c_str()));
		argv.push_back(nullptr);
		execvp(argv[0], argv.data());
		_exit(127);
	}
	close(to[0]);
	if (log.empty()) close(from[1]);
	in = to[1];
	out = from[0];
}

bool ChildProcess::Write(const void *data, size_t size) {
	for (auto bytes = static_cast<const char *>(data); size;) {
		auto written = write(in, bytes, size);
		if (written <= 0) return false;
		bytes += written;
		size -= written;
	}
	return true;
}

bool ChildProcess::Read(void *data, size_t size) {
	for (auto bytes = static_cast<char *>(data); size;) {
		auto got = read(out, bytes, size);
		if (got <= 0) return false;
		bytes += got;
		size -= got;
	}
	return true;
}

void ChildProcess::CloseInput() {
	if (in >= 0) close(in);
	in = -1;
}

bool ChildProcess::Wait(int timeout) {
	if (out >= 0) close(out);
	out = -1;
	if (process < 0) return false;
	int code = 1;
	for (int waited = 0; timeout >= 0 && waitpid(process, &code, WNOHANG) == 0; waited += 10) {
		if (waited >= timeout) kill(process, SIGKILL), timeout = -1;
		else usleep(10000);
	}
	if (timeout < 0) waitpid(process, &code, 0);
	process = -1;
	return WIFEXITED(code) && WEXITSTATUS(code) == 0;
}

void ChildProcess::Stop() {
	if (process > 0) kill(process, SIGKILL);
}

size_t ChildProcess::Memory() const { return 0; }
#endif

bool ChildProcess::Finish(int timeout) {
	CloseInput();
	return Wait(timeout);
}

void ChildProcess::Kill() {
	Stop();
	CloseInput();
	Wait(-1);
}
