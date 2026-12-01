// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "Common.h"

#include <Bitmap.h>
#include <Directory.h>
#include <FindDirectory.h>
#include <Font.h>
#include <MimeType.h>
#include <Roster.h>
#include <View.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Source.h"

const char* const kUserAgent = "PowerDepot";


BPath
CacheDirectory()
{
	BPath path;
	find_directory(B_USER_CACHE_DIRECTORY, &path);
	path.Append("PowerDepot");
	create_directory(path.Path(), 0755);
	return path;
}


BPath
SettingsPath(const char* name)
{
	BPath path;
	find_directory(B_USER_SETTINGS_DIRECTORY, &path);
	path.Append(name);
	return path;
}


float
Em(float n)
{
	return ceilf(be_plain_font->StringWidth("m") * n);
}


float
Unit()
{
	return be_plain_font->Size() / 12;
}


std::string
Megabytes(long long bytes)
{
	char text[32];
	if (bytes < 1000 * 1000)
		snprintf(text, sizeof(text), "%lld KB", (bytes + 999) / 1000);
	else
		snprintf(text, sizeof(text), "%.1f MB", bytes / 1e6);
	return text;
}


std::string
Thousands(long long n)
{
	// shortcut: English digit grouping; use BNumberFormat when localized
	std::string digits = std::to_string(n < 0 ? -n : n), text;
	for (size_t i = 0; i < digits.size(); i++) {
		if (i > 0 && (digits.size() - i) % 3 == 0)
			text += ',';
		text += digits[i];
	}
	return n < 0 ? "-" + text : text;
}


std::string
ForgeName(const Source& source)
{
	if (source.kind == Source::GitHub) return "GitHub";
	if (source.kind == Source::GitLab) return "GitLab";
	return source.base.find("codeberg.org") != std::string::npos ? "Codeberg" : "Forgejo";
}


rgb_color
Readable(rgb_color color, rgb_color background)
{
	bool light = background.Brightness() > 127;
	for (int i = 0; i < 8 && abs(color.Brightness() - background.Brightness()) < 110; i++)
		color = tint_color(color, light ? B_DARKEN_1_TINT : B_LIGHTEN_1_TINT);
	return color;
}


BBitmap*
GenericIcon()
{
	static BBitmap* icon = nullptr;
	if (icon == nullptr) {
		float size = roundf(16 * Unit());
		icon = new BBitmap(BRect(0, 0, size - 1, size - 1), B_RGBA32);
		if (BMimeType("application/x-vnd.Be-elfexecutable").GetIcon(icon,
				(icon_size)size) != B_OK)
			memset(icon->Bits(), 0, icon->BitsLength());
	}
	return icon;
}


void
DrawLetterTile(BView* view, BRect box, const std::string& name)
{
	static const rgb_color tints[] = { {194, 96, 58, 255}, {74, 111, 176, 255},
		{138, 79, 168, 255}, {46, 138, 72, 255}, {184, 134, 43, 255}, {90, 98, 110, 255} };
	size_t hash = std::hash<std::string>()(name);
	float radius = box.Width() * 0.2f;
	view->SetHighColor(tints[hash % 6]);
	view->FillRoundRect(box, radius, radius);
	view->SetHighColor(tint_color(tints[hash % 6], B_DARKEN_2_TINT));
	view->StrokeRoundRect(box, radius, radius);
	BFont font(be_bold_font);
	font.SetSize(box.Height() * 0.45f);
	font_height height;
	font.GetHeight(&height);
	std::string letter(1, name.empty() ? '?' : toupper((unsigned char)name[0]));
	view->SetFont(&font);
	view->SetHighColor(255, 255, 255);
	view->DrawString(letter.c_str(), BPoint(
		box.left + (box.Width() - font.StringWidth(letter.c_str())) / 2,
		box.top + box.Height() / 2 + (height.ascent - height.descent) / 2));
}


void
OpenUrl(const std::string& url)
{
	// addresses come from the network: only web pages
	if (url.compare(0, 8, "https://") != 0 && url.compare(0, 7, "http://") != 0)
		return;
	std::string mime = "application/x-vnd.Be.URL." + url.substr(0, url.find(':'));
	char* argv[] = { const_cast<char*>(url.c_str()) };
	be_roster->Launch(mime.c_str(), 1, argv);
}
