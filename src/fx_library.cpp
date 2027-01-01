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
#include "fx_library.h"

#include "options.h"

#include <libaegisub/format.h>
#include <libaegisub/io.h>
#include <libaegisub/log.h>
#include <libaegisub/path.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

namespace {
constexpr const char *phases[] = {"in", "sing", "out", "line", "whole"};
constexpr const char *kinds[] = {"text", "shape", "particle", "image"};

template<size_t N>
int IndexOf(const char *const (&names)[N], std::string const& name) {
	for (size_t i = 0; i < N; ++i)
		if (name == names[i]) return static_cast<int>(i);
	return 0;
}

std::vector<std::string> Split(std::string const& line, char sep) {
	std::vector<std::string> ret;
	size_t start = 0;
	for (size_t end; (end = line.find(sep, start)) != line.npos; start = end + 1)
		ret.push_back(line.substr(start, end - start));
	ret.push_back(line.substr(start));
	return ret;
}

int ToInt(std::string const& str) { return atoi(str.c_str()); }

agi::fs::path MineFile() { return config::path->Decode("?user/fxlib/mine.txt"); }
}

FxLibrary::FxLibrary() {
	Load(MineFile(), FxItem::Mine);
	Load(config::path->Decode("?data/automation/fxstudio/originals.txt"), FxItem::Original);
	Load(config::path->Decode("?data/fxlib/library.txt"), FxItem::Bundled);
	LoadStrips(config::path->Decode("?data/fxlib/strips.bin"));
	LoadStrips(config::path->Decode("?data/automation/fxstudio/originals.bin"));
}

FxLibrary& FxLibrary::Get() {
	static FxLibrary library;
	return library;
}

// Text file with one record per line and tabs between the fields:
//   T  title  source  note  style        starts a template
//   R  number  template|code  layer  effect  text
//   P  id  phase  kind  tags  flags  like  index  count  used  rows  places  recipe
// Flags are m (needs VSFilterMod), r (random), c (works on characters) and h (heavy), rows
// is a list of row numbers or * for all of them. Places and the quality as one
// digit after them are only there if they were measured.
void FxLibrary::Load(agi::fs::path const& file, FxItem::Origin origin) {
	std::unique_ptr<std::istream> stream;
	try { stream = agi::io::Open(file); }
	catch (agi::fs::FileSystemError const&) { return; }

	std::string title, source, note, style;
	std::map<int, FxRow> rows;
	std::string line;
	while (std::getline(*stream, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		auto f = Split(line, '\t');
		if (f[0] == "T" && f.size() >= 5) {
			title = f[1];
			source = f[2];
			note = f[3];
			style = f[4];
			rows.clear();
		}
		else if (f[0] == "R" && f.size() >= 6) {
			FxRow row;
			row.number = ToInt(f[1]);
			row.code = f[2] == "code";
			row.layer = ToInt(f[3]);
			row.effect = f[4];
			row.text = f[5];
			rows[row.number] = std::move(row);
		}
		else if (f[0] == "P" && f.size() >= 11) {
			auto item = std::make_unique<FxItem>();
			item->id = f[1];
			item->title = title;
			item->source = source;
			item->note = note;
			item->style = style;
			item->origin = origin;
			item->phase = static_cast<FxItem::Phase>(IndexOf(phases, f[2]));
			item->kind = static_cast<FxItem::Kind>(IndexOf(kinds, f[3]));
			if (!f[4].empty()) item->tags = Split(f[4], ',');
			item->mod = f[5].find('m') != std::string::npos;
			item->random = f[5].find('r') != std::string::npos;
			item->heavy = f[5].find('h') != std::string::npos;
			item->per_char = f[5].find('c') != std::string::npos;
			item->like = f[6];
			item->index = ToInt(f[7]);
			item->count = ToInt(f[8]);
			item->used = ToInt(f[9]);
			if (f[10] == "*")
				for (auto const& [n, row] : rows) item->rows.push_back(row);
			else
				for (auto const& n : Split(f[10], ',')) {
					auto it = rows.find(ToInt(n));
					if (it != rows.end()) item->rows.push_back(it->second);
				}
			if (f.size() > 11 && f[11].size() > 1) {
				item->places = f[11].substr(0, f[11].size() - 1);
				item->quality = f[11].back() - '0';
			}
			else
				item->places = item->phase == FxItem::Whole ? "iso" : item->kind != FxItem::Text ? "-" :
					item->phase == FxItem::In ? "i" : item->phase == FxItem::Sing ? "s" : item->phase == FxItem::Out ? "o" : "iso";
			if (f.size() > 12) item->recipe = f[12];
			items.push_back(std::move(item));
		}
	}
	LOG_D("fx/library") << "Loaded " << file.string();
}

FxItem const* FxLibrary::Find(std::string const& id) const {
	for (auto const& item : items)
		if (item->id == id) return item.get();
	return nullptr;
}

void FxLibrary::WriteMine() const {
	auto clean = [](std::string str) {
		std::replace_if(str.begin(), str.end(), [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
		return str;
	};
	agi::fs::CreateDirectory(MineFile().parent_path());
	agi::io::Save file(MineFile());
	for (auto const& item : items) {
		if (item->origin != FxItem::Mine) continue;
		file.Get() << "T\t" << clean(item->title) << '\t' << clean(item->source) << "\t\t" << clean(item->style) << '\n';
		int n = 0;
		for (auto const& row : item->rows)
			file.Get() << "R\t" << ++n << '\t' << (row.code ? "code" : "template") << '\t' << row.layer << '\t' << clean(row.effect) << '\t' << clean(row.text) << '\n';
		std::string tags;
		for (auto const& tag : item->tags) tags += (tags.empty() ? "" : ",") + tag;
		file.Get() << "P\t" << item->id << '\t' << phases[item->phase] << '\t' << kinds[item->kind] << '\t' << tags << '\t'
			<< (item->mod ? "m" : "") << (item->random ? "r" : "") << (item->per_char ? "c" : "") << (item->heavy ? "h" : "") << "\t\t1\t1\t1\t*\t"
			<< item->places << item->quality << '\t' << item->recipe << '\n';
	}
}

FxItem const* FxLibrary::SaveMine(FxItem item) {
	auto it = std::find_if(items.begin(), items.end(), [&](auto const& i) { return i->origin == FxItem::Mine && i->title == item.title; });
	if (it != items.end())
		item.id = (*it)->id;
	else {
		using namespace std::chrono;
		item.id = "M" + std::to_string(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
		it = items.insert(items.begin(), nullptr);
	}
	item.origin = FxItem::Mine;
	*it = std::make_unique<FxItem>(std::move(item));
	auto ret = it->get();
	WriteMine();
	return ret;
}

void FxLibrary::RemoveMine(std::string const& id) {
	items.erase(std::remove_if(items.begin(), items.end(), [&](auto const& i) { return i->origin == FxItem::Mine && i->id == id; }), items.end());
	WriteMine();
	agi::fs::Remove(StripFile(id));
}

agi::fs::path FxLibrary::StripFile(std::string const& id) {
	return config::path->Decode("?user/fxlib/" + id + ".jpg");
}

// The strips are in big files: "FXST", number of strips, then id length
// (one byte), id, offset and size for each of them. All integers are little
// endian with 32 bits.
void FxLibrary::LoadStrips(agi::fs::path const& path) {
	std::ifstream file(path, std::ios::binary);
	char magic[4];
	uint32_t count = 0;
	if (!file.read(magic, 4) || memcmp(magic, "FXST", 4) || !file.read(reinterpret_cast<char *>(&count), 4)) return;
	for (uint32_t i = 0; i < count; ++i) {
		unsigned char len;
		char id[256];
		Strip strip;
		if (!file.read(reinterpret_cast<char *>(&len), 1) || !file.read(id, len) || !file.read(reinterpret_cast<char *>(&strip), 8)) break;
		strip.file = strip_files.size();
		strips.emplace_back(std::string(id, len), strip);
	}
	strip_files.push_back(path);
	std::sort(strips.begin(), strips.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
}

std::string FxLibrary::GetStrip(std::string const& id) const {
	auto it = std::lower_bound(strips.begin(), strips.end(), id, [](auto const& a, std::string const& b) { return a.first < b; });
	if (it != strips.end() && it->first == id) {
		std::ifstream file(strip_files[it->second.file], std::ios::binary);
		std::string data(it->second.size, '\0');
		file.seekg(it->second.offset);
		return file.read(&data[0], data.size()) ? data : "";
	}
	std::ifstream file(StripFile(id), std::ios::binary);
	std::stringstream data;
	if (file) data << file.rdbuf();
	return data.str();
}
