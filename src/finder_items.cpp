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
/// @file finder_items.cpp
/// @brief What the search can find
/// @see finder.h

#include "finder.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "command/command.h"
#include "compat.h"
#include "dialogs.h"
#include "format.h"
#include "fx_apply.h"
#include "fx_board.h"
#include "fx_gallery.h"
#include "fx_library.h"
#include "fx_recipe.h"
#include "fx_title.h"
#include "include/aegisub/context.h"
#include "include/aegisub/hotkey.h"
#include "libresrc/libresrc.h"
#include "options.h"
#include "project.h"
#include "selection_controller.h"
#include "simple_view.h"
#include "simple_widgets.h"
#include "subs_controller.h"
#include "theme.h"
#include "video_controller.h"

#include <wx/app.h>

namespace {
wxString Words(const char *text) { return wxString::FromUTF8(text); }

wxString TagsOf(FxItem const& item) {
	wxString ret;
	for (auto const& tag : item.tags) ret += to_wx(tag) + " ";
	return ret;
}

/// Files which were open before
void AddFiles(std::vector<FinderItem>& items, bool first, std::function<void (agi::fs::path const&)> const& open) {
	int count = 0;
	for (auto const& file : *config::mru->Get("Subtitle")) {
		if (++count > 16) break;
		if (!agi::fs::FileExists(file)) continue;
		items.push_back({.title = file.filename().wstring(), .words = "", .note = file.parent_path().filename().wstring(), .group = _("Opened recently"),
			.icon = GETBUNDLE(easy_recent, 18), .first = first && count <= 4, .run = [=] { open(file); }});
	}
}
}

std::vector<FinderItem> MakeFinderItems(SimpleView& view) {
	std::vector<FinderItem> items;
	auto c = view.Context();
	auto& model = view.Model();
	bool working = view.Step() >= 0, text = working && !model.Sentences().empty(), timed = text && model.CountUntimed() < static_cast<int>(model.Sentences().size());
	int step = view.Step();

	// What is useful right now comes first
	auto add = [&](wxString const& title, const char *words, wxString const& note, wxBitmapBundle const& icon, bool first, std::function<void ()> run) {
		items.push_back({.title = title, .words = Words(words), .note = note, .group = _("Functions"), .icon = icon, .first = first, .rank = 6, .run = std::move(run)});
	};
	auto page = [&view](int n, std::string const& what) { return [=, &view] { view.Do(n, what); }; };
	if (!working) {
		add(_("I have a video"), "打开 视频 open video", "", GETBUNDLE(easy_video, 18), true, [&view] { view.OpenVideo(false); });
		add(_("I only have a song"), "打开 音乐 歌曲 音频 open audio music", "", GETBUNDLE(easy_music, 18), true, [&view] { view.OpenMusic(); });
	}
	else {
		add(_("Write the text"), "歌词 字幕 打字 输入 文字 lyrics type", "", GETBUNDLE(easy_text, 18), step != 0, page(0, ""));
		add(_("Write it for me"), "听写 语音识别 自动识别 转文字 生成字幕 speech recognition", _("the computer listens and writes"), GETBUNDLE(easy_write, 18), step == 0, page(0, "write"));
		add(_("Add a translation"), "双语 中英 两种语言 bilingual", "", GETBUNDLE(easy_translate, 18), false, page(0, "two"));
		add(_("Take lyrics from a file..."), "导入 歌词 lrc srt txt import", "", GETBUNDLE(easy_import, 18), false, [&view] { view.Go(0); view.OpenLyrics(); });
		add(_("Change the video or background..."), "换视频 换背景 图片 背景 picture", "", GETBUNDLE(easy_photo, 18), false, [&view] { view.ChooseBackground(); });
	}
	if (text) {
		add(_("Set the times"), "打轴 对轴 按空格 时间 拍 卡点 timing", _("with the space bar"), GETBUNDLE(easy_tap, 18), step != 1, page(1, ""));
		add(_("Find all times automatically"), "自动打轴 自动对时间 听歌 对轴 k轴 逐字 识别 automatic timing", _("the computer listens"), GETBUNDLE(easy_listen, 18), step <= 1, page(1, "listen"));
	}
	if (timed) {
		add(_("All sentences 0.1 seconds earlier"), "提前 早一点 整体 平移 shift", "", GETBUNDLE(easy_rewind, 18), false, page(1, "earlier"));
		add(_("All sentences 0.1 seconds later"), "延后 晚一点 推迟 整体 平移 shift", "", GETBUNDLE(easy_next, 18), false, page(1, "later"));
		add(_("Repair flickering subtitles"), "闪轴 闪烁 空隙 接上 太短 连轴 重叠 flicker gap", "", GETBUNDLE(fx_flicker, 18), false, page(1, "flicker"));
		add(_("Choose the look"), "特效 样子 效果 effects", "", GETBUNDLE(easy_magic, 18), step != 2, page(2, "tab:effects"));
		add(_("Put an effect together"), "自己拼 拼图 零件 组合 自定义 puzzle pieces", "", GETBUNDLE(easy_puzzle, 18), step == 2, page(2, "tab:puzzle"));
		add(_("Font and colours"), "字体 颜色 大小 字号 描边 阴影 位置 style size", "", GETBUNDLE(easy_palette, 18), step == 2, page(2, "tab:looks"));
		if (model.IsBilingual())
			add(_("Match the translation word by word"), "中文k 日文k 双语 对应 对齐 翻译 逐字 match karaoke", _("for effects which follow the singer"), GETBUNDLE(fx_match, 18), false, page(2, "match"));
		add(_("Effects which meet"), "特效 太长 重叠 影响 下一句 开头 结尾 撞 overlap", "", GETBUNDLE(fx_meeting, 18), false, page(2, "meeting"));
		add(_("Name of the song at the beginning"), "片头 歌名 标题 歌手 opening title", "", GETBUNDLE(easy_title, 18), step == 2, page(2, "tab:title"));
		add(_("No effect"), "去掉特效 不要特效 取消 remove", "", GETBUNDLE(easy_none, 18), false, page(2, "none"));
		add(_("Make a video"), "导出 压制 渲染 输出 合成 保存视频 mp4 export render", "MP4", GETBUNDLE(easy_export, 18), step >= 2, page(3, "video"));
		add(_("Transparent video for other programs"), "透明 剪映 pr ae 达芬奇 通道 素材 mov alpha capcut premiere", "MOV", GETBUNDLE(easy_alpha, 18), step == 3, page(3, "transparent"));
		add(_("Only one sentence"), "动图 gif 表情包 短视频 一句 clip", "GIF / MP4", GETBUNDLE(easy_gif, 18), step == 3, page(3, "clip"));
		add(_("Save a picture"), "截图 存图 封面 图片 当前画面 cover screenshot snapshot", "PNG / JPG", GETBUNDLE(easy_photo, 18), step == 3, page(3, "picture"));
		add(_("For players and websites"), "导出字幕 srt lrc txt 歌词文件 纯文字 音乐播放器 网站 上传字幕 lyrics", "SRT / LRC / TXT", GETBUNDLE(easy_text, 18), step >= 2, page(3, "lyrics"));
		add(_("Video without the voice"), "伴奏 卡拉ok 去人声 消音 k歌 karaoke", _("for karaoke"), GETBUNDLE(easy_music, 18), false, page(3, "karaoke"));
		add(_("Pack everything"), "打包 发给别人 zip", "", GETBUNDLE(easy_package, 18), false, page(3, "pack"));
	}
	if (working) {
		add(_("Save"), "保存 存 save", "Ctrl+S", GETBUNDLE(easy_save, 18), false, [&view] { view.Save(false); });
		add(_("Save with another name..."), "另存为 保存字幕文件 ass save as", "Ctrl+Shift+S", GETBUNDLE(easy_save, 18), false, [&view] { view.Save(true); });
		add(_("Earlier versions..."), "历史 版本 备份 恢复 找回 后悔 时光机 自动保存 history backup", "", GETBUNDLE(easy_history, 18), false, [&view] { view.ShowVersions(); });
	}
	add(_("Open..."), "打开 文件 字幕 open", "Ctrl+O", GETBUNDLE(easy_open, 18), false, [&view] { view.OpenSubtitles(); });
	add(_("Start something new"), "新建 重新开始 new", "Ctrl+N", GETBUNDLE(easy_plus, 18), false, [&view] { view.New(); });
	add(_("Tutorial"), "教程 新手 学 怎么用 learn", "", GETBUNDLE(easy_learn, 18), !working, [&view] { view.StartTour(); });
	add(_("How to use it"), "说明书 帮助 手册 怎么用 manual help", "", GETBUNDLE(easy_learn, 18), false, [&view] { view.ShowManual(); });
	bool dark = theme::IsDark();
	if (theme::HasDark())
		add(dark ? _("Light colours") : _("Dark colours"), "深色 浅色 夜间 白天 主题 皮肤 外观 theme", "", GETBUNDLE(easy_palette, 18), false, [=] { cmd::call(dark ? "app/theme/light" : "app/theme/dark", c); });
	add(_("Professional mode"), "专业模式 原版 高级 aegisub", "", GETBUNDLE(easy_pro, 18), false, [&view] { view.GoProfessional(); });

	if (text)
		for (size_t i = 0; i < model.Sentences().size(); ++i) {
			auto const& s = model.Sentences()[i];
			items.push_back({.title = s.text, .words = s.second_text, .note = s.IsTimed() ? flat::ShowTime(s.start) : _("no time yet"), .group = _("Sentences"), .icon = GETBUNDLE(easy_text, 18),
				.run = [&view, i, start = s.start, time = s.IsTimed()] {
					view.Model().SetCurrent(static_cast<int>(i));
					if (time) view.ShowSentence(static_cast<int>(i));
				}});
		}
	if (timed)
		for (auto const& item : FxLibrary::Get().Items()) {
			bool whole = item->phase == FxItem::Whole, original = item->origin == FxItem::Original;
			if (item->heavy || !item->like.empty()) continue;
			if (!whole && (item->quality < 2 || (!original && item->origin != FxItem::Mine))) continue;
			// Those which are made of the pieces below
			if (whole && original && item->id[0] != 'p') continue;
			items.push_back({.title = FxItemTitle(*item), .words = TagsOf(*item), .note = whole ? item->origin == FxItem::Mine ? _("My own") : original ? wxGetTranslation(to_wx(item->source)) : to_wx(item->source) : FxPlacesName(*item),
				.group = whole ? _("Effects") : _("Pieces of effects"), .effect = item->id, .rank = !whole ? 0 : original || item->origin == FxItem::Mine ? 4 : -6, .run = page(2, (whole ? "effect:" : "piece:") + item->id)});
		}
	AddFiles(items, !working, [&view](agi::fs::path const& file) { view.Open({file}); });
	return items;
}

std::vector<FinderItem> MakeFinderItems(agi::Context *c) {
	static const std::vector<std::string_view> first{"fx/library", "fx/generate", "fx/karaoke/auto", "fx/listen/time", "fx/listen/write", "fx/render", "time/shift", "tool/style/manager", "subtitle/history"};
	std::vector<FinderItem> items;
	auto add = [&](std::string_view name, bool early) {
		auto command = cmd::get(name);
		if (command->Type() & cmd::COMMAND_VALIDATE && !command->Validate(c)) return;
		auto title = command->StrDisplay(c);
		if (title.empty()) return;
		auto help = command->StrHelp();
		auto key = hotkey::get_hotkey_str_first("Default", name);
		items.push_back({.title = title, .words = help + " " + to_wx(std::string(name)), .note = key.empty() ? help : to_wx(std::string(key)), .group = _("Functions"), .icon = command->Icon(16), .first = early, .rank = 6,
			.run = [c, name = std::string(name)] { cmd::call(name, c); }});
	};
	for (auto name : first) add(name, true);
	for (auto name : cmd::get_registered_commands()) {
		// Lists of files, and things which only make sense for keys
		if (name.compare(0, 7, "recent/") == 0 || name == "app/find" || name == "app/minimize" || name == "app/maximize" || name == "app/bring_to_front" || name.compare(0, 8, "app/hide") == 0 || name == "app/show_all") continue;
		if (std::find(first.begin(), first.end(), name) == first.end()) add(name, false);
	}
	for (auto& line : c->ass->Events) {
		if (IsFxGenerated(line) || IsFxTemplate(line) || line.Actor.get() == fx_title_actor) continue;
		auto text = to_wx(line.GetStrippedText());
		if (text.empty()) continue;
		int id = line.Id;
		items.push_back({.title = text, .words = to_wx(line.Actor.get()), .note = flat::ShowTime(line.Start), .group = _("Sentences"), .icon = GETBUNDLE(easy_text, 18), .run = [=] {
			for (auto& event : c->ass->Events) {
				if (event.Id != id) continue;
				c->selectionController->SetSelectionAndActive({&event}, &event);
				if (c->project->VideoProvider()) c->videoController->JumpToTime(event.Start);
				return;
			}
		}});
	}
	for (auto const& item : FxLibrary::Get().Items()) {
		if (!item->like.empty()) continue;
		bool whole = item->phase == FxItem::Whole;
		items.push_back({.title = FxItemTitle(*item), .words = TagsOf(*item) + to_wx(item->source), .note = whole ? to_wx(item->source) : FxPlacesName(*item), .group = whole ? _("Effects") : _("Pieces of effects"),
			.effect = item->id, .run = [c, id = item->id] { ShowFxStudio(c, id); }});
	}
	AddFiles(items, false, [c](agi::fs::path const& file) { if (c->subsController->TryToClose() != wxCANCEL) c->project->LoadList({file}); });
	return items;
}
