// Copyright (c) 2014, Thomas Goyne <plorkyeran@aegisub.org>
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
//
// Aegisub Project http://www.aegisub.org/

#pragma once

#include <libaegisub/color.h>
#include <libaegisub/fs.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>
#include <wx/string.h>

class AssDialogue;
class AssFile;
class AsyncVideoProvider;
class wxArrayInt;
class wxArrayString;
class wxWindow;
namespace agi { struct Context; }
struct ResampleSettings;

/// @brief Get a color from the user via a color picker dialog
/// @param parent Parent window
/// @param original Initial color to select
/// @param alpha Include controls for alpha
/// @param callback Function called whenever the selected color changes
/// @return Did the user accept the new color?
bool GetColorFromUser(wxWindow *parent, agi::Color original, bool alpha, std::function<void (agi::Color)> callback);

/// Ask the user to pick an autosaved file to open
/// @return Path to file or empty string if canceled
std::string PickAutosaveFile(wxWindow *parent);

/// @brief Check whether a newer version is available and report to the user if there is
/// @param interactive If true, always check and report all results, both success and failure.
///                    If false, only check if auto-checking is enabled, and only report if a
///                    new version actually exists.
void PerformVersionCheck(bool interactive);

/// Ask the user to pick settings for a script resampling
/// @return Does the user want to proceed with the resampling?
bool PromptForResampleSettings(agi::Context *c, ResampleSettings &settings);

/// Update the video properties for a newly opened video, possibly prompting the user about what to do
void UpdateVideoProperties(AssFile *file, const AsyncVideoProvider *new_provider, wxWindow *parent);

int GetSelectedChoices(wxWindow *parent, wxArrayInt& selections, wxString const& message, wxString const& caption, wxArrayString const& choices);

std::string CreateDummyVideo(wxWindow *parent);

bool ShowPasteOverDialog(wxWindow *parent);
bool ShowPlainTextImportDialog();
void ShowAboutDialog(wxWindow *parent);
void ShowAttachmentsDialog(agi::Context *c);
void ShowAutomationDialog(agi::Context *c);
/// Cover burned-in subtitles with a piece of another frame
void ShowFxMaskDialog(agi::Context *c);
/// Make a video with the subtitles
void ShowFxRenderDialog(agi::Context *c);
enum class FxOutput {
	VIDEO,       ///< MP4 with the subtitles in the picture
	OVERLAY,     ///< MOV with nothing but the subtitles, for other programs
	GIF
};
struct FxExport {
	agi::fs::path target;
	FxOutput output = FxOutput::VIDEO;
	int quality = 1;          ///< 0: small file, 1: good, 2: best
	int start = 0, end = 0;   ///< In milliseconds, everything if both are 0
	bool music_only = false;  ///< Take the voice out of the sound
	int drawers = 0;          ///< How many draw subtitles at the same time, 0 to find out
	std::string report;       ///< How long it took and why
	wxString took;            ///< The same for people
};
/// Make a video with subtitles without any questions
/// @return Did it work? Shows the error if there was one.
/// @param wanted The target becomes the file which was really written
bool ExportFx(agi::Context *c, FxExport& wanted, wxWindow *parent);
/// Tell if the graphics card is going to help with a video of this size
///
/// Finding out happens in the background, so ask again when it isn't known yet.
/// @param[out] known Is this the final answer?
/// @param[out] brief The same with a few words
wxString DescribeGraphicsCard(agi::Context *c, bool& known, wxString *brief = nullptr);
/// @param effect Id of an effect to try
void ShowFxStudio(agi::Context *c, std::string const& effect = "");
/// Look at earlier versions of the subtitles
/// @return Was the file replaced by one of them?
bool ShowHistory(agi::Context *c, wxWindow *parent);
/// Open the studio and its window with nine versions of the templates in the file
void ShowFxVariants(agi::Context *c);
void ShowExportDialog(agi::Context *c);
void ShowFontsCollectorDialog(agi::Context *c);
void ShowJumpToDialog(agi::Context *c);
/// Give translations the karaoke of the original
void ShowKaraokeMatchDialog(agi::Context *c);
void ShowLogWindow(agi::Context *c);
void ShowPreferences(wxWindow *parent);
void ShowPropertiesDialog(agi::Context *c);
void ShowSearchReplaceDialog(agi::Context *c, bool replace);
void ShowSelectLinesDialog(agi::Context *c);
void ShowShiftTimesDialog(agi::Context *c);
void ShowSpellcheckerDialog(agi::Context *c);
void ShowStyleManagerDialog(agi::Context *c);
void ShowTimingProcessorDialog(agi::Context *c);
/// Repair places where subtitles flicker
void ShowTimingRepairDialog(agi::Context *c);
/// The same for certain lines, and somebody else changes them
/// @param repair Gets the lines and when each of them should end
void ShowTimingRepairDialog(agi::Context *c, wxWindow *parent, std::vector<AssDialogue *> const& lines, std::function<void (std::vector<std::pair<AssDialogue *, int>> const&)> repair);
void ShowVideoDetailsDialog(agi::Context *c);
