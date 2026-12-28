// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "DetailView.h"

#include <Bitmap.h>
#include <Button.h>
#include <LayoutBuilder.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TextView.h>

#include <algorithm>
#include <thread>
#include <math.h>
#include <stdio.h>

#include "Common.h"
#include "Work.h"


static float
ShotWidth()
{
	return roundf(220 * Unit());
}


static float
ShotHeight()
{
	return roundf(165 * Unit());
}


// The package's icon at 64 px (for a 12 point font), or its letter tile.
class DetailIcon : public BView {
public:
	DetailIcon()
		: BView("icon", B_WILL_DRAW)
	{
		float size = roundf(64 * Unit());
		SetExplicitSize(BSize(size - 1, size - 1));
	}

	void AttachedToWindow() override { AdoptParentColors(); }

	void Set(BBitmap* icon, const std::string& name)
	{
		fIcon = icon;
		fName = name;
		Invalidate();
	}

	void Draw(BRect) override
	{
		if (fIcon != nullptr) {
			SetDrawingMode(B_OP_ALPHA);
			DrawBitmap(fIcon, fIcon->Bounds(), Bounds(), B_FILTER_BITMAP_BILINEAR);
			SetDrawingMode(B_OP_COPY);
		} else if (!fName.empty())
			DrawLetterTile(this, Bounds().InsetByCopy(2, 2), fName);
	}

private:
	BBitmap* fIcon = nullptr;
	std::string fName;
};


// Five stars filled to the rating, and "(N ratings)".
class StarsView : public BView {
public:
	StarsView()
		: BView("stars", B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE)
	{
		font_height h;
		be_plain_font->GetHeight(&h);
		SetExplicitMinSize(BSize(Em(14), ceilf(h.ascent + h.descent) + 2));
		SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, ceilf(h.ascent + h.descent) + 2));
	}

	void AttachedToWindow() override { AdoptParentColors(); }

	void Set(double rating, int count)
	{
		fRating = rating;
		fCount = count;
		Invalidate();
	}

	void Draw(BRect) override
	{
		if (fRating < 0)
			return;
		BRect bounds = Bounds();
		float size = bounds.Height() - 2;
		rgb_color gold = { 230, 170, 30, 255 };
		rgb_color empty = tint_color(ViewColor(), B_DARKEN_2_TINT);
		for (int i = 0; i < 5; i++) {
			BPoint center(i * (size + 3) + size / 2, bounds.top + 1 + size / 2);
			BPoint points[10];
			for (int p = 0; p < 10; p++) {
				float r = (p % 2 == 0 ? size / 2 : size / 5);
				float a = -M_PI / 2 + p * M_PI / 5;
				points[p] = BPoint(center.x + r * cosf(a), center.y + r * sinf(a));
			}
			double fill = std::max(0.0, std::min(1.0, fRating - i));
			SetHighColor(empty);
			FillPolygon(points, 10);
			if (fill > 0) {
				BRect clip(center.x - size / 2, bounds.top, center.x - size / 2 + size * fill,
					bounds.bottom);
				SetHighColor(gold);
				FillPolygon(points, 10, clip);
			}
		}
		char text[64];
		snprintf(text, sizeof(text), fCount == 1 ? "%.1f (1 rating)" : "%.1f (%d ratings)",
			fRating, fCount);
		font_height h;
		GetFontHeight(&h);
		SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);
		DrawString(text, BPoint(5 * (size + 3) + 4, bounds.top + 1 + h.ascent));
	}

private:
	double fRating = -1;
	int fCount = 0;
};


// A screenshot scaled to fit, or a message; a click opens it full size.
class ScreenshotView : public BView {
public:
	ScreenshotView()
		: BView("screenshot", B_WILL_DRAW)
	{
		SetExplicitSize(BSize(ShotWidth() - 1, ShotHeight() - 1));
	}

	void Set(BBitmap* bitmap, const char* message, const std::string& code)
	{
		fBitmap = bitmap;
		fMessage = message;
		fCode = code;
		Invalidate();
	}

	void Draw(BRect) override
	{
		BRect r = Bounds();
		SetLowUIColor(B_PANEL_BACKGROUND_COLOR, B_DARKEN_1_TINT);
		FillRect(r, B_SOLID_LOW);
		if (fBitmap != nullptr) {
			BRect b = fBitmap->Bounds();
			float scale = std::min(1.0f, std::min(r.Width() / b.Width(),
				r.Height() / b.Height()));
			float w = b.Width() * scale, h = b.Height() * scale;
			BRect to(floorf((r.Width() - w) / 2), floorf((r.Height() - h) / 2), 0, 0);
			to.right = to.left + w;
			to.bottom = to.top + h;
			DrawBitmap(fBitmap, b, to, B_FILTER_BITMAP_BILINEAR);
		} else {
			font_height fh;
			GetFontHeight(&fh);
			SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);
			DrawString(fMessage.String(), BPoint(
				(r.Width() - StringWidth(fMessage.String())) / 2,
				r.Height() / 2 + (fh.ascent - fh.descent) / 2));
		}
		SetHighUIColor(B_PANEL_BACKGROUND_COLOR, B_DARKEN_2_TINT);
		StrokeRect(r);
	}

	void MouseDown(BPoint) override
	{
		if (fBitmap != nullptr && !fCode.empty())
			OpenUrl(ScreenshotUrl(fCode, 1920, 1440));
	}

private:
	BBitmap* fBitmap = nullptr;
	BString fMessage;
	std::string fCode;
};


DetailView::DetailView()
	: BView("detail", 0)
{
	SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	fIcon = new DetailIcon();
	fTitle = new BStringView("title", "");
	BFont big(be_bold_font);
	big.SetSize(be_bold_font->Size() * 1.4);
	fTitle->SetFont(&big);
	fSummary = new BStringView("summary", "");
	fStars = new StarsView();
	fInfo = new BStringView("info", "");
	fInfo->SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);
	fStatus = new BStringView("status", "");
	for (BStringView* view : { fTitle, fSummary, fInfo, fStatus }) {
		// clip instead of widening the window
		view->SetExplicitMinSize(BSize(Em(8), B_SIZE_UNSET));
		view->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	}

	fInstall = new BButton("Install", new BMessage(MSG_INSTALL));
	fUninstall = new BButton("Uninstall", new BMessage(MSG_UNINSTALL));
	fOpen = new BButton("Open", new BMessage(MSG_OPEN_APP));
	fPage = new BButton("Project page", new BMessage(MSG_OPEN_PAGE));

	fDescription = new BTextView("description");
	fDescription->MakeEditable(false);
	fDescription->SetWordWrap(true);
	fDescription->SetInsets(4, 4, 4, 4);
	BScrollView* scroll = new BScrollView("descriptionScroll", fDescription, 0, false, true);

	fShot = new ScreenshotView();
	fPrevious = new BButton("previous", "◀", new BMessage(MSG_SHOT_PREVIOUS));
	fNext = new BButton("next", "▶", new BMessage(MSG_SHOT_NEXT));
	fPrevious->SetExplicitMaxSize(BSize(Em(3), B_SIZE_UNSET));
	fNext->SetExplicitMaxSize(BSize(Em(3), B_SIZE_UNSET));
	fShotLabel = new BStringView("shotLabel", "");
	fShotLabel->SetAlignment(B_ALIGN_CENTER);
	fShotLabel->SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);

	BLayoutBuilder::Group<>(this, B_HORIZONTAL)
		.SetInsets(B_USE_WINDOW_INSETS, B_USE_SMALL_INSETS, B_USE_WINDOW_INSETS,
			B_USE_WINDOW_INSETS)
		.AddGroup(B_VERTICAL, B_USE_SMALL_SPACING, 1)
			.AddGroup(B_HORIZONTAL)
				.AddGroup(B_VERTICAL)
					.Add(fIcon)
					.AddGlue()
				.End()
				.AddGroup(B_VERTICAL, 0)
					.Add(fTitle)
					.Add(fSummary)
					.Add(fStars)
					.Add(fInfo)
					.Add(fStatus)
				.End()
			.End()
			.AddGroup(B_HORIZONTAL)
				.Add(fInstall)
				.Add(fUninstall)
				.Add(fOpen)
				.Add(fPage)
				.AddGlue()
			.End()
			.Add(scroll, 1)
		.End()
		.AddGroup(B_VERTICAL, B_USE_SMALL_SPACING, 0)
			.Add(fShot)
			.AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
				.Add(fPrevious)
				.Add(fShotLabel)
				.Add(fNext)
			.End()
			.AddGlue()
		.End();

	Set(nullptr, DetailState());
}


DetailView::~DetailView()
{
	for (auto& shot : fShotCache)
		delete shot.second;
}


void
DetailView::AttachedToWindow()
{
	BView::AttachedToWindow();
	fPrevious->SetTarget(this);
	fNext->SetTarget(this);
}


void
DetailView::Set(const Entry* entry, const DetailState& state)
{
	if (entry == nullptr) {
		fName.clear();
		fDescriptionText.clear();
		fIcon->Set(nullptr, "");
		fTitle->SetText("Select a package to see more about it.");
		fSummary->SetText("");
		fStars->Set(-1, 0);
		fInfo->SetText("");
		fStatus->SetText("");
		fDescription->SetText("");
		for (BButton* button : { fInstall, fUninstall, fOpen, fPage })
			button->SetEnabled(false);
		fScreenshots.clear();
		_ForgetScreenshots();
		_ShowScreenshot();
		return;
	}

	// the same package with the same text and pictures: keep the scroll position and
	// the screenshot shown (Set() runs on every progress update too); new data from
	// HaikuDepotServer for it counts as a change
	bool same = entry->name == fName && entry->description == fDescriptionText
		&& entry->screenshots.size() == fScreenshots.size()
		&& std::equal(fScreenshots.begin(), fScreenshots.end(), entry->screenshots.begin(),
			[](const HdsScreenshot& a, const HdsScreenshot& b) { return a.code == b.code; });
	fName = entry->name;
	fIcon->Set(state.icon, entry->title);
	fTitle->SetText(entry->title.c_str());
	fSummary->SetText(entry->summary.c_str());
	fStars->Set(entry->rating, entry->ratingCount);

	std::string info;
	auto add = [&](const std::string& part) {
		if (part.empty())
			return;
		if (!info.empty())
			info += " · ";
		info += part;
	};
	if (!entry->installed.empty() && entry->UpdateAvailable() && state.note.empty())
		add("Installed " + entry->installed + ", " + entry->available + " available");
	else if (entry->held && entry->otherVendor)
		add("Installed " + entry->installed + ", " + entry->available
			+ " only from another vendor, which can't be downloaded");
	else if (entry->held)
		add("Installed " + entry->installed + ", " + entry->available
			+ " held back by another package");
	else if (!entry->installed.empty())
		add("Installed " + entry->installed);
	else if (state.note.empty())
		add(entry->available);
	add(state.note);
	if (entry->size > 0)
		add(Megabytes(entry->size));
	add(entry->source);
	add(state.categories);
	fInfo->SetText(info.c_str());

	fStatus->SetText(state.status.c_str());
	if (state.error)
		fStatus->SetHighColor(Readable(ui_color(B_FAILURE_COLOR), ViewColor()));
	else
		fStatus->SetHighUIColor(B_PANEL_TEXT_COLOR);

	fInstall->SetLabel(state.installLabel);
	fInstall->SetEnabled(state.canInstall);
	fUninstall->SetEnabled(state.canUninstall);
	fOpen->SetEnabled(state.canOpen);
	fPage->SetEnabled(state.canOpenPage);

	if (!same) {
		fDescriptionText = entry->description;
		fDescription->SetText(entry->description.c_str());
		fDescription->ScrollToOffset(0);
		fScreenshots = entry->screenshots;
		fShotIndex = 0;
		_ForgetScreenshots();
		_ShowScreenshot();
	}
}


// Frees the cached screenshots that aren't the entry's: 30 apps' would take hundreds
// of megabytes.
void
DetailView::_ForgetScreenshots()
{
	for (auto it = fShotCache.begin(); it != fShotCache.end();) {
		bool current = std::any_of(fScreenshots.begin(), fScreenshots.end(),
			[&](const HdsScreenshot& shot) { return shot.code == it->first; });
		if (current)
			++it;
		else {
			delete it->second;
			it = fShotCache.erase(it);
		}
	}
}


void
DetailView::_ShowScreenshot()
{
	bool several = fScreenshots.size() > 1;
	fPrevious->SetEnabled(several && fShotIndex > 0);
	fNext->SetEnabled(several && fShotIndex + 1 < fScreenshots.size());
	if (several) {
		BString label;
		label.SetToFormat("%d of %d", (int)fShotIndex + 1, (int)fScreenshots.size());
		fShotLabel->SetText(label);
	} else
		fShotLabel->SetText("");

	if (fScreenshots.empty()) {
		fShot->Set(nullptr, fName.empty() ? "" : "No screenshots", "");
		return;
	}
	const std::string& code = fScreenshots[fShotIndex].code;
	auto cached = fShotCache.find(code);
	if (cached != fShotCache.end()) {
		fShot->Set(cached->second, cached->second == nullptr
			? "No screenshot" : "", code);
		return;
	}
	fShot->Set(nullptr, "Loading screenshot" B_UTF8_ELLIPSIS, code);
	if (fShotPending.insert(code).second) {
		std::thread(ScreenshotThread, BMessenger(this), code, (int)ShotWidth(),
			(int)ShotHeight()).detach();
	}
}


void
DetailView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case MSG_SCREENSHOT:
		{
			std::string code = message->GetString("code", "");
			fShotPending.erase(code);
			bool shown = !fScreenshots.empty() && fScreenshots[fShotIndex].code == code;
			BBitmap* bitmap = nullptr;
			if (message->FindPointer("bitmap", (void**)&bitmap) != B_OK) {
				// not cached: tried again when it's shown again
				if (shown)
					fShot->Set(nullptr, "Could not load it", "");
				break;
			}
			// only the entry shown is kept
			bool current = std::any_of(fScreenshots.begin(), fScreenshots.end(),
				[&](const HdsScreenshot& shot) { return shot.code == code; });
			if (!current || fShotCache.count(code) > 0) {
				delete bitmap;
				break;
			}
			fShotCache[code] = bitmap;
			if (shown)
				_ShowScreenshot();
			break;
		}

		case MSG_SHOT_PREVIOUS:
			if (fShotIndex > 0) {
				fShotIndex--;
				_ShowScreenshot();
			}
			break;

		case MSG_SHOT_NEXT:
			if (fShotIndex + 1 < fScreenshots.size()) {
				fShotIndex++;
				_ShowScreenshot();
			}
			break;

		default:
			BView::MessageReceived(message);
	}
}
