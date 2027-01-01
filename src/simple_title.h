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
/// @file simple_title.h
/// @brief Page for the name of the song, which is shown before the first sentence

#pragma once

class SimpleView;
class wxPanel;
class wxWindow;

/// Window with the designs and the texts
class TitlePage {
public:
	virtual ~TitlePage() = default;
	virtual wxPanel *Window() = 0;
	/// Show what the file contains
	virtual void Enter() = 0;
	/// Use everything which was typed
	virtual void Leave() = 0;
	/// The file is different now
	virtual void OnChange() = 0;
};

TitlePage *MakeTitlePage(wxWindow *parent, SimpleView& view);
