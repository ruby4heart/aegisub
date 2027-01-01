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
/// @file listen.h
/// @brief Listens to a song: where is which word, and what is sung?
///
/// Everything happens on this computer. The networks are run by ONNX Runtime:
/// Spleeter takes the voice out of the music, SenseVoice recognises the text.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace hearing {
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };
/// The user wants to stop
struct Cancelled { };

/// Called with what has been done, from 0 to 1. Returns false to stop.
using Progress = std::function<bool (double)>;

/// Any sound with two channels
struct Source {
	int rate = 0;
	int64_t length = 0; ///< In samples
	/// Silence outside of the sound
	std::function<void (int64_t start, int64_t count, float *left, float *right)> read;
};

struct Files {
	std::filesystem::path runtime;  ///< onnxruntime.dll
	std::filesystem::path voice, music; ///< Networks which separate them
	std::filesystem::path words;    ///< Network for the recognition
	std::filesystem::path tokens;
};

/// A part of a song, prepared for the recognition
struct Heard {
	double start = 0;            ///< In seconds
	std::vector<float> voice;    ///< 16000 samples per second
	std::vector<float> mixed;    ///< The voice and the music
	bool empty() const { return voice.empty(); }
};

/// A line of text with a known text
struct Line {
	std::vector<std::string> syllables; ///< As they should be highlighted
	int from = 0, to = 0;               ///< Where to search in milliseconds, anywhere if both are 0
	// The result, in milliseconds
	int start = 0, end = 0;             ///< Both 0 if it could not be found
	std::vector<int> times;             ///< Start of every syllable
	float fit = 0;                      ///< How well the sound fits, 0 is perfect
	bool doubtful = false;              ///< Does a part of the text sound like something else?
};

enum class Language { AUTO = 0, CHINESE = 3, ENGLISH = 4, CANTONESE = 7, JAPANESE = 11, KOREAN = 12 };

class Listener {
	struct Impl;
	std::unique_ptr<Impl> impl;
public:
	/// Load what is needed
	/// @throws Error
	Listener(Files const& files);
	~Listener();

	/// Take the voice out of the music
	/// @param voice Gets the voice. Called with pieces of sound with 44100 samples per second.
	/// @param music Gets everything else
	using Sink = std::function<void (const float *left, const float *right, size_t count)>;
	void Separate(Source const& source, double start, double end, Sink const& voice, Sink const& music, Progress const& progress);

	/// Prepare a part of the sound for the functions below
	Heard Hear(Source const& source, double start, double end, Progress const& progress);

	/// Find the times of lines which are sung in this order
	/// @param simplify Turns traditional characters into simplified ones, which is what the network knows
	void Align(Heard const& heard, std::vector<Line>& lines, std::function<std::u32string (std::u32string const&)> const& simplify, Progress const& progress);

	/// Write down what is sung or said
	std::vector<Line> Write(Heard const& heard, Language language, Progress const& progress);

	/// What the last function thinks it was
	Language GetLanguage() const;
};

/// Which languages the text can be in
std::vector<Language> GuessLanguages(std::vector<Line> const& lines);
}
