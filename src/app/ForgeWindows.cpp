// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "ForgeWindows.h"

#include <Alert.h>
#include <Bitmap.h>
#include <Button.h>
#include <CheckBox.h>
#include <Clipboard.h>
#include <ColumnListView.h>
#include <ColumnTypes.h>
#include <LayoutBuilder.h>
#include <MessageRunner.h>
#include <Messenger.h>
#include <StringView.h>
#include <TextControl.h>

#include <algorithm>
#include <thread>
#include <math.h>

#include "ColumnList.h"
#include "Common.h"
#include "Packages.h"
#include "Search.h"
#include "Source.h"
#include "Work.h"


// ── A release, drawn as a card ──

struct ReleaseCard {
	Source source;
	Release release;			// empty tag when the check failed
	std::string error;
	std::string installed;		// "" when not installed
	int order = 0;				// installed vs latest: <0 an update
	BBitmap* icon = nullptr;

	~ReleaseCard() { delete icon; }

	std::string Name() const
	{
		return release.package.empty() ? ProjectPackageName(source.Name()) : release.package;
	}

	// From a CheckInstalledThread answer: takes its icon.
	ReleaseCard(const Source& s, BMessage* message)
		: source(s)
	{
		message->FindPointer("icon", (void**)&icon);
		installed = message->GetString("installed", "");
		error = message->GetString("error", "");
		if (error.empty()) {
			release.tag = message->GetString("tag", "");
			release.page = message->GetString("page", "");
			release.assetName = message->GetString("asset", "");
			release.assetUrl = message->GetString("url", "");
			release.size = message->GetInt64("size", 0);
			SplitPackageFile(release.assetName, release.package, release.version);
			ReadReleaseOthers(*message, release);
		}
		if (!installed.empty() && !release.version.empty())
			order = CompareReleaseVersion(installed, release.version);
	}

	// Starts the check of source, answered as MSG_CHECKED.
	static void Check(BMessenger target, const std::string& address, const Source& source)
	{
		std::thread(CheckInstalledThread, target, address, source,
			roundf(42 * Unit())).detach();
	}

	// For a MSG_CHECKED no card is made from.
	static void Drop(BMessage* message)
	{
		BBitmap* icon = nullptr;
		if (message->FindPointer("icon", (void**)&icon) == B_OK)
			delete icon;
	}

	static float Height()
	{
		font_height plain, bold;
		be_plain_font->GetHeight(&plain);
		be_bold_font->GetHeight(&bold);
		float text = bold.ascent + bold.descent + plain.ascent + plain.descent + 6;
		return ceilf(std::max(text, 42 * Unit()) + 22);
	}

	void Draw(BView* owner, BRect frame) const
	{
		rgb_color background = ui_color(B_LIST_BACKGROUND_COLOR);
		rgb_color text = ui_color(B_LIST_ITEM_TEXT_COLOR);
		rgb_color dim = tint_color(text, B_LIGHTEN_1_TINT);
		rgb_color good = Readable(ui_color(B_SUCCESS_COLOR), background);
		rgb_color bad = Readable(ui_color(B_FAILURE_COLOR), background);

		BFont font;
		owner->GetFont(&font);
		font_height plain, bold;
		font.GetHeight(&plain);
		be_bold_font->GetHeight(&bold);
		float mid = frame.top + frame.Height() / 2;
		float y1 = floorf(mid - 3 - bold.descent);
		float y2 = ceilf(mid + 3 + plain.ascent);

		std::string name = Name();
		float tile = roundf(42 * Unit());
		BRect box(frame.left + 12, floorf(mid - tile / 2), frame.left + 12 + tile - 1,
			floorf(mid - tile / 2) + tile - 1);
		if (icon != nullptr) {
			owner->SetDrawingMode(B_OP_ALPHA);
			owner->DrawBitmap(icon, icon->Bounds(), box);
			owner->SetDrawingMode(B_OP_COPY);
		} else
			DrawLetterTile(owner, box, name);

		float x = box.right + 14;
		float right = frame.right - 12;
		float nameWidth = floorf((right - x) * 0.45);
		float x2 = x + nameWidth + 12;

		// Name, and forge label + path
		owner->SetFont(be_bold_font);
		owner->SetHighColor(text);
		BString clipped(name.c_str());
		be_bold_font->TruncateString(&clipped, B_TRUNCATE_END, nameWidth);
		owner->DrawString(clipped.String(), BPoint(x, y1));

		BFont small(font);
		small.SetSize(font.Size() * 0.9);
		owner->SetFont(&small);
		std::string forge = ForgeName(source);
		font_height smallHeight;
		small.GetHeight(&smallHeight);
		BRect chip(x, y2 - smallHeight.ascent - 2, x + small.StringWidth(forge.c_str()) + 12,
			y2 + smallHeight.descent + 1);
		owner->SetHighColor(tint_color(background, B_DARKEN_1_TINT));
		owner->FillRoundRect(chip, chip.Height() / 2, chip.Height() / 2);
		owner->SetHighColor(dim);
		owner->DrawString(forge.c_str(), BPoint(chip.left + 6, y2));
		clipped = source.path.c_str();
		small.TruncateString(&clipped, B_TRUNCATE_MIDDLE, x + nameWidth - chip.right - 6);
		owner->DrawString(clipped.String(), BPoint(chip.right + 6, y2));

		// State: two lines in the second column
		float width = right - x2;
		auto line = [&](const BFont* f, rgb_color color, const std::string& s, float y) {
			BString t(s.c_str());
			f->TruncateString(&t, B_TRUNCATE_END, width);
			owner->SetFont(f);
			owner->SetHighColor(color);
			owner->DrawString(t.String(), BPoint(x2, y));
		};
		const std::string& latest = release.version;
		if (!error.empty()) {
			line(&font, bad, error, y1);
			line(&small, dim, installed.empty() ? source.WebUrl() : "Installed " + installed,
				y2);
		} else if (installed.empty()) {
			line(&font, text, latest + (release.size > 0
				? " · " + Megabytes(release.size) : ""), y1);
			line(&small, dim, "Not installed", y2);
		} else if (order < 0) {
			std::string from = installed + "  →  ";
			line(&font, dim, from, y1);
			BString to(latest.c_str());
			be_bold_font->TruncateString(&to, B_TRUNCATE_END,
				std::max(0.f, width - font.StringWidth(from.c_str())));
			owner->SetFont(be_bold_font);
			owner->SetHighColor(good);
			owner->DrawString(to.String(), BPoint(x2 + font.StringWidth(from.c_str()), y1));
			BFont smallBold(be_bold_font);
			smallBold.SetSize(small.Size());
			line(&smallBold, good, "Update available", y2);
		} else {
			line(&font, text, installed, y1);
			line(&small, dim, order > 0 ? "Newer than the latest release" : "Up to date", y2);
		}
		owner->SetFont(&font);
	}
};


// A preview of the release an address points to, or a message.
class PreviewView : public BView {
public:
	PreviewView()
		: BView("preview", B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE)
	{
		SetExplicitMinSize(BSize(B_SIZE_UNSET, ReleaseCard::Height()));
	}

	~PreviewView() override { delete fCard; }

	void Set(ReleaseCard* card, const char* message)
	{
		delete fCard;
		fCard = card;
		fMessage = message;
		Invalidate();
	}

	void Draw(BRect) override
	{
		BRect r = Bounds();
		SetLowUIColor(B_LIST_BACKGROUND_COLOR);
		FillRect(r, B_SOLID_LOW);
		if (fCard != nullptr)
			fCard->Draw(this, r);
		else {
			font_height h;
			GetFontHeight(&h);
			SetHighUIColor(B_LIST_ITEM_TEXT_COLOR, B_LIGHTEN_1_TINT);
			DrawString(fMessage.String(),
				BPoint(12, r.Height() / 2 + (h.ascent - h.descent) / 2));
		}
		SetHighUIColor(B_PANEL_BACKGROUND_COLOR, B_DARKEN_2_TINT);
		StrokeRect(r);
	}

private:
	ReleaseCard* fCard = nullptr;
	BString fMessage;
};


// ── The "Add app from a forge" window ──

class AddWindow : public BWindow {
public:
	AddWindow(BWindow* target)
		: BWindow(BRect(0, 0, 480, 100), "Add app from a forge", B_TITLED_WINDOW,
			B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_V_RESIZABLE
			| B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
		  fTarget(target)
	{
		// a project address on the clipboard, as Obtainium does: copied from a browser
		std::string copied;
		if (be_clipboard->Lock()) {
			const char* text;
			ssize_t length;
			if (BMessage* clip = be_clipboard->Data()) {
				if (clip->FindData("text/plain", B_MIME_TYPE, (const void**)&text, &length)
						== B_OK)
					copied = ClipboardAddress(std::string(text, length));
			}
			be_clipboard->Unlock();
		}
		fAddress = new BTextControl("Project address", copied.c_str(), nullptr);
		fAddress->SetModificationMessage(new BMessage(MSG_ADDRESS_CHANGED));
		BStringView* hint = new BStringView("hint",
			"For example https://github.com/owner/project, a GitLab or a Codeberg project.");
		hint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);
		fPreview = new PreviewView();
		fPreview->Set(nullptr, "The latest release shows here.");
		fInstallNow = new BCheckBox("Install it now", nullptr);
		fInstallNow->SetValue(B_CONTROL_ON);
		BButton* add = new BButton("Add", new BMessage(MSG_ADD));
		BLayoutBuilder::Group<>(this, B_VERTICAL)
			.SetInsets(B_USE_WINDOW_INSETS)
			.Add(fAddress)
			.Add(hint)
			.Add(fPreview)
			.Add(fInstallNow)
			.AddGroup(B_HORIZONTAL)
				.AddGlue()
				.Add(new BButton("Cancel", new BMessage(B_QUIT_REQUESTED)))
				.Add(add)
			.End();
		add->MakeDefault(true);
		fAddress->MakeFocus(true);
		if (!copied.empty()) {
			fAddress->TextView()->SelectAll();	// typing replaces it
			PostMessage(MSG_LOOKUP);
		}
		CenterIn(target->Frame());
	}

	~AddWindow() override { delete fLookup; }

	void MessageReceived(BMessage* message) override
	{
		switch (message->what) {
			case MSG_ADD_WINDOW:
				Activate();
				break;

			case MSG_ADDRESS_CHANGED:
			{
				// look the release up once typing pauses
				delete fLookup;
				BMessage lookup(MSG_LOOKUP);
				fLookup = new BMessageRunner(BMessenger(this), &lookup, 700000, 1);
				break;
			}

			case MSG_LOOKUP:
			{
				Source source;
				std::string error;
				if (!ParseSource(fAddress->Text(), source, error)) {
					fLookedUp.clear();
					fPreview->Set(nullptr, "The latest release shows here.");
					break;
				}
				if (fLookedUp == fAddress->Text())
					break;	// GitHub allows 60 lookups an hour: not one per pause
				fLookedUp = fAddress->Text();
				fPreview->Set(nullptr, "Looking up the latest release" B_UTF8_ELLIPSIS);
				ReleaseCard::Check(BMessenger(this), fLookedUp, source);
				break;
			}

			case MSG_CHECKED:
			{
				Source source;
				std::string error;
				const char* address = message->GetString("address", "");
				if (strcmp(address, fAddress->Text()) != 0
					|| !ParseSource(address, source, error)) {
					// typing back to that address must look it up again
					if (fLookedUp == address)
						fLookedUp.clear();
					ReleaseCard::Drop(message);
					break;	// an answer for an older address
				}
				if (message->HasString("error"))
					fLookedUp.clear();	// can be tried again
				fPreview->Set(new ReleaseCard(source, message), "");
				break;
			}

			case MSG_ADD:
			{
				Source source;
				std::string error;
				if (!ParseSource(fAddress->Text(), source, error)) {
					(new BAlert("Add app", error.c_str(), "OK", nullptr, nullptr,
						B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go();
					break;
				}
				BMessage add(MSG_ADD);
				add.AddString("address", fAddress->Text());
				add.AddBool("install", fInstallNow->Value() == B_CONTROL_ON);
				fTarget.SendMessage(&add);
				Quit();
				break;
			}

			default:
				BWindow::MessageReceived(message);
		}
	}

private:
	BMessenger fTarget;		// the main window, which may quit first
	BTextControl* fAddress;
	PreviewView* fPreview;
	BCheckBox* fInstallNow;
	BMessageRunner* fLookup = nullptr;
	std::string fLookedUp;	// the address last looked up, "" to look it up again
};


// ── The "Find apps on forges" window ──

enum { kResultName, kResultProject, kResultForge, kResultStars, kResultDescription };


class ResultRow : public BRow {
public:
	ResultRow(const Project& project)
		: BRow(be_plain_font->Size() + 10),
		  fProject(project)
	{
		SetField(new BStringField(project.source.Name().c_str()), kResultName);
		SetField(new BStringField(project.source.path.c_str()), kResultProject);
		SetField(new BStringField(ForgeName(project.source).c_str()), kResultForge);
		SetField(new BIntegerField((int32)std::min(project.stars, (long long)INT32_MAX)),
			kResultStars);
		SetField(new BStringField(project.description.c_str()), kResultDescription);
	}

	Project fProject;
};


class FindWindow : public BWindow {
public:
	FindWindow(BWindow* target)
		: BWindow(BRect(0, 0, 560, 540), "Find apps on forges", B_TITLED_WINDOW,
			B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
		  fTarget(target)
	{
		fQuery = new BTextControl("Search", "", nullptr);
		BButton* search = new BButton("Search", new BMessage(MSG_SEARCH));
		fStatus = new BStringView("status", "");
		fStatus->SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);
		// clips instead of widening the window, and doesn't cap its width either
		fStatus->SetExplicitMinSize(BSize(1, B_SIZE_UNSET));
		fStatus->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
		fResults = new ColumnList("results");
		fResults->AddColumn(new BStringColumn("Name", Em(10), Em(4), Em(30), B_TRUNCATE_END),
			kResultName);
		fResults->AddColumn(new BStringColumn("Project", Em(12), Em(4), Em(30),
			B_TRUNCATE_MIDDLE), kResultProject);
		fResults->AddColumn(new BStringColumn("Forge", Em(5), Em(3), Em(10), B_TRUNCATE_END),
			kResultForge);
		fResults->AddColumn(new BIntegerColumn("Stars", Em(6), Em(4), Em(10), B_ALIGN_RIGHT),
			kResultStars);
		fResults->AddColumn(new BStringColumn("Description", Em(24), Em(6), Em(80),
			B_TRUNCATE_END), kResultDescription);
		fResults->SetSortColumn(fResults->ColumnAt(kResultStars), false, false);
		fResults->SetSelectionMessage(new BMessage(MSG_RESULT_SELECTED));
		fResults->SetInvocationMessage(new BMessage(MSG_ADD));
		fResults->SetExplicitMinSize(BSize(480 * Unit(), 260 * Unit()));
		fPreview = new PreviewView();
		fPreview->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, ReleaseCard::Height()));
		fPreview->Set(nullptr, "Select a project to see its latest release.");
		fInstallNow = new BCheckBox("Install it now", nullptr);
		fInstallNow->SetValue(B_CONTROL_ON);
		fAdd = new BButton("Add", new BMessage(MSG_ADD));
		fAdd->SetEnabled(false);
		BLayoutBuilder::Group<>(this, B_VERTICAL)
			.SetInsets(B_USE_WINDOW_INSETS)
			.AddGroup(B_HORIZONTAL)
				.Add(fQuery)
				.Add(search)
			.End()
			.Add(fStatus)
			.Add(fResults, 1)
			.Add(fPreview)
			.AddGroup(B_HORIZONTAL)
				.Add(fInstallNow)
				.AddGlue()
				.Add(new BButton("Close", new BMessage(B_QUIT_REQUESTED)))
				.Add(fAdd)
			.End();
		search->MakeDefault(true);
		fQuery->MakeFocus(true);
		CenterIn(target->Frame());
		PostMessage(MSG_SEARCH);	// popular projects to start with
	}

	void MessageReceived(BMessage* message) override
	{
		switch (message->what) {
			case MSG_FIND_WINDOW:
				Activate();
				break;

			case MSG_SEARCH:
			{
				// GitHub allows 10 searches a minute without an account, and each
				// search here is two: search when asked, not while typing
				std::vector<SearchRequest> requests = SearchRequests(fQuery->Text());
				fGeneration++;
				fPending = requests.size();
				fProjects.clear();
				fErrors.clear();
				_ShowResults();
				for (const SearchRequest& request : requests)
					std::thread(SearchThread, BMessenger(this), fGeneration, request).detach();
				break;
			}

			case MSG_SEARCHED:
			{
				if (message->GetInt32("generation", -1) != fGeneration)
					break;	// an answer to an older search
				fPending--;
				std::string forge = message->GetString("forge", "");
				const char* error = message->GetString("error", nullptr);
				if (error != nullptr) {
					std::string line = forge + ": " + error;
					if (std::find(fErrors.begin(), fErrors.end(), line) == fErrors.end())
						fErrors.push_back(line);
				}
				std::vector<Project> more;
				BMessage found;
				for (int32 i = 0; message->FindMessage("project", i, &found) == B_OK; i++) {
					Project p;
					std::string parseError;
					if (!ParseSource(found.GetString("address", ""), p.source, parseError))
						continue;
					p.description = found.GetString("description", "");
					p.stars = found.GetInt64("stars", 0);
					const char* topic;
					for (int32 t = 0; found.FindString("topic", t, &topic) == B_OK; t++)
						p.topics.push_back(topic);
					more.push_back(p);
				}
				MergeProjects(fProjects, more);
				_ShowResults();
				break;
			}

			case MSG_RESULT_SELECTED:
			{
				ResultRow* item = _Selected();
				fAdd->SetEnabled(item != nullptr);
				if (item == nullptr) {
					fPreviewAddress.clear();	// reselecting it looks it up again
					fPreview->Set(nullptr, "Select a project to see its latest release.");
					break;
				}
				if (item->fProject.source.WebUrl() == fPreviewAddress)
					break;	// the same project after the list was rebuilt
				fPreviewAddress = item->fProject.source.WebUrl();
				fPreview->Set(nullptr, "Looking up the latest release" B_UTF8_ELLIPSIS);
				ReleaseCard::Check(BMessenger(this), fPreviewAddress, item->fProject.source);
				break;
			}

			case MSG_CHECKED:
			{
				ResultRow* selected = _Selected();
				const char* address = message->GetString("address", "");
				if (selected == nullptr || selected->fProject.source.WebUrl() != address) {
					ReleaseCard::Drop(message);
					break;	// an answer for another project
				}
				fPreview->Set(new ReleaseCard(selected->fProject.source, message), "");
				break;
			}

			case MSG_ADD:
			{
				ResultRow* item = _Selected();
				if (item == nullptr)
					break;
				BMessage add(MSG_ADD);
				add.AddString("address", item->fProject.source.WebUrl().c_str());
				add.AddBool("install", fInstallNow->Value() == B_CONTROL_ON);
				fTarget.SendMessage(&add);
				// stays open, to add more
				BString text;
				text.SetToFormat("Added %s to your apps.", item->fProject.source.Name().c_str());
				fStatus->SetText(text);
				break;
			}

			default:
				BWindow::MessageReceived(message);
		}
	}

private:
	ResultRow* _Selected() const
	{
		return static_cast<ResultRow*>(fResults->CurrentSelection());
	}

	// Rebuilds the list from fProjects, keeping the selection, and says how it went.
	void _ShowResults()
	{
		ResultRow* selected = _Selected();
		std::string keep = selected != nullptr ? selected->fProject.source.WebUrl() : "";
		fResults->Clear();
		for (const Project& p : fProjects) {
			ResultRow* row = new ResultRow(p);
			fResults->AddRow(row);
			if (p.source.WebUrl() == keep)
				fResults->AddToSelection(row);
		}
		if (_Selected() == nullptr) {
			fPreviewAddress.clear();
			fPreview->Set(nullptr, "Select a project to see its latest release.");
			fAdd->SetEnabled(false);
		}

		BString status;
		if (fPending > 0)
			status = "Searching" B_UTF8_ELLIPSIS;
		else if (fProjects.empty())
			status = "No projects for Haiku or Renku found.";
		else if (fProjects.size() == 1)
			status = "1 project for Haiku or Renku.";
		else
			status.SetToFormat("%d projects for Haiku or Renku.", (int)fProjects.size());
		for (const std::string& error : fErrors)
			status << "  " << error.c_str();
		fStatus->SetText(status);
	}

	BMessenger fTarget;		// the main window, which may quit first
	BTextControl* fQuery;
	BStringView* fStatus;
	BColumnListView* fResults;
	PreviewView* fPreview;
	BCheckBox* fInstallNow;
	BButton* fAdd;
	std::vector<Project> fProjects;
	std::vector<std::string> fErrors;
	std::string fPreviewAddress;
	int32 fGeneration = 0;
	int fPending = 0;
};


BWindow*
NewAddWindow(BWindow* target)
{
	return new AddWindow(target);
}


BWindow*
NewFindWindow(BWindow* target)
{
	return new FindWindow(target);
}
