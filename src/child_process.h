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
/// @file child_process.h
/// @brief Programs which get data through a pipe

#pragma once

#include <libaegisub/fs.h>

#include <string>
#include <vector>

/// A program without a window which reads from a pipe
class ChildProcess {
#ifdef _WIN32
	void *in = nullptr, *out = nullptr, *process = nullptr;
#else
	int in = -1, out = -1, process = -1;
#endif
	/// Wait and forget the process, kill it after some milliseconds
	bool Wait(int timeout);
	void CloseInput();

public:
	/// @param args The program and its arguments
	/// @param log File for everything the program writes. If empty, its output can be read.
	/// @param inherit Another handle which the program can use, only for Windows
	ChildProcess(std::vector<std::string> const& args, agi::fs::path const& log, void *inherit = nullptr);
	~ChildProcess() { Kill(); }
	ChildProcess(ChildProcess const&) = delete;
	ChildProcess& operator=(ChildProcess const&) = delete;

	bool Write(const void *data, size_t size);
	bool Read(void *data, size_t size);

	/// Close the input and wait for the program to finish
	/// @param timeout In milliseconds, it's ended by force after that. Negative to wait forever.
	/// @return Did it finish without an error?
	bool Finish(int timeout = -1);
	/// End it by force
	void Kill();
	/// Only end it, for another thread which waits for it
	void Stop();
	/// Memory which it uses in bytes, or 0 if nobody knows
	size_t Memory() const;
};
