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
/// @file listen.cpp
/// @see listen.h

#include "listen.h"

#include "sound.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <numbers>
#include <numeric>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

// Notes for a checker which only exists in Microsoft's compiler
#ifdef __MINGW32__
#include <sal.h>
#ifndef _Frees_ptr_opt_
#define _Frees_ptr_opt_
#endif
#ifndef _stdcall
#define _stdcall __stdcall
#endif
#endif
#include "onnxruntime_c_api.h"

namespace hearing {
namespace {
constexpr int rate = 16000;       ///< What the recognition wants
constexpr int music_rate = 44100; ///< What the separation wants
constexpr double frame = .06;     ///< One result of the recognition in seconds
constexpr int onset_hop = rate / 100;

std::u32string Decode(std::string const& s) {
	std::u32string ret;
	for (size_t i = 0; i < s.size();) {
		unsigned char c = s[i];
		int more = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
		char32_t value = more == 0 ? c : c & (0x3F >> more);
		for (++i; more > 0 && i < s.size(); --more, ++i) value = value << 6 | (s[i] & 0x3F);
		ret += value;
	}
	return ret;
}

bool IsHan(char32_t c) { return (c >= 0x3400 && c < 0xA000) || (c >= 0xF900 && c < 0xFB00) || (c >= 0x20000 && c < 0x32000) || c == 0x3005; }
bool IsKana(char32_t c) { return c >= 0x3041 && c <= 0x30FF && c != 0x30FB; }
bool IsHangul(char32_t c) { return c >= 0xAC00 && c < 0xD7B0; }
bool IsLetter(char32_t c) { return (c >= 'a' && c <= 'z') || (c >= 0xC0 && c < 0x250) || (c >= 0x400 && c < 0x530); }

char32_t Lower(char32_t c) {
	if (c >= 0xFF01 && c <= 0xFF5E) c -= 0xFEE0; // Full-width forms
	if (c >= 'A' && c <= 'Z') return c + 32;
	if ((c >= 0xC0 && c < 0xDF && c != 0xD7) || (c >= 0x410 && c < 0x430)) return c + 32;
	return c == 0x2019 || c == 0x2018 ? U'\'' : c;
}

// ------------------------------------------------------------ The networks

class Runtime {
	const OrtApi *api = nullptr;
	OrtEnv *env = nullptr;
	OrtSessionOptions *options = nullptr;
	OrtMemoryInfo *memory = nullptr;

	void Check(OrtStatus *status) const {
		if (!status) return;
		std::string message = api->GetErrorMessage(status);
		api->ReleaseStatus(status);
		throw Error(message);
	}
public:
	Runtime(std::filesystem::path const& file) {
		using Getter = const OrtApiBase *(ORT_API_CALL *)();
#ifdef _WIN32
		// Windows brings an old version, so it has to be exactly this file
		auto library = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
		if (!library) throw Error(GetLastError() == ERROR_MOD_NOT_FOUND ? "runtime" : "onnxruntime.dll: " + std::to_string(GetLastError()));
		auto get = reinterpret_cast<Getter>(reinterpret_cast<void *>(GetProcAddress(library, "OrtGetApiBase")));
#else
		auto library = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
		if (!library) throw Error(dlerror());
		auto get = reinterpret_cast<Getter>(dlsym(library, "OrtGetApiBase"));
#endif
		if (!get || !(api = get()->GetApi(ORT_API_VERSION))) throw Error("onnxruntime: wrong version");
		Check(api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "aegisub", &env));
		Check(api->DisableTelemetryEvents(env));
		Check(api->CreateSessionOptions(&options));
		// One core stays free for everything else
		int cores = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 1, 1, 8);
		Check(api->SetIntraOpNumThreads(options, cores));
		Check(api->SetSessionGraphOptimizationLevel(options, ORT_ENABLE_ALL));
		Check(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory));
	}
	~Runtime() {
		if (!api) return;
		if (memory) api->ReleaseMemoryInfo(memory);
		if (options) api->ReleaseSessionOptions(options);
		if (env) api->ReleaseEnv(env);
	}
	Runtime(Runtime const&) = delete;

	struct Tensor {
		OrtValue *value = nullptr;
		const OrtApi *api = nullptr;
		std::vector<int64_t> shape;
		float *data = nullptr;
		Tensor() = default;
		Tensor(Tensor&& other) { *this = std::move(other); }
		Tensor& operator=(Tensor&& other) {
			std::swap(value, other.value);
			std::swap(api, other.api);
			std::swap(shape, other.shape);
			std::swap(data, other.data);
			return *this;
		}
		~Tensor() { if (value) api->ReleaseValue(value); }
	};

	template<typename T>
	Tensor Make(T *data, size_t count, std::vector<int64_t> shape) const {
		Tensor ret;
		ret.api = api;
		ret.shape = std::move(shape);
		Check(api->CreateTensorWithDataAsOrtValue(memory, data, count * sizeof(T), ret.shape.data(), ret.shape.size(),
			std::is_same_v<T, float> ? ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT : ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32, &ret.value));
		return ret;
	}

	class Network {
		Runtime const& runtime;
		OrtSession *session = nullptr;
		std::vector<std::string> inputs, outputs;
	public:
		Network(Runtime const& runtime, std::filesystem::path const& file) : runtime(runtime) {
			auto api = runtime.api;
			runtime.Check(api->CreateSession(runtime.env, file.c_str(), runtime.options, &session));
			OrtAllocator *allocator;
			runtime.Check(api->GetAllocatorWithDefaultOptions(&allocator));
			auto names = [&](auto count, auto name, std::vector<std::string>& out) {
				size_t n = 0;
				runtime.Check(count(session, &n));
				for (size_t i = 0; i < n; ++i) {
					char *text;
					runtime.Check(name(session, i, allocator, &text));
					out.push_back(text);
					allocator->Free(allocator, text);
				}
			};
			names(api->SessionGetInputCount, api->SessionGetInputName, inputs);
			names(api->SessionGetOutputCount, api->SessionGetOutputName, outputs);
		}
		~Network() { if (session) runtime.api->ReleaseSession(session); }
		Network(Network const&) = delete;

		std::string Meta(const char *key) const {
			auto api = runtime.api;
			OrtModelMetadata *meta;
			runtime.Check(api->SessionGetModelMetadata(session, &meta));
			OrtAllocator *allocator;
			char *text = nullptr;
			auto status = api->GetAllocatorWithDefaultOptions(&allocator);
			if (!status) status = api->ModelMetadataLookupCustomMetadataMap(meta, allocator, key, &text);
			api->ReleaseModelMetadata(meta);
			runtime.Check(status);
			std::string ret = text ? text : "";
			if (text) allocator->Free(allocator, text);
			return ret;
		}

		Tensor Run(std::initializer_list<Tensor const*> in) const {
			auto api = runtime.api;
			std::vector<const OrtValue *> values;
			for (auto t : in) values.push_back(t->value);
			std::vector<const char *> in_names;
			for (auto const& name : inputs) in_names.push_back(name.c_str());
			if (values.size() != inputs.size() || outputs.empty()) throw Error("unknown network");
			const char *out_name = outputs[0].c_str();
			Tensor ret;
			ret.api = api;
			runtime.Check(api->Run(session, nullptr, in_names.data(), values.data(), values.size(), &out_name, 1, &ret.value));
			OrtTensorTypeAndShapeInfo *info;
			runtime.Check(api->GetTensorTypeAndShape(ret.value, &info));
			size_t dims = 0;
			ONNXTensorElementDataType type;
			auto status = api->GetDimensionsCount(info, &dims);
			ret.shape.resize(dims);
			if (!status) status = api->GetDimensions(info, ret.shape.data(), dims);
			if (!status) status = api->GetTensorElementType(info, &type);
			api->ReleaseTensorTypeAndShapeInfo(info);
			runtime.Check(status);
			if (type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) throw Error("unknown network");
			runtime.Check(api->GetTensorMutableData(ret.value, reinterpret_cast<void **>(&ret.data)));
			return ret;
		}
	};
};

// ------------------------------------------------------------ The features

/// The same features as Kaldi makes them, 80 per 10 ms
class Features {
	static constexpr int size = 512, width = 400, hop = 160, bands = 80;
	Fft fft{size};
	std::vector<std::vector<std::pair<int, float>>> mel;
	std::array<float, width> window;
	std::vector<float> mean, scale;
	int stack, step;

	static std::vector<float> Numbers(std::string const& text) {
		std::vector<float> ret;
		for (size_t i = 0; i < text.size();) {
			size_t end = std::min(text.find(',', i), text.size());
			ret.push_back(std::stof(text.substr(i, end - i)));
			i = end + 1;
		}
		return ret;
	}
public:
	Features(Runtime::Network const& network) {
		mean = Numbers(network.Meta("neg_mean"));
		scale = Numbers(network.Meta("inv_stddev"));
		stack = std::stoi(network.Meta("lfr_window_size"));
		step = std::stoi(network.Meta("lfr_window_shift"));
		if (stack < 1 || step < 1 || static_cast<int>(mean.size()) != stack * bands || scale.size() != mean.size()) throw Error("unknown network");
		for (int i = 0; i < width; ++i) window[i] = static_cast<float>(.54 - .46 * std::cos(2 * std::numbers::pi * i / (width - 1)));
		auto to_mel = [](double f) { return 1127 * std::log(1 + f / 700); };
		double low = to_mel(20), high = to_mel(rate / 2), distance = (high - low) / (bands + 1);
		mel.resize(bands);
		for (int b = 0; b < bands; ++b) {
			double left = low + b * distance, middle = left + distance, right = middle + distance;
			for (int i = 0; i < size / 2; ++i) {
				double f = to_mel(static_cast<double>(i) * rate / size);
				if (f > left && f < right)
					mel[b].emplace_back(i, static_cast<float>(f <= middle ? (f - left) / (middle - left) : (right - f) / (right - middle)));
			}
		}
	}

	int Width() const { return stack * bands; }

	/// @return One row per 60 ms
	std::vector<float> Get(const float *sound, size_t count) const {
		int frames = count < width ? 0 : 1 + static_cast<int>((count - width) / hop);
		if (!frames) return {};
		std::vector<float> all(frames * bands);
		std::vector<std::complex<float>> data(size);
		for (int n = 0; n < frames; ++n) {
			const float *in = sound + n * hop;
			double sum = 0;
			for (int i = 0; i < width; ++i) sum += in[i];
			float middle = static_cast<float>(sum / width);
			std::fill(data.begin(), data.end(), 0.f);
			for (int i = 0; i < width; ++i) {
				float here = in[i] - middle, before = in[std::max(0, i - 1)] - middle;
				data[i] = (here - .97f * before) * 32768 * window[i];
			}
			fft.Forward(data.data());
			for (int b = 0; b < bands; ++b) {
				float energy = 0;
				for (auto [i, weight] : mel[b]) energy += std::norm(data[i]) * weight;
				all[n * bands + b] = std::log(std::max(energy, 1.1920929e-07f));
			}
		}
		// Several of them together are one row
		int before = (stack - 1) / 2, rows = (frames + step - 1) / step;
		std::vector<float> ret(static_cast<size_t>(rows) * Width());
		for (int r = 0; r < rows; ++r)
			for (int s = 0; s < stack; ++s) {
				int n = std::clamp(r * step + s - before, 0, frames - 1);
				for (int b = 0; b < bands; ++b) {
					int k = s * bands + b;
					ret[r * Width() + k] = (all[n * bands + b] + mean[k]) * scale[k];
				}
			}
		return ret;
	}
};

/// Numbers of the text pieces of the network
class Tokens {
	std::unordered_map<std::string, int> numbers;
public:
	std::vector<std::string> texts;
	Tokens(std::filesystem::path const& file) {
		std::ifstream in(file, std::ios::binary);
		std::string row;
		while (std::getline(in, row)) {
			if (!row.empty() && row.back() == '\r') row.pop_back();
			auto space = row.rfind(' ');
			if (space == std::string::npos) continue;
			texts.push_back(row.substr(0, space));
			numbers.emplace(texts.back(), static_cast<int>(texts.size()) - 1);
		}
		if (texts.size() < 1000) throw Error("tokens");
	}
	int Find(std::string const& text) const {
		auto it = numbers.find(text);
		return it == numbers.end() ? -1 : it->second;
	}
	/// Split a word into the pieces of the network
	std::vector<int> Split(std::string const& word) const {
		std::vector<std::string> parts;
		for (size_t i = 0; i < word.size();) {
			size_t n = 1;
			while (i + n < word.size() && (word[i + n] & 0xC0) == 0x80) ++n;
			parts.push_back(word.substr(i, n));
			i += n;
		}
		while (parts.size() > 1) {
			int best = -1;
			size_t at = 0;
			for (size_t i = 0; i + 1 < parts.size(); ++i) {
				int n = Find(parts[i] + parts[i + 1]);
				if (n >= 0 && (best < 0 || n < best)) best = n, at = i;
			}
			if (best < 0) break;
			parts[at] += parts[at + 1];
			parts.erase(parts.begin() + at + 1);
		}
		std::vector<int> ret;
		for (auto const& part : parts)
			if (int n = Find(part); n >= 0) ret.push_back(n);
		return ret;
	}
};

const std::pair<Language, const char *> languages[] = {
	{Language::CHINESE, "<|zh|>"}, {Language::ENGLISH, "<|en|>"}, {Language::CANTONESE, "<|yue|>"},
	{Language::JAPANESE, "<|ja|>"}, {Language::KOREAN, "<|ko|>"}};
constexpr int special = 3; ///< The first ones aren't text
}

// ------------------------------------------------------------ Listener

struct Listener::Impl {
	Files files;
	Runtime runtime;
	std::unique_ptr<Runtime::Network> voice, music, words;
	std::unique_ptr<Features> features;
	std::unique_ptr<Tokens> tokens;
	Language language = Language::AUTO;

	Heard const* heard = nullptr;       ///< What the functions are about

	Impl(Files const& files) : files(files), runtime(files.runtime) { }

	Runtime::Network& Get(std::unique_ptr<Runtime::Network>& network, std::filesystem::path const& file) {
		if (!network) network = std::make_unique<Runtime::Network>(runtime, file);
		return *network;
	}

	void LoadWords() {
		auto& network = Get(words, files.words);
		if (!features) features = std::make_unique<Features>(network);
		if (!tokens) tokens = std::make_unique<Tokens>(files.tokens);
	}

	/// Logarithms of the probabilities
	struct Result {
		int rows = 0, width = 0;
		std::vector<float> data;
		const float *Row(int n) const { return data.data() + static_cast<size_t>(n) * width; }
	};
	Result Recognise(const float *sound, size_t count, Language lang, bool punctuation) {
		std::vector<float> longer;
		if (count < rate / 2) {
			longer.assign(sound, sound + count);
			longer.resize(rate / 2);
			sound = longer.data();
			count = longer.size();
		}
		auto in = features->Get(sound, count);
		int width = features->Width();
		int32_t rows = static_cast<int32_t>(in.size() / width), number = static_cast<int32_t>(lang), norm = std::stoi(words->Meta(punctuation ? "with_itn" : "without_itn"));
		auto x = runtime.Make(in.data(), in.size(), {1, rows, width});
		auto a = runtime.Make(&rows, 1, {1}), b = runtime.Make(&number, 1, {1}), c = runtime.Make(&norm, 1, {1});
		auto out = words->Run({&x, &a, &b, &c});
		if (out.shape.size() != 3) throw Error("unknown network");
		Result ret;
		ret.rows = static_cast<int>(out.shape[1]);
		ret.width = static_cast<int>(out.shape[2]);
		ret.data.assign(out.data, out.data + static_cast<size_t>(ret.rows) * ret.width);
		for (int r = 0; r < ret.rows; ++r) {
			float *row = ret.data.data() + static_cast<size_t>(r) * ret.width;
			float top = *std::max_element(row, row + ret.width);
			double sum = 0;
			for (int i = 0; i < ret.width; ++i) sum += std::exp(row[i] - top);
			float less = top + static_cast<float>(std::log(sum));
			for (int i = 0; i < ret.width; ++i) row[i] -= less;
		}
		return ret;
	}

	/// Which one of the languages is it?
	Language Vote(std::vector<Language> const& possible) {
		if (possible.size() == 1) return possible[0];
		// The parts with the loudest voice tell the most
		constexpr int size = 12 * rate;
		std::vector<std::pair<double, size_t>> parts;
		for (size_t i = 0; i < heard->voice.size(); i += size) {
			double sum = 0;
			size_t end = std::min(heard->voice.size(), i + size);
			for (size_t k = i; k < end; ++k) sum += static_cast<double>(heard->voice[k]) * heard->voice[k];
			parts.emplace_back(-sum, i);
		}
		std::sort(parts.begin(), parts.end());
		std::map<Language, double> votes;
		for (size_t p = 0; p < std::min<size_t>(4, parts.size()); ++p) {
			size_t from = parts[p].second, count = std::min<size_t>(size, heard->voice.size() - from);
			for (auto sound : {&heard->voice, &heard->mixed}) {
				auto result = Recognise(sound->data() + from, count, Language::AUTO, false);
				if (!result.rows) continue;
				for (auto [lang, name] : languages)
					if (std::find(possible.begin(), possible.end(), lang) != possible.end())
						votes[lang] += std::max(-8.f, result.Row(0)[tokens->Find(name)]);
			}
		}
		auto best = possible[0];
		for (auto [lang, points] : votes)
			if (points > votes[best]) best = lang;
		return best;
	}

	/// Recognise everything in pieces
	/// @param punctuation Write the voice alone with punctuation and digits
	/// @param use Gets the results for the voice and for everything together, for frames from first on
	void Everything(Language lang, bool punctuation, std::function<void (Result const& a, Result const& b, int from, int to, int first)> const& use, Progress const& progress) {
		constexpr int step = 20 * rate, more = 3 * rate, per_frame = static_cast<int>(rate * frame);
		static_assert(step % 960 != 1);
		int size = static_cast<int>(heard->voice.size());
		for (int i = 0; i < size; i += step / per_frame * per_frame) {
			int part = step / per_frame * per_frame;
			int a = std::max(0, i - more / per_frame * per_frame), b = std::min(size, i + part + more);
			auto voice = Recognise(heard->voice.data() + a, b - a, lang, punctuation);
			if (!progress((i + part / 2.) / size)) throw Cancelled();
			auto all = Recognise(heard->mixed.data() + a, b - a, lang, false);
			// The first four tell about the language and so on
			int from = 4 + (i - a) / per_frame, to = std::min(from + part / per_frame, std::min(voice.rows, all.rows));
			if (to > from) use(voice, all, from, to, i / per_frame);
			if (!progress(std::min(1., static_cast<double>(i + part) / size))) throw Cancelled();
		}
	}

	int Frames() const { return static_cast<int>(heard->voice.size() / (rate * frame)) + 1; }

	/// Where the voice stops after the last word of a line
	static int FindEnd(std::vector<float> const& loud, int from, int limit) {
		int size = static_cast<int>(loud.size());
		limit = std::min(limit, size);
		if (from >= limit) return std::max(from, 0);
		float most = -200;
		for (int i = std::max(0, from - 15); i < std::min(from + 50, limit); ++i) most = std::max(most, loud[i]);
		int quiet = 0, at = from;
		for (; at < limit; ++at) {
			quiet = loud[at] < most - 20 ? quiet + 1 : 0;
			if (quiet >= 12) return at - quiet + 1;
		}
		return at;
	}
};

Listener::Listener(Files const& files) : impl(std::make_unique<Impl>(files)) { }
Listener::~Listener() = default;
Language Listener::GetLanguage() const { return impl->language; }

void Listener::Separate(Source const& source, double start, double end, Sink const& voice, Sink const& music, Progress const& progress) {
	constexpr int size = 4096, hop = 1024, bins = 1024, block = 512;
	auto& voice_network = impl->Get(impl->voice, impl->files.voice);
	auto& music_network = impl->Get(impl->music, impl->files.music);

	int64_t first = std::llround(start * source.rate), last = std::min(source.length, static_cast<int64_t>(std::llround(end * source.rate)));
	int64_t wanted = std::max<int64_t>(0, std::llround((last - first) * static_cast<double>(music_rate) / source.rate));
	if (!wanted) return;

	// Sound with the right sample rate
	std::vector<float> in[2];
	Resampler change[2] = {Resampler(source.rate, music_rate), Resampler(source.rate, music_rate)};
	int64_t read = first;
	std::vector<float> raw[2];
	auto fill = [&](size_t count) {
		while (in[0].size() < count) {
			int64_t n = source.rate;
			raw[0].assign(n, 0);
			raw[1].assign(n, 0);
			source.read(read, n, raw[0].data(), raw[1].data());
			if (read + n > last)
				for (int c = 0; c < 2; ++c) std::fill(raw[c].begin() + std::max<int64_t>(0, last - read), raw[c].end(), 0.f);
			read += n;
			for (int c = 0; c < 2; ++c) {
				if (source.rate == music_rate) in[c].insert(in[c].end(), raw[c].begin(), raw[c].end());
				else change[c].Push(raw[c].data(), raw[c].size(), in[c]);
			}
		}
	};
	// Silence first, so that every sample is in four windows
	for (auto& samples : in) samples.assign(size, 0);

	Fft fft(size);
	std::vector<float> window(size);
	for (int i = 0; i < size; ++i) window[i] = static_cast<float>(.5 - .5 * std::cos(2 * std::numbers::pi * i / size));
	// Sum of the squares of four windows which overlap
	constexpr float total = 1.5f;

	std::vector<std::vector<std::complex<float>>> spectra(block, std::vector<std::complex<float>>(size));
	std::vector<float> levels(2 * block * bins);
	std::vector<std::complex<float>> tail(size), sum(block * hop + size), part(size);
	std::vector<float> before[2], out[4];
	int64_t given = -size;
	while (given < wanted) {
		fill(block * hop + size);
		for (int f = 0; f < block; ++f) {
			auto& data = spectra[f];
			for (int i = 0; i < size; ++i) data[i] = {in[0][f * hop + i] * window[i], in[1][f * hop + i] * window[i]};
			fft.Forward(data.data());
			for (int i = 0; i < bins; ++i) {
				auto a = data[i], b = std::conj(data[(size - i) % size]);
				levels[f * bins + i] = std::abs(a + b) / 2;
				levels[(block + f) * bins + i] = std::abs(a - b) / 2;
			}
		}
		for (int c = 0; c < 2; ++c) {
			before[c].assign(in[c].begin(), in[c].begin() + block * hop);
			in[c].erase(in[c].begin(), in[c].begin() + block * hop);
		}

		// The networks tell how loud both of them are at every frequency
		auto tensor = impl->runtime.Make(levels.data(), levels.size(), {2, 1, block, bins});
		auto v = voice_network.Run({&tensor}), m = music_network.Run({&tensor});
		auto count = [](auto const& t) { return std::accumulate(t.shape.begin(), t.shape.end(), int64_t{1}, std::multiplies<>()); };
		if (count(v) != static_cast<int64_t>(levels.size()) || count(m) != static_cast<int64_t>(levels.size())) throw Error("unknown network");

		std::fill(sum.begin(), sum.end(), 0.f);
		std::copy(tail.begin(), tail.end(), sum.begin());
		for (int f = 0; f < block; ++f) {
			auto& data = spectra[f];
			std::fill(part.begin(), part.end(), 0.f);
			for (int i = 0; i < bins; ++i) {
				auto a = data[i], b = std::conj(data[(size - i) % size]);
				auto left = (a + b) * .5f, right = (a - b) * .5f; // The right one is turned by 90 degrees
				float mask[2];
				for (int c = 0; c < 2; ++c) {
					size_t at = (c * block + f) * static_cast<size_t>(bins) + i;
					float x = v.data[at] * v.data[at] + 5e-11f, y = m.data[at] * m.data[at] + 5e-11f;
					mask[c] = x / (x + y);
				}
				left *= mask[0];
				right *= mask[1];
				part[i] = left + right;
				if (i) part[size - i] = std::conj(left) - std::conj(right);
			}
			fft.Backward(part.data());
			for (int i = 0; i < size; ++i) sum[f * hop + i] += part[i] * (window[i] / (size * total));
		}
		std::copy(sum.end() - size, sum.end(), tail.begin());

		for (auto& samples : out) samples.clear();
		for (int i = 0; i < block * hop; ++i) {
			if (given + i < 0 || given + i >= wanted) continue;
			float left = sum[i].real(), right = sum[i].imag();
			out[0].push_back(left);
			out[1].push_back(right);
			// Both of them together are the sound as it was
			out[2].push_back(before[0][i] - left);
			out[3].push_back(before[1][i] - right);
		}
		if (voice) voice(out[0].data(), out[1].data(), out[0].size());
		if (music) music(out[2].data(), out[3].data(), out[2].size());
		given += block * hop;
		if (!progress(std::min(1., static_cast<double>(given) / wanted))) throw Cancelled();
	}
}

Heard Listener::Hear(Source const& source, double start, double end, Progress const& progress) {
	Heard ret;
	ret.start = start;
	Resampler voice(music_rate, rate), all(music_rate, rate);
	std::vector<float> voice_part, mono;
	Separate(source, start, end, [&](const float *left, const float *right, size_t count) {
		voice_part.resize(count);
		for (size_t i = 0; i < count; ++i) voice_part[i] = (left[i] + right[i]) / 2;
		voice.Push(voice_part.data(), count, ret.voice);
	}, [&](const float *left, const float *right, size_t count) {
		mono.resize(count);
		for (size_t i = 0; i < count; ++i) mono[i] = (left[i] + right[i]) / 2 + voice_part[i];
		all.Push(mono.data(), count, ret.mixed);
	}, progress);
	voice.Finish(ret.voice);
	all.Finish(ret.mixed);
	ret.mixed.resize(ret.voice.size());
	return ret;
}

std::vector<Language> GuessLanguages(std::vector<Line> const& lines) {
	int han = 0, kana = 0, hangul = 0, letters = 0;
	for (auto const& line : lines)
		for (auto const& syllable : line.syllables)
			for (char32_t c : Decode(syllable)) {
				han += IsHan(c);
				kana += IsKana(c);
				hangul += IsHangul(c);
				letters += IsLetter(Lower(c));
			}
	if (kana * 8 > han && kana > 3) return {Language::JAPANESE};
	if (hangul > han) return {Language::KOREAN};
	if (han * 3 > letters) return {Language::CHINESE, Language::CANTONESE};
	return {Language::ENGLISH};
}

namespace {
/// A piece of the text whose time is searched
struct Piece {
	int token;
	int line;
	double at; ///< Position in the line, in characters
};

/// Everything in a line which can be heard
std::vector<Piece> FindPieces(Line const& line, int number, Tokens const& tokens, Language language, std::function<std::u32string (std::u32string const&)> const& simplify) {
	std::u32string text;
	for (auto const& syllable : line.syllables) text += Decode(syllable);
	std::vector<Piece> ret;
	auto encode = [](std::u32string const& text) {
		std::string ret;
		for (char32_t c : text) {
			if (c < 0x80) ret += static_cast<char>(c);
			else if (c < 0x800) ret += static_cast<char>(0xC0 | c >> 6), ret += static_cast<char>(0x80 | (c & 63));
			else if (c < 0x10000) ret += static_cast<char>(0xE0 | c >> 12), ret += static_cast<char>(0x80 | (c >> 6 & 63)), ret += static_cast<char>(0x80 | (c & 63));
			else ret += static_cast<char>(0xF0 | c >> 18), ret += static_cast<char>(0x80 | (c >> 12 & 63)), ret += static_cast<char>(0x80 | (c >> 6 & 63)), ret += static_cast<char>(0x80 | (c & 63));
		}
		return ret;
	};
	auto one = [&](char32_t c, size_t at) {
		std::u32string raw(1, c), simple = simplify && IsHan(c) ? simplify(raw) : raw;
		auto const& first = language == Language::JAPANESE ? raw : simple, & second = language == Language::JAPANESE ? simple : raw;
		int token = tokens.Find(encode(first));
		if (token < 0) token = tokens.Find(encode(second));
		if (token >= 0) ret.push_back({token, number, static_cast<double>(at)});
	};
	bool tag = false;
	for (size_t i = 0; i < text.size(); ++i) {
		char32_t c = Lower(text[i]);
		if (c == '{') tag = true;
		if (tag) {
			if (c == '}') tag = false;
			continue;
		}
		if (c == '\\' && i + 1 < text.size()) { ++i; continue; }
		if (IsHan(c) || IsKana(c) || IsHangul(c)) one(c, i);
		else if (c >= '0' && c <= '9') {
			if (language != Language::ENGLISH && language != Language::KOREAN) one(U"零一二三四五六七八九"[c - '0'], i);
		}
		else if (IsLetter(c)) {
			std::u32string word;
			size_t start = i;
			while (i < text.size() && (IsLetter(Lower(text[i])) || (Lower(text[i]) == '\'' && i > start))) word += Lower(text[i++]);
			--i;
			size_t at = start;
			bool first = true;
			for (int token : tokens.Split("\u2581" + encode(word))) {
				ret.push_back({token, number, static_cast<double>(at)});
				// The mark for the beginning of a word isn't in the text
				at += std::max<size_t>(1, Decode(tokens.texts[token]).size() - (first ? 1 : 0));
				first = false;
			}
		}
	}
	return ret;
}
}

/// Average of the five pieces in a row which fit the least
static double Worst(std::vector<double> const& close, int a, int b) {
	int length = std::min(5, b - a);
	double ret = 0;
	for (int i = a; i + length <= b; ++i)
		ret = std::min(ret, std::accumulate(close.begin() + i, close.begin() + i + length, 0.) / length);
	return ret;
}

void Listener::Align(Heard const& heard, std::vector<Line>& lines, std::function<std::u32string (std::u32string const&)> const& simplify, Progress const& progress) {
	impl->heard = &heard;
	impl->LoadWords();
	impl->language = impl->Vote(GuessLanguages(lines));
	if (!progress(.05)) throw Cancelled();

	std::vector<Piece> pieces;
	std::vector<int> first(lines.size() + 1);
	for (size_t i = 0; i < lines.size(); ++i) {
		auto& line = lines[i];
		line.start = line.end = 0;
		line.times.assign(line.syllables.size(), 0);
		line.fit = -99;
		first[i] = static_cast<int>(pieces.size());
		auto more = FindPieces(line, static_cast<int>(i), *impl->tokens, impl->language, simplify);
		pieces.insert(pieces.end(), more.begin(), more.end());
	}
	int count = first.back() = static_cast<int>(pieces.size());
	if (!count) return;

	// Only what is in the text matters
	std::vector<int> wanted;
	for (auto const& piece : pieces) wanted.push_back(piece.token);
	std::sort(wanted.begin(), wanted.end());
	wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
	int columns = static_cast<int>(wanted.size()), rows = 0, most = impl->Frames();
	int states = 2 * count + 1;
	if (static_cast<int64_t>(most) * states > 1200000000) throw Error("long");
	std::vector<float> sound(static_cast<size_t>(most) * columns, -30.f), silence(most, 0.f), other(most, -30.f);
	// The voice alone is clearer, but if it could not be taken out of the
	// music, it can still be understood together with it
	auto either = [](float a, float b) { return std::max(a, b) + std::log1p(std::exp(-std::abs(a - b))) - std::numbers::ln2_v<float>; };
	impl->Everything(impl->language, false, [&](auto const& a, auto const& b, int from, int to, int row) {
		for (int r = from; r < to && row < most; ++r, ++row) {
			auto x = a.Row(r), y = b.Row(r);
			silence[row] = either(x[0], y[0]);
			float top = -30;
			for (int i = special; i < a.width; ++i) top = std::max(top, std::max(x[i], y[i]));
			other[row] = top;
			for (int i = 0; i < columns; ++i) sound[static_cast<size_t>(row) * columns + i] = either(x[wanted[i]], y[wanted[i]]);
			rows = row + 1;
		}
	}, [&](double done) { return progress(.05 + .85 * done); });
	if (rows < 2) return;

	// Nobody sings where the voice can't be heard
	auto loud = Loudness(heard.voice, onset_hop, rate / 25);
	{
		auto sorted = loud;
		std::sort(sorted.begin(), sorted.end());
		float least = sorted[sorted.size() * 95 / 100] - 34;
		for (int row = 0; row < rows; ++row) {
			float here = -200;
			for (int i = row * 6 - 12; i < row * 6 + 12; ++i)
				if (i >= 0 && i < static_cast<int>(loud.size())) here = std::max(here, loud[i]);
			float less = std::clamp((least - here) / 6, 0.f, 1.f) * 8;
			for (int i = 0; less > 0 && i < columns; ++i) sound[static_cast<size_t>(row) * columns + i] -= less;
		}
	}

	// Lines which already have a place
	std::vector<std::pair<int, int>> limits;
	for (int i = 0; i < count; ++i) {
		auto const& line = lines[pieces[i].line];
		limits.emplace_back(0, rows);
		if (line.to > line.from) {
			limits.back() = {static_cast<int>((line.from / 1000. - heard.start) / frame), static_cast<int>((line.to / 1000. - heard.start) / frame) + 1};
			// There has to be a way for the whole text
			if (limits.back().second - limits.back().first < 2) limits.back() = {0, rows};
		}
	}

	// Find the most probable way through the text. In front of every piece is
	// a state for nothing. Between lines anything else can be sung, and whole
	// lines can be left out if they are never sung.
	std::vector<int> column(count), line_of(count);
	for (int i = 0; i < count; ++i) {
		column[i] = static_cast<int>(std::lower_bound(wanted.begin(), wanted.end(), pieces[i].token) - wanted.begin());
		line_of[i] = pieces[i].line;
	}
	std::vector<char> between(count + 1);
	between[0] = between[count] = 1;
	for (int i = 1; i < count; ++i) between[i] = line_of[i] != line_of[i - 1];
	std::vector<std::pair<int, int>> spans; ///< First and last state for nothing around each line
	for (size_t i = 0; i < lines.size(); ++i)
		if (first[i + 1] > first[i]) spans.emplace_back(2 * first[i], 2 * first[i + 1]);

	constexpr float impossible = -1e9f, left_out = 13.f, pause = .05f, anything = 1.5f;
	std::vector<float> score(states, impossible), next(states);
	std::vector<uint8_t> from(static_cast<size_t>(rows) * states);
	enum { STAY, ONE, TWO, SKIP };
	auto value = [&](int row, int state) {
		if (state % 2) {
			int n = state / 2;
			return sound[static_cast<size_t>(row) * columns + column[n]] - (row < limits[n].first || row >= limits[n].second ? 40 : 0);
		}
		return between[state / 2] ? std::max(silence[row], other[row] - anything) : silence[row] - pause;
	};
	auto skip = [&](int row) {
		for (auto [a, b] : spans) {
			float with = score[a] - left_out * (b - a) / 2 - 5;
			if (with > score[b]) {
				score[b] = with;
				from[static_cast<size_t>(row) * states + b] = SKIP;
			}
		}
	};
	score[0] = value(0, 0);
	score[1] = value(0, 1);
	skip(0);
	for (int row = 1; row < rows; ++row) {
		auto back = from.data() + static_cast<size_t>(row) * states;
		for (int s = 0; s < states; ++s) {
			float best = score[s];
			uint8_t way = STAY;
			if (s > 0 && score[s - 1] > best) best = score[s - 1], way = ONE;
			if (s % 2 && s > 1 && column[s / 2] != column[s / 2 - 1] && score[s - 2] > best) best = score[s - 2], way = TWO;
			next[s] = best + value(row, s);
			back[s] = way;
		}
		score.swap(next);
		skip(row);
		if (row % 512 == 0 && !progress(.9 + .09 * row / rows)) throw Cancelled();
	}
	std::vector<int> begin(count, -1), finish(count, -1);
	std::vector<double> fits(count), close(count, -12);
	for (int row = rows - 1, s = score[states - 1] >= score[states - 2] ? states - 1 : states - 2; row >= 0;) {
		auto way = from[static_cast<size_t>(row) * states + s];
		if (way == SKIP) {
			auto it = std::find_if(spans.begin(), spans.end(), [&](auto const& span) { return span.second == s; });
			s = it->first;
			continue;
		}
		if (s % 2) {
			int i = s / 2;
			begin[i] = row;
			if (finish[i] < 0) finish[i] = row + 1;
			fits[i] += value(row, s);
			// Compared with what it sounds like the most, because singing is never clear
			close[i] = std::max<double>(close[i], value(row, s) - other[row]);
		}
		if (row == 0) break;
		s -= way;
		--row;
	}

	// Make the times more exact than the 60 ms of the network
	auto onsets = Onsets(heard.voice, rate, onset_hop, 80, 7600);
	auto exact = [&](int row) {
		double expected = row * frame - .08, best = -1;
		int ret = std::max(0, static_cast<int>(std::lround(expected * 100)));
		for (int i = ret - 8; i <= ret + 8; ++i) {
			if (i < 0 || i >= static_cast<int>(onsets.size())) continue;
			double x = (i / 100. - expected) / .06, points = (onsets[i] + .05) * std::exp(-.5 * x * x);
			if (points > best) best = points, ret = i;
		}
		return ret;
	};
	std::vector<int> starts(count);
	for (int i = 0; i < count; ++i) {
		starts[i] = begin[i] < 0 ? -1 : exact(begin[i]);
		if (i && starts[i] >= 0 && starts[i - 1] >= 0) starts[i] = std::max(starts[i], starts[i - 1] + (line_of[i] == line_of[i - 1] ? 3 : 10));
	}
	// Songs are more or less clear, so wrong words stand out from the others
	double usual = -12;
	{
		std::vector<double> found;
		for (int i = 0; i < count; ++i) if (begin[i] >= 0) found.push_back(close[i]);
		if (!found.empty()) {
			std::nth_element(found.begin(), found.begin() + found.size() / 2, found.end());
			usual = found[found.size() / 2];
		}
	}
	int offset = static_cast<int>(std::lround(heard.start * 1000));
	for (size_t n = 0; n < lines.size(); ++n) {
		int a = first[n], b = first[n + 1];
		if (a == b || begin[a] < 0) continue;
		auto& line = lines[n];
		int limit = static_cast<int>(loud.size());
		for (int i = b; i < count; ++i)
			if (starts[i] >= 0) { limit = starts[i]; break; }
		int end = Impl::FindEnd(loud, std::max(starts[b - 1] + 15, static_cast<int>((finish[b - 1] * frame - .08) * 100)), limit);
		end = std::max(end, std::min(starts[b - 1] + 20, limit));

		// Syllables in between get their time from the ones around them
		double sum = 0;
		int parts = 0;
		for (int i = a; i < b; ++i) sum += fits[i], parts += finish[i] - begin[i];
		line.fit = static_cast<float>(sum / parts);
		line.doubtful = Worst(close, a, b) < std::max(-5.5, usual - 4);
		int length = 0;
		std::vector<int> positions;
		for (auto const& syllable : line.syllables) positions.push_back(length), length += static_cast<int>(Decode(syllable).size());
		auto time = [&](double at) {
			int i = a;
			while (i + 1 < b && pieces[i + 1].at <= at) ++i;
			if (at < pieces[a].at) {
				int earlier = n && lines[n - 1].end ? (lines[n - 1].end - offset) / 10 : 0;
				return std::max<double>(earlier, starts[a] - 18 * (pieces[a].at - at));
			}
			double right = i + 1 < b ? pieces[i + 1].at : std::max<double>(length, pieces[i].at + 1), stop = i + 1 < b ? starts[i + 1] : end;
			return starts[i] + (stop - starts[i]) * (at - pieces[i].at) / std::max(1e-6, right - pieces[i].at);
		};
		int last = 0;
		for (size_t i = 0; i < positions.size(); ++i) {
			// The first one begins where it can be heard, whatever is in front of it
			double at = positions[i];
			for (int k = a; k < b; ++k)
				if (pieces[k].at >= at) {
					if (pieces[k].at < (i + 1 < positions.size() ? positions[i + 1] : length)) at = pieces[k].at;
					break;
				}
			last = line.times[i] = std::max(last, offset + static_cast<int>(std::lround(time(at) * 10)));
		}
		line.start = line.times.front();
		line.end = std::max(offset + end * 10, last + 100);
	}
	progress(1);
}

std::vector<Line> Listener::Write(Heard const& heard, Language language, Progress const& progress) {
	impl->heard = &heard;
	impl->LoadWords();
	if (language == Language::AUTO)
		language = impl->Vote({Language::CHINESE, Language::ENGLISH, Language::CANTONESE, Language::JAPANESE, Language::KOREAN});
	impl->language = language;
	if (!progress(.05)) throw Cancelled();

	struct Item {
		std::string text;
		double time;
		float sure;
		bool word;  ///< Does a new word start here?
		int mark;   ///< 1: comma, 2: end of a sentence after it
	};
	std::vector<Item> items;
	// Written speech has punctuation, but that makes it worse for songs
	double voice = 1e-9, music = 1e-9;
	for (size_t i = 0; i < heard.voice.size(); ++i) {
		voice += static_cast<double>(heard.voice[i]) * heard.voice[i];
		music += std::pow(static_cast<double>(heard.mixed[i]) - heard.voice[i], 2);
	}
	bool speech = music < voice * .06;
	const std::u32string commas = U",，、;；:：", stops = U".。?？!！…";
	impl->Everything(language, speech, [&](auto const& a, auto const& b, int from, int to, int row) {
		// Sometimes the voice alone can be understood better, sometimes everything together
		struct Found { int token, row; float sure; };
		std::vector<Found> found[2];
		double points[2] = {0, 0};
		for (int k = 0; k < 2; ++k) {
			auto const& result = k ? b : a;
			int last = 0;
			for (int r = from; r < to; ++r) {
				auto x = result.Row(r);
				int best = static_cast<int>(std::max_element(x, x + result.width) - x);
				if (best >= special && best != last) {
					found[k].push_back({best, row + r - from, x[best]});
					points[k] += std::exp(x[best]) - .2;
				}
				last = best;
			}
		}
		for (auto const& part : found[points[1] > points[0] * (speech ? 1.15 : 1)]) {
			auto text = impl->tokens->texts[part.token];
			double time = part.row * frame - .08;
			bool word = text.starts_with("\u2581");
			if (word) text.erase(0, 3);
			auto letters = Decode(text);
			if (letters.empty() || letters[0] == '<') continue;
			bool stop = letters.size() == 1 && stops.find(letters[0]) != stops.npos;
			if (stop || (letters.size() == 1 && commas.find(letters[0]) != commas.npos)) {
				if (items.empty()) continue;
				items.back().mark = stop ? 2 : 1;
				// Subtitles don't have most of them
				if ((letters[0] < 0x80 && !stop) || std::u32string(U"?!？！").find(letters[0]) != std::u32string::npos) items.back().text += text;
				continue;
			}
			// The first word of a piece of sound doesn't have the mark
			word = word || items.empty() || time > items.back().time + .6;
			items.push_back({text, time, part.sure, word, 0});
		}
	}, [&](double done) { return progress(.05 + .9 * done); });

	auto wide = [](Item const& item) { auto text = Decode(item.text); return !text.empty() && (IsHan(text[0]) || IsKana(text[0]) || IsHangul(text[0])); };
	auto digit = [](Item const& item) { return item.text[0] >= '0' && item.text[0] <= '9'; };
	// Numbers don't need a mark either
	for (size_t i = 1; i < items.size(); ++i)
		if (!wide(items[i]) && !wide(items[i - 1]) && digit(items[i]) != digit(items[i - 1]) && items[i].text[0] > 0 && std::isalnum(items[i].text[0])) items[i].word = true;
	auto loud = Loudness(heard.voice, onset_hop, rate / 25);
	std::vector<Line> ret;
	int offset = static_cast<int>(std::lround(heard.start * 1000));
	auto add = [&](size_t a, size_t b) {
		Line line;
		double sure = 0;
		for (size_t i = a; i < b; ++i) {
			sure += items[i].sure;
			int time = offset + std::max(0, static_cast<int>(std::lround(items[i].time * 1000)));
			bool begins = i == a || wide(items[i]) || wide(items[i - 1]) || items[i].word;
			if (!begins) { line.syllables.back() += items[i].text; continue; }
			if (i > a) {
				bool letters = !wide(items[i]) && !wide(items[i - 1]);
				bool edge = wide(items[i]) != wide(items[i - 1]) && !digit(items[i]) && !digit(items[i - 1]);
				if (letters || edge || items[i - 1].mark) line.syllables.back() += " ";
			}
			line.syllables.push_back(items[i].text);
			line.times.push_back(time);
		}
		line.fit = static_cast<float>(sure / (b - a));
		line.start = line.times.front();
		int from = static_cast<int>(items[b - 1].time * 100), limit = b < items.size() ? static_cast<int>(items[b].time * 100) : static_cast<int>(loud.size());
		line.end = std::max(offset + Impl::FindEnd(loud, from + 15, std::min(limit, from + 400)) * 10, line.times.back() + 200);
		if (b < items.size()) line.end = std::min(line.end, std::max(line.times.back() + 50, offset + limit * 10));
		ret.push_back(std::move(line));
	};
	auto size = [&](size_t a, size_t b) {
		double sum = 0;
		for (size_t i = a; i < b; ++i) sum += wide(items[i]) ? 1 : items[i].word || i == a ? 1.7 : 0;
		return sum;
	};
	auto gap = [&](size_t i) { return items[i].time - items[i - 1].time; };
	// Too long lines are split where the longest pause is, if possible in the middle
	std::function<void (size_t, size_t)> split = [&](size_t a, size_t b) {
		double all = size(a, b);
		if (all <= 17 && items[b - 1].time - items[a].time < 12) return add(a, b);
		double best = -1, left = 0;
		size_t at = 0;
		for (size_t i = a + 1; i < b; ++i) {
			left += size(i - 1, i);
			if (!wide(items[i]) && !items[i].word && !wide(items[i - 1])) continue;
			double middle = 1 - std::abs(2 * left / all - 1), points = (gap(i) + items[i - 1].mark * .5) * (.15 + middle);
			if (left < 2 || all - left < 2) points *= .1;
			if (points > best) best = points, at = i;
		}
		if (!at) return add(a, b);
		split(a, at);
		split(at, b);
	};
	for (size_t a = 0, i = 1; i <= items.size() && !items.empty(); ++i) {
		if (i < items.size()) {
			double most = items[i - 1].mark == 2 ? .15 : items[i - 1].mark == 1 ? .6 : 1.3;
			if (gap(i) < most) continue;
			if (!wide(items[i]) && !items[i].word && !wide(items[i - 1])) continue;
		}
		split(a, i);
		a = i;
	}
	// Music without singing can sound like a word now and then
	std::erase_if(ret, [](Line const& line) { return line.fit < (line.syllables.size() < 3 ? -.9f : -1.6f); });
	progress(1);
	return ret;
}
}
