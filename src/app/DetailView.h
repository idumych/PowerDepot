// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// The selected package under the list: icon, title, summary, rating, version and
// size, the action buttons, the description, and its screenshots from
// HaikuDepotServer (fetched when shown, cached by code).
#pragma once

#include <View.h>

#include <map>
#include <set>
#include <string>

#include "Catalog.h"

class BButton;
class BStringView;
class BTextView;
class DetailIcon;
class ScreenshotView;
class StarsView;

// What the window knows about the entry beyond the catalog.
struct DetailState {
	std::string status;			// "Installing…", an error, or ""
	bool error = false;
	bool canInstall = false, canUninstall = false, canOpen = false, canOpenPage = false;
	const char* installLabel = "Install";	// or "Update"
	std::string categories;		// the category names, joined
	std::string note;			// about the versions available, instead of the one
								// available in the info line, or ""
	BBitmap* icon = nullptr;	// large; not owned, kept alive by the window
};


class DetailView : public BView {
public:
	DetailView();
	~DetailView() override;

	// entry nullptr: nothing selected.
	void Set(const Entry* entry, const DetailState& state);

	void AttachedToWindow() override;
	void MessageReceived(BMessage* message) override;

private:
	void _ShowScreenshot();
	void _ForgetScreenshots();

	DetailIcon* fIcon;
	BStringView* fTitle;
	BStringView* fSummary;
	StarsView* fStars;
	BStringView* fInfo;
	BStringView* fStatus;
	BButton* fInstall;
	BButton* fUninstall;
	BButton* fOpen;
	BButton* fPage;
	BTextView* fDescription;
	ScreenshotView* fShot;
	BButton* fPrevious;
	BButton* fNext;
	BStringView* fShotLabel;

	std::string fName;			// the entry shown
	std::string fDescriptionText;	// its description, as shown
	std::vector<HdsScreenshot> fScreenshots;
	size_t fShotIndex = 0;
	std::map<std::string, BBitmap*> fShotCache;	// by code, the entry's only
	std::set<std::string> fShotPending;
};
