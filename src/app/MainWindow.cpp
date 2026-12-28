// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "MainWindow.h"

#include <Alert.h>
#include <AppFileInfo.h>
#include <Application.h>
#include <Bitmap.h>
#include <Button.h>
#include <ColumnTypes.h>
#include <ControlLook.h>
#include <DateFormat.h>
#include <File.h>
#include <FindDirectory.h>
#include <Invoker.h>
#include <LayoutBuilder.h>
#include <MenuBar.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <Notification.h>
#include <PopUpMenu.h>
#include <Roster.h>
#include <Screen.h>
#include <SplitView.h>
#include <StringView.h>
#include <TextControl.h>

#include <algorithm>
#include <set>
#include <thread>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ColumnList.h"
#include "Common.h"
#include "Defaults.h"
#include "DetailView.h"
#include "ForgeMediaWork.h"
#include "ForgeWindows.h"
#include "LogWindow.h"
#include "PlanWindow.h"
#include "Run.h"
#include "SpritzLatest.h"
#include "SpritzLatestWork.h"
#include "Work.h"


enum {
	MSG_READ_APPS = 'rdap',		// read the apps App() asked for, in a worker
};

enum { kIconColumn, kNameColumn, kSummaryColumn, kInstalledColumn, kAvailableColumn,
	kStatusColumn, kSourceColumn, kRelevanceColumn, kDateColumn, kAuthorColumn };


// A column by its field: ColumnAt() counts them as shown, which the user can reorder
static BColumn*
ColumnFor(BColumnListView* list, int32 field)
{
	for (int32 i = 0; BColumn* column = list->ColumnAt(i); i++)
		if (column->LogicalFieldNum() == field)
			return column;
	return nullptr;
}
	// Date and Author last: saved column states know the columns by number

// in the order the Status column sorts them: updates first
enum { UpdateStatus, ErrorStatus, BusyStatus, InstalledStatus, NewerStatus,
	NotInstalledStatus, UncheckedStatus };


// ── The list's columns and rows ──

// Sorts versions as versions (0.10 after 0.9); empty ones first.
class VersionColumn : public BStringColumn {
public:
	VersionColumn(const char* title, float width)
		: BStringColumn(title, width, width / 2, width * 3, B_TRUNCATE_END) {}

	int CompareFields(BField* a, BField* b) override
	{
		const char* x = static_cast<BStringField*>(a)->String();
		const char* y = static_cast<BStringField*>(b)->String();
		if (*x == '\0' || *y == '\0')
			return (*x != '\0') - (*y != '\0');
		return CompareVersions(x, y);
	}
};


class DateField : public BStringField {
public:
	DateField() : BStringField("") {}

	long long fDate = 0;
};


// The date in the user's short format; sorts by time, unknown ones first.
class DateColumn : public BStringColumn {
public:
	DateColumn(const char* title, float width)
		: BStringColumn(title, width, width / 2, width * 3, B_TRUNCATE_END) {}

	int CompareFields(BField* a, BField* b) override
	{
		long long x = static_cast<DateField*>(a)->fDate, y = static_cast<DateField*>(b)->fDate;
		return (x > y) - (x < y);
	}
};


class StatusField : public BStringField {
public:
	StatusField() : BStringField("") {}

	int fKind = NotInstalledStatus;
	float fProgress = -1;
};


// Updates in green and errors in red, a progress bar while downloading; sorts
// updates first, then errors.
class StatusColumn : public BStringColumn {
public:
	StatusColumn(const char* title, float width)
		: BStringColumn(title, width, width / 3, width * 3, B_TRUNCATE_END) {}

	void DrawField(BField* field, BRect rect, BView* parent) override
	{
		StatusField* status = static_cast<StatusField*>(field);
		if (status->fProgress >= 0) {
			BRect bar(rect.left + 6, rect.top + 3,
				rect.left + 6 + std::min(rect.Width() * 0.4f, 80 * Unit()), rect.bottom - 3);
			be_control_look->DrawStatusBar(parent, bar, bar,
				ui_color(B_PANEL_BACKGROUND_COLOR), ui_color(B_STATUS_BAR_COLOR),
				bar.left + bar.Width() * status->fProgress);
			rect.left = bar.right + 2;
		}
		rgb_color high = parent->HighColor();
		if (status->fKind == UpdateStatus)
			parent->SetHighColor(Readable(ui_color(B_SUCCESS_COLOR), parent->LowColor()));
		else if (status->fKind == ErrorStatus)
			parent->SetHighColor(Readable(ui_color(B_FAILURE_COLOR), parent->LowColor()));
		BStringColumn::DrawField(field, rect, parent);
		parent->SetHighColor(high);
	}

	int CompareFields(BField* a, BField* b) override
	{
		int x = static_cast<StatusField*>(a)->fKind, y = static_cast<StatusField*>(b)->fKind;
		return x != y ? x - y : BStringColumn::CompareFields(a, b);
	}
};


class EntryRow : public BRow {
public:
	EntryRow(const std::string& key)
		: BRow(std::max(roundf(16 * Unit()) + 6, be_plain_font->Size() + 10)),
		  fKey(key)
	{
		SetField(new BBitmapField(nullptr), kIconColumn);
		SetField(new BStringField(""), kNameColumn);
		SetField(new BStringField(""), kSummaryColumn);
		SetField(new BStringField(""), kInstalledColumn);
		SetField(new BStringField(""), kAvailableColumn);
		SetField(new StatusField(), kStatusColumn);
		SetField(new BStringField(""), kSourceColumn);
		SetField(new BIntegerField(0), kRelevanceColumn);
		SetField(new DateField(), kDateColumn);
		SetField(new BStringField(""), kAuthorColumn);
	}

	std::string fKey;
};


static bool
SetString(BRow* row, int column, const std::string& text)
{
	BStringField* field = static_cast<BStringField*>(row->GetField(column));
	if (text == field->String())
		return false;
	field->SetString(text.c_str());
	return true;
}


// The app's own icon, for the header.
class IconView : public BView {
public:
	IconView()
		: BView("icon", B_WILL_DRAW)
	{
		float size = roundf(48 * Unit());
		fIcon = new BBitmap(BRect(0, 0, size - 1, size - 1), B_RGBA32);
		// BAppFileInfo reads the resources too: the arm64 build has no icon attribute
		app_info info;
		BFile file;
		BAppFileInfo appInfo;
		if (be_app->GetAppInfo(&info) != B_OK || file.SetTo(&info.ref, B_READ_ONLY) != B_OK
			|| appInfo.SetTo(&file) != B_OK
			|| appInfo.GetIcon(fIcon, (icon_size)size) != B_OK) {
			delete fIcon;
			fIcon = nullptr;
		}
		SetExplicitSize(BSize(size - 1, size - 1));
	}

	~IconView() override { delete fIcon; }

	void AttachedToWindow() override { AdoptParentColors(); }

	void Draw(BRect) override
	{
		if (fIcon == nullptr)
			return;
		SetDrawingMode(B_OP_ALPHA);
		DrawBitmap(fIcon);
	}

private:
	BBitmap* fIcon;
};


// Written at each refresh that worked: pkgman rewrites a repository's cache only
// when the repository changed, so the cache's own time can't say when it was asked.
static std::string
RefreshedStamp()
{
	BPath path = CacheDirectory();
	return path.Path() != nullptr ? std::string(path.Path()) + "/refreshed" : "";
}


#ifndef APP_VOS
// Whether the repositories were last asked a day ago or more (or never): what is new
// in them, a system update among it, shows only after a refresh.
static bool
RepositoriesStale()
{
	BPath path;
	if (find_directory(B_SYSTEM_CACHE_DIRECTORY, &path) != B_OK)
		return false;
	std::string folder = std::string(path.Path()) + "/package-repositories";
	DIR* dir = opendir(folder.c_str());
	if (dir == nullptr)
		return true;
	time_t newest = 0;
	struct stat stamp;
	if (stat(RefreshedStamp().c_str(), &stamp) == 0)
		newest = stamp.st_mtime;
	while (dirent* item = readdir(dir)) {
		struct stat st;
		if (item->d_name[0] != '.'
			&& stat((folder + "/" + item->d_name).c_str(), &st) == 0)
			newest = std::max(newest, st.st_mtime);
	}
	closedir(dir);
	return time(nullptr) - newest > 24 * 60 * 60;
}
#endif


static const struct { ::Show show; const char* label; } kShows[] = {
	{ ::Show::Featured, "Featured" },
	{ ::Show::PowerApps, "Power apps" },
	{ ::Show::Apps, "Apps" },
	{ ::Show::AllPackages, "All packages" },
	{ ::Show::Installed, "Installed" },
	{ ::Show::Updates, "Updates" },
};


// A forge release in a message: a check's answer, or remembered in the settings.
static Release
ReleaseFrom(const BMessage& message)
{
	Release release;
	release.tag = message.GetString("tag", "");
	release.page = message.GetString("page", "");
	release.assetName = message.GetString("asset", "");
	release.assetUrl = message.GetString("url", "");
	release.size = message.GetInt64("size", 0);
	release.date = message.GetInt64("date", 0);
	SplitPackageFile(release.assetName, release.package, release.version);
	ReadReleaseOthers(message, release);
	return release;
}


static BMessage
ReleaseMessage(const Release& release)
{
	BMessage message;
	message.AddString("tag", release.tag.c_str());
	message.AddString("page", release.page.c_str());
	message.AddString("asset", release.assetName.c_str());
	message.AddString("url", release.assetUrl.c_str());
	message.AddInt64("size", release.size);
	message.AddInt64("date", release.date);
	AddReleaseOthers(message, release);
	return message;
}


static bool
SameIcon(const HdsIcon& a, const HdsIcon& b)
{
	return a.hvif == b.hvif && a.png16 == b.png16 && a.png32 == b.png32
		&& a.png64 == b.png64;
}


// ── The window ──

MainWindow::MainWindow()
	: BWindow(BRect(0, 0, 860, 640), "Power Depot", B_DOCUMENT_WINDOW,
		B_AUTO_UPDATE_SIZE_LIMITS | B_QUIT_ON_WINDOW_CLOSE)
{
	BMenuBar* menuBar = new BMenuBar("menu");
	BMenu* menu = new BMenu("File");
	menu->AddItem(new BMenuItem("Add app from a forge" B_UTF8_ELLIPSIS,
		new BMessage(MSG_ADD_WINDOW), 'N'));
	menu->AddItem(new BMenuItem("Find apps on forges" B_UTF8_ELLIPSIS,
		new BMessage(MSG_FIND_WINDOW), 'F'));
	menu->AddSeparatorItem();
	// refreshes the repositories and checks the forge apps, like PowerUp's item
	menu->AddItem(fRefreshItem = new BMenuItem("Check for updates",
		new BMessage(MSG_REFRESH), 'R'));
	menu->AddItem(new BMenuItem("Show log", new BMessage(MSG_SHOW_LOG), 'L'));
	menu->AddSeparatorItem();
	BMenuItem* about = new BMenuItem("About Power Depot" B_UTF8_ELLIPSIS,
		new BMessage(B_ABOUT_REQUESTED));
	about->SetTarget(be_app);
	menu->AddItem(about);
	menu->AddSeparatorItem();
	menu->AddItem(new BMenuItem("Quit", new BMessage(B_QUIT_REQUESTED), 'Q'));
	menuBar->AddItem(menu);

	menu = new BMenu("Package");
	menu->AddItem(fInstallItem = new BMenuItem("Install", new BMessage(MSG_INSTALL), 'I'));
	menu->AddItem(fUninstallItem = new BMenuItem("Uninstall", new BMessage(MSG_UNINSTALL)));
	menu->AddItem(fOpenAppItem = new BMenuItem("Open", new BMessage(MSG_OPEN_APP), 'O'));
	menu->AddItem(fOpenPageItem = new BMenuItem("Open project page",
		new BMessage(MSG_OPEN_PAGE)));
	menu->AddSeparatorItem();
	menu->AddItem(fUpdateAllItem = new BMenuItem("Update all", new BMessage(MSG_UPDATE_ALL)));
	menu->AddSeparatorItem();
	menu->AddItem(fRemoveItem = new BMenuItem("Remove from list", new BMessage(MSG_REMOVE)));
	menuBar->AddItem(menu);

	fTitle = new BStringView("title", "");
	BFont big(be_bold_font);
	big.SetSize(be_bold_font->Size() * 1.5);
	fTitle->SetFont(&big);
	fTitle->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	fSubtitle = new BStringView("subtitle", "");
	fSubtitle->SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);
	fSubtitle->SetExplicitMinSize(BSize(Em(10), B_SIZE_UNSET));
	fSubtitle->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	fUpdateAllButton = new BButton("Update all", new BMessage(MSG_UPDATE_ALL));

	fSearch = new BTextControl("Search", "", nullptr);
	fSearch->SetModificationMessage(new BMessage(MSG_SEARCH_CHANGED));
	fShowMenu = new BPopUpMenu("show");
	BMenuField* showField = new BMenuField("Show", fShowMenu);
	fCategoryMenu = new BPopUpMenu("category");
	BMenuField* categoryField = new BMenuField("", fCategoryMenu);

	fList = new ColumnList("packages");
	float icon = roundf(16 * Unit()) + 10;
	fList->AddColumn(new BBitmapColumn("", icon, icon, icon, B_ALIGN_CENTER), kIconColumn);
	fList->AddColumn(new BStringColumn("Name", Em(11), Em(4), Em(30), B_TRUNCATE_END),
		kNameColumn);
	fList->AddColumn(new BStringColumn("Summary", Em(22), Em(6), Em(80), B_TRUNCATE_END),
		kSummaryColumn);
	fList->AddColumn(new VersionColumn("Installed", Em(6)), kInstalledColumn);
	fList->AddColumn(new VersionColumn("Available", Em(6)), kAvailableColumn);
	fList->AddColumn(new StatusColumn("Status", Em(9)), kStatusColumn);
	fList->AddColumn(new BStringColumn("Source", Em(7), Em(3), Em(20), B_TRUNCATE_END),
		kSourceColumn);
	// hidden: the search results' order (SearchRank), see UpdateSearchSort()
	fList->AddColumn(new BIntegerColumn("Relevance", Em(5), Em(3), Em(8), B_ALIGN_RIGHT),
		kRelevanceColumn);
	// only once it's in the list: SetVisible() before AddColumn() doesn't hide it
	ColumnFor(fList, kRelevanceColumn)->SetVisible(false);
	fList->AddColumn(new DateColumn("Date", Em(6)), kDateColumn);
	fList->AddColumn(new BStringColumn("Author", Em(9), Em(3), Em(25), B_TRUNCATE_END),
		kAuthorColumn);
	fList->SetSortColumn(ColumnFor(fList, kNameColumn), false, true);
	fList->SetSelectionMessage(new BMessage(MSG_SELECTED));
	fList->SetInvocationMessage(new BMessage(MSG_INVOKE));

	fDetail = new DetailView();

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
		.Add(menuBar)
		.AddGroup(B_VERTICAL)
			.SetInsets(B_USE_WINDOW_INSETS, B_USE_WINDOW_INSETS, B_USE_WINDOW_INSETS, 0)
			.AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
				.Add(new IconView())
				.AddGroup(B_VERTICAL, 0)
					.Add(fTitle)
					.Add(fSubtitle)
				.End()
				.Add(fUpdateAllButton)
			.End()
			.AddGroup(B_HORIZONTAL)
				.Add(fSearch, 3)
				.Add(showField, 1)
				.Add(categoryField, 1)
			.End()
		.End()
		.AddSplit(B_VERTICAL, B_USE_SMALL_SPACING)
			.GetSplitView(&fSplit)
			.SetInsets(B_USE_WINDOW_INSETS, B_USE_SMALL_INSETS, B_USE_WINDOW_INSETS, 0)
			.Add(fList, 3)
			.Add(fDetail, 2)
		.End();

	LoadSettings();

	for (const auto& s : kShows) {
		BMessage* message = new BMessage(MSG_SHOW);
		message->AddInt32("show", (int32)s.show);
		BMenuItem* item = new BMenuItem(s.label, message);
		item->SetMarked(s.show == fShow);
		fShowMenu->AddItem(item);
	}
	UpdateCategoryMenu();

	UpdateHeader();
	UpdateDetail();
	fSearch->MakeFocus(true);

	fLaunchChecks = fForge.size();
	for (ForgeApp& app : fForge) {
		// the icon and screenshots cached at the last start, before the check
		std::thread(ForgeMediaThread, BMessenger(this), app.address, app.source,
			app.release, false).detach();
		Check(app);
	}
	std::thread(PackagesThread, BMessenger(this), false, true).detach();
#ifndef APP_VOS
	// as SoftwareUpdater does: a system update since the last refresh shows, in a
	// second list once refreshed, the cached one first (on V\OS a refresh asks for
	// the password: the system's updater does it)
	if (RepositoriesStale()) {
		fRefreshing = true;
		// HaikuDepotServer again too: a repository the cached list lacked has data then
		std::thread(PackagesThread, BMessenger(this), true, true).detach();
	}
#endif
#ifndef APP_VOS
	// Spritz Depot has Haiku's packages only
	std::thread(SpritzThread, BMessenger(this)).detach();
#endif
}


MainWindow::~MainWindow()
{
	fList->Clear();		// the rows point at the icons
	for (auto& icon : fSmallIcons)
		delete icon.second;
	for (auto& icon : fLargeIcons)
		delete icon.second;
	for (auto& app : fApps) {
		delete app.second.app.icon;
		delete app.second.app.smallIcon;
	}
}


bool
MainWindow::QuitRequested()
{
	for (const auto& action : fActions) {
		if (!action.second.busy)
			continue;
		BAlert* alert = new BAlert("Quit", "Packages are still being installed, updated "
			"or uninstalled. If you quit now, downloads stop and those changes may not "
			"be made.", "Quit anyway", "Don't quit", nullptr, B_WIDTH_AS_USUAL,
			B_WARNING_ALERT);
		alert->SetShortcut(1, B_ESCAPE);
		if (alert->Go() != 0)
			return false;
		break;
	}
	SaveSettings();
	StopPackageApps();
	StopForgeMedia();
	return true;
}


std::string
MainWindow::Key(const Entry& entry)
{
	// a forge app by its address, which has "://", unlike a package name
	return entry.kind == Entry::ForgeApp ? entry.address : entry.name;
}


// ── Settings ──

void
MainWindow::LoadSettings()
{
	BMessage settings;
	BFile file(SettingsPath().Path(), B_READ_ONLY);
	bool exists = file.InitCheck() == B_OK;
	bool found = exists && settings.Unflatten(&file) == B_OK;
	if (exists && !found) {
		// damaged: kept aside as "PowerDepot.bad" rather than saved over below
		settings.MakeEmpty();
		BString bad(SettingsPath().Path());
		bad << ".bad";
		rename(SettingsPath().Path(), bad.String());
	}
	if (!found) {
		// Power Depot replaces PowerUp: its apps, at the first launch
		BMessage old;
		BFile oldFile(SettingsPath("PowerUp").Path(), B_READ_ONLY);
		if (oldFile.InitCheck() == B_OK && old.Unflatten(&oldFile) == B_OK) {
			const char* text;
			for (int32 i = 0; old.FindString("address", i, &text) == B_OK; i++)
				settings.AddString("address", text);
			for (int32 i = 0; old.FindString("removed", i, &text) == B_OK; i++)
				settings.AddString("removed", text);
		}
	}

	BRect frame;
	if (settings.FindRect("frame", &frame) == B_OK
		&& BScreen(this).Frame().Contains(frame.LeftTop() + BPoint(20, 20))) {
		MoveTo(frame.LeftTop());
		ResizeTo(frame.Width(), frame.Height());
	} else
		CenterOnScreen();
	BMessage columns;
	if (settings.FindMessage("columns", &columns) == B_OK) {
		fList->LoadState(&columns);
		// a saved state may show it
		ColumnFor(fList, kRelevanceColumn)->SetVisible(false);
	}
	float weight;
	for (int32 i = 0; i < 2; i++)
		if (settings.FindFloat("split", i, &weight) == B_OK)
			fSplit->SetItemWeight(i, weight, true);
	int32 show;
	if (settings.FindInt32("show", &show) == B_OK && show >= (int32)::Show::Featured
		&& show <= (int32)::Show::PowerApps)
		fShow = (::Show)show;
	fCategory = settings.GetString("category", "");

	const char* address;
	std::vector<std::string> listed;
	for (int32 i = 0; settings.FindString("address", i, &address) == B_OK; i++) {
		if (IsReplacedApp(address))
			continue;	// PowerUp, from its list: Power Depot is its successor
		AddForgeApp(address, false, false);
		listed.push_back(address);
		// the last release seen, so the app shows as it was until the check answers
		// (GitHub allows only 60 checks an hour)
		BMessage release;
		ForgeApp* app = FindForge(address);
		if (app != nullptr && settings.FindMessage("release", i, &release) == B_OK)
			app->release = ReleaseFrom(release);
	}
	// the author's apps, for everyone, except the ones this user removed
	for (int32 i = 0; settings.FindString("removed", i, &address) == B_OK; i++)
		fRemoved.push_back(address);
	std::vector<std::string> defaults = DefaultsToAdd(listed, fRemoved);
	for (const std::string& app : defaults)
		AddForgeApp(app.c_str(), false, false);
	if (!found || !defaults.empty())
		SaveSettings();
}


void
MainWindow::SaveSettings()
{
	BMessage settings;
	settings.AddRect("frame", Frame());
	for (const ForgeApp& app : fForge) {
		settings.AddString("address", app.address.c_str());
		BMessage release = ReleaseMessage(app.release);
		settings.AddMessage("release", &release);
	}
	for (const std::string& key : fRemoved)
		settings.AddString("removed", key.c_str());
	// the user's column order and sorting, not the search's
	BMessage columns;
	if (fSearching)
		columns = fUserColumns;
	else
		fList->SaveState(&columns);
	settings.AddMessage("columns", &columns);
	settings.AddFloat("split", fSplit->ItemWeight(0));
	settings.AddFloat("split", fSplit->ItemWeight(1));
	settings.AddInt32("show", (int32)fShow);
	settings.AddString("category", fCategory.c_str());
	// written beside it and moved over it, so a crash can't leave it empty
	BString temp(SettingsPath().Path());
	temp << ".new";
	BFile file(temp.String(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (file.InitCheck() == B_OK && settings.Flatten(&file) == B_OK && file.Sync() == B_OK)
		rename(temp.String(), SettingsPath().Path());
}


// ── The catalog ──

std::vector<Entry>
MainWindow::ForgeEntries() const
{
	std::vector<Entry> entries;
	for (const ForgeApp& app : fForge) {
		Entry entry;
		entry.kind = Entry::ForgeApp;
		entry.name = app.Name();
		entry.title = entry.name;
		// the project's spelling when it's the package's name in other case: PowerVM
		std::string project = app.source.Name();
		if (app.release.package.empty()
			|| strcasecmp(project.c_str(), entry.name.c_str()) == 0)
			entry.title = project;
		entry.source = ForgeName(app.source);
		entry.address = app.address;
		entry.available = app.release.version;
		entry.size = app.release.size;
		entry.date = app.release.date;
		entry.author = app.source.path.substr(0, app.source.path.find('/'));
		entry.desktop = true;
		entry.summary = app.source.path + " on " + entry.source;
		entry.screenshots = ForgeScreenshots(app.address);
		// HaikuDepotServer's data and the package's own texts come from MergeForgeApps,
		// only when the package by this name is this project
		auto installed = fInstalled.find(entry.name);
		if (installed != fInstalled.end())
			entry.installed = installed->second.version;
		entries.push_back(entry);
	}
	return entries;
}


void
MainWindow::Merge()
{
	fCatalog = MergeCatalog(fRepository, fInstalledRecords, fHds);
	fSpritz.Apply(fCatalog, fRepository, BMessenger(this));
	std::map<std::string, std::string> tagVersions;
	for (const auto& [package, tag] : fLatestTags)
		tagVersions[package] = TagVersion(tag);
	fLatestRepositoryVersions = ApplySpritzLatest(fCatalog, tagVersions);
	MergeForgeApps(fCatalog, ForgeEntries());
#ifndef APP_VOS
	// one rule for the header, Update all, the rows, the details and Show ▸ Updates: an
	// update that can't be made isn't offered: one pkgman's plan of "pkgman update" left
	// out (perl, when texinfo needs the old libperl), or another vendor's package with no
	// file to install
	for (Entry& entry : fCatalog) {
		entry.held = entry.UpdateAvailable() && (PlanLeavesOut(entry)
			|| (entry.otherVendor && entry.vendorChangeUrl.empty()));
	}
#endif
	fIndex.clear();
	for (size_t i = 0; i < fCatalog.size(); i++) {
		fIndex[Key(fCatalog[i])] = i;
		if (!fCatalog[i].installed.empty())
			AskLatest(fCatalog[i]);
	}
	RebuildRows();
	UpdateHeader();
	UpdateDetail();
}


// Results come in bursts (a check of every forge app, then each one's media), and
// a merge of thousands of packages takes the window thread a while: one merge after
// the burst instead of one each, or input waits behind them and is dropped once the
// window's port is full.
void
MainWindow::MergeSoon()
{
	if (fMergePending)
		return;
	fMergePending = true;
	PostMessage(MSG_MERGE);
}


bool
MainWindow::SyncRow(EntryRow* row, const Entry& entry)
{
	bool changed = false;
	BBitmapField* icon = static_cast<BBitmapField*>(row->GetField(kIconColumn));
	BBitmap* bitmap = SmallIcon(entry);
	if (icon->Bitmap() != bitmap) {
		icon->SetBitmap(bitmap);
		changed = true;
	}
	changed |= SetString(row, kNameColumn, entry.title);
	changed |= SetString(row, kSummaryColumn, entry.summary);
	changed |= SetString(row, kInstalledColumn, entry.installed);
	changed |= SetString(row, kAvailableColumn, entry.available);
	changed |= SetString(row, kSourceColumn, entry.source);
	changed |= SetString(row, kAuthorColumn, entry.author);
	DateField* date = static_cast<DateField*>(row->GetField(kDateColumn));
	if (date->fDate != entry.date) {
		date->fDate = entry.date;
		BString text;
		if (entry.date != 0)
			BDateFormat().Format(text, (time_t)entry.date, B_SHORT_DATE_FORMAT);
		date->SetString(text.String());
		changed = true;
	}
	BIntegerField* rank = static_cast<BIntegerField*>(row->GetField(kRelevanceColumn));
	int value = SearchRank(entry, fSearch->Text());
	if (rank->Value() != value) {
		rank->SetValue(value);
		changed = true;
	}
	StatusField* status = static_cast<StatusField*>(row->GetField(kStatusColumn));
	int kind;
	std::string text = StatusText(entry, kind);
	float progress = -1;
	auto action = fActions.find(Key(entry));
	if (action != fActions.end() && action->second.busy && action->second.bytes >= 0
		&& action->second.total > 0)
		progress = std::min(1.0, (double)action->second.bytes / action->second.total);
	if (text != status->String() || kind != status->fKind || progress != status->fProgress) {
		status->SetString(text.c_str());
		status->fKind = kind;
		status->fProgress = progress;
		changed = true;
	}
	return changed;
}


void
MainWindow::RebuildRows()
{
	std::string query = fSearch->Text();
	std::vector<const Entry*> matching;
	std::set<std::string> keys;
	for (const Entry& entry : fCatalog) {
		if (Matches(entry, fShow, fCategory, query)) {
			matching.push_back(&entry);
			keys.insert(Key(entry));
		}
	}

	EntryRow* selected = static_cast<EntryRow*>(fList->CurrentSelection());
	std::string keep = selected != nullptr ? selected->fKey : "";

	// most rows go: start again, which is faster than removing them one by one
	size_t staying = 0;
	for (const auto& row : fRows)
		staying += keys.count(row.first);
	if (staying < fRows.size() / 2) {
		fList->Clear();
		fRows.clear();
	} else {
		for (auto it = fRows.begin(); it != fRows.end();) {
			if (keys.count(it->first) == 0) {
				fList->RemoveRow(it->second);
				delete it->second;
				it = fRows.erase(it);
			} else
				++it;
		}
	}

	for (const Entry* entry : matching) {
		std::string key = Key(*entry);
		auto found = fRows.find(key);
		if (found != fRows.end()) {
			if (SyncRow(found->second, *entry))
				fList->UpdateRow(found->second);
			continue;
		}
		EntryRow* row = new EntryRow(key);
		SyncRow(row, *entry);
		fRows[key] = row;
		fList->AddRow(row);
	}

	if (!keep.empty()) {
		auto found = fRows.find(keep);
		if (found != fRows.end() && fList->CurrentSelection() != found->second) {
			fList->DeselectAll();
			fList->AddToSelection(found->second);
		}
	}
	// BColumnListView scrolls what's on screen with CopyBits as rows come and go;
	// while the window is busy (loading) those copies have left one row drawn over
	// the others, so paint the whole list from its rows again
	for (int32 i = 0; i < fList->CountChildren(); i++)
		fList->ChildAt(i)->Invalidate();
}


void
MainWindow::UpdateSearchSort()
{
	// while there's search text the list is sorted by relevance (then name), so the
	// names that match come first; the user's sorting comes back when it's cleared.
	// A click on a column heading sorts by that column meanwhile.
	bool searching = BString(fSearch->Text()).Trim().Length() > 0;
	if (searching == fSearching)
		return;
	fSearching = searching;
	if (searching) {
		fUserColumns.MakeEmpty();
		fList->SaveState(&fUserColumns);
		fList->SetSortColumn(ColumnFor(fList, kRelevanceColumn), false, true);
		fList->SetSortColumn(ColumnFor(fList, kNameColumn), true, true);
	} else {
		fList->LoadState(&fUserColumns);
		ColumnFor(fList, kRelevanceColumn)->SetVisible(false);
	}
}


void
MainWindow::UpdateEntry(const std::string& key)
{
	SyncEntryRow(key);
	UpdateHeader();
	UpdateDetail();
}


// Only the row: for many keys at once, followed by one UpdateHeader() and
// UpdateDetail() (each goes through the whole catalog)
void
MainWindow::SyncEntryRow(const std::string& key)
{
	const Entry* entry = Find(key);
	auto row = fRows.find(key);
	if (entry != nullptr && row != fRows.end() && SyncRow(row->second, *entry))
		fList->UpdateRow(row->second);
}


void
MainWindow::Begin(const std::string& key, const char* verb, const char* text)
{
	Action& action = fActions[key];
	action = Action();
	action.busy = true;
	action.verb = verb;
	action.text = text;
	SyncEntryRow(key);
}


/*!	Ends the actions of keys: with error (when not empty) shown on their rows, else
	forgotten. Then, once nothing is busy, the restart a system update asked for.
*/
void
MainWindow::Finish(const std::vector<std::string>& keys, const char* error)
{
	int32 generation = ReloadInstalled();
	for (const std::string& key : keys) {
		Action& action = fActions[key];
		if (error != nullptr && *error != '\0') {
			action = Action();
			action.error = error;
			fFinishing.erase(key);
		} else {
			// busy until the reload shows the change: no Install button meanwhile
			action.busy = true;
			action.bytes = -1;
			action.text = "Finishing" B_UTF8_ELLIPSIS;
			fFinishing[key] = generation;
		}
		SyncEntryRow(key);
	}
	UpdateHeader();
	UpdateDetail();
	MaybeAskRestart();
}


void
MainWindow::MaybeAskRestart()
{
	if (!fRestartPending)
		return;
	for (const auto& action : fActions)
		if (action.second.busy)
			return;
	fRestartPending = false;
	AskRestart();
}


void
MainWindow::UpdateCategoryMenu()
{
	while (BMenuItem* item = fCategoryMenu->RemoveItem((int32)0))
		delete item;
	BMessage* message = new BMessage(MSG_CATEGORY);
	message->AddString("code", "");
	BMenuItem* all = new BMenuItem("All categories", message);
	fCategoryMenu->AddItem(all);
	bool marked = false;
	for (const HdsCategory& category : fCategories) {
		message = new BMessage(MSG_CATEGORY);
		message->AddString("code", category.code.c_str());
		BMenuItem* item = new BMenuItem(category.name.c_str(), message);
		if (category.code == fCategory) {
			item->SetMarked(true);
			marked = true;
		}
		fCategoryMenu->AddItem(item);
	}
	if (!marked && !fCategory.empty()) {
		// a remembered category before HaikuDepotServer's names arrive
		message = new BMessage(MSG_CATEGORY);
		message->AddString("code", fCategory.c_str());
		BMenuItem* item = new BMenuItem(fCategory.c_str(), message);
		item->SetMarked(true);
		fCategoryMenu->AddItem(item);
		marked = true;
	}
	if (!marked)
		all->SetMarked(true);
}


void
MainWindow::UpdateHeader()
{
	int updates = 0, busy = 0, apps = 0, system = 0;
#ifdef APP_VOS
	int others = 0;
#endif
	const Entry* busyEntry = nullptr;
	for (const Entry& entry : fCatalog) {
		if (AppUpdate(entry))
			updates++;
		system += SystemUpdate(entry);
#ifdef APP_VOS
		// by kind: a busy app or one whose check failed isn't a system package
		others += entry.UpdateAvailable() && entry.kind != Entry::ForgeApp && !entry.desktop
			&& fLatestRepositoryVersions.count(entry.name) == 0;
#endif
		if (Busy(entry)) {
			busy++;
			busyEntry = &entry;
		}
		apps += Matches(entry, ::Show::Apps, "", "");
	}

	BString title;
	if (!fPackagesLoaded)
		title = "Loading packages" B_UTF8_ELLIPSIS;
	else if (busy == 1) {
		title.SetToFormat("%s %s" B_UTF8_ELLIPSIS, fActions[Key(*busyEntry)].verb,
			busyEntry->title.c_str());
	} else if (busy > 1)
		title.SetToFormat("Working on %d packages" B_UTF8_ELLIPSIS, busy);
	else if (updates == 0 && system > 0)
		title = "System update available";
	else if (updates == 0)
		title = "Everything is up to date";
	else if (updates == 1)
		title = system > 0 ? "1 update and a system update available" : "1 update available";
	else if (system > 0)
		title.SetToFormat("%d updates and a system update available", updates);
	else
		title.SetToFormat("%d updates available", updates);
	fTitle->SetText(title);

	std::string subtitle;
	if (fPackagesLoaded) {
		subtitle = Thousands(fCatalog.size()) + (fCatalog.size() == 1 ? " package" : " packages")
			+ " · " + Thousands(apps) + (apps == 1 ? " app" : " apps");
		if (fRows.size() != fCatalog.size())
			subtitle += " · " + Thousands(fRows.size()) + " shown";
	}
	auto add = [&](const std::string& part) {
		if (!subtitle.empty())
			subtitle += " · ";
		subtitle += part;
	};
	if (fRefreshing)
		add("refreshing repositories" B_UTF8_ELLIPSIS);
	if (!fRefreshError.empty())
		add(fRefreshError);
	if (system == 0 && fSystemKeys.empty())
		fSystemNote.clear();	// updated another way since: nothing left to say
	if (!fSystemNote.empty())
		add(fSystemNote);
	if (system > 0 && !fSystemCheckError.empty())
		add(fSystemCheckError);	// the system updates offered weren't checked
	if (!fPackagesError.empty())
		add(fPackagesError);
#ifdef APP_VOS
	// the system's updater updates them, not Update all
	if (fPackagesLoaded && others > 0)
		add(Thousands(others) + (others == 1 ? " system package" : " system packages")
			+ " can be updated with the system's updater");
#endif
	if (fHdsLoading) {
#ifdef APP_VOS
		add("loading the Store's app data" B_UTF8_ELLIPSIS);
#else
		add("loading HaikuDepotServer data" B_UTF8_ELLIPSIS);
#endif
	}
	else if (!fHdsError.empty())
		add(fHdsError);
	fSubtitle->SetText(subtitle.c_str());

	fUpdateAllButton->SetEnabled(updates + system > 0);
	fUpdateAllItem->SetEnabled(updates + system > 0);
	fRefreshItem->SetEnabled(!fRefreshing);
}


void
MainWindow::UpdateDetail()
{
	const Entry* entry = Selected();
	DetailState state;
	if (entry != nullptr) {
		int kind;
		std::string status = StatusText(*entry, kind);
		auto action = fActions.find(Key(*entry));
		if (kind == BusyStatus || kind == ErrorStatus) {
			state.status = status;
			state.error = kind == ErrorStatus;
		} else if (action != fActions.end() && !action->second.error.empty()) {
			state.status = action->second.error;
			state.error = true;
		} else if (const Entry* holder = NameHolder(*entry)) {
			state.status = "To install this, first uninstall " + holder->title + " "
				+ holder->installed + (holder->source.empty() ? "" : " from " + holder->source)
				+ ": it has the same package name.";
		}
		auto notice = fNotices.find(Key(*entry));
		if (notice != fNotices.end() && !state.error)
			state.status = notice->second;	// the row says what's going on
		AskLatest(*entry);
		auto repositoryVersion = fLatestRepositoryVersions.find(entry->name);
		if (entry->kind == Entry::RepositoryPackage
			&& repositoryVersion != fLatestRepositoryVersions.end()) {
			// the line starts with the newest version already
			state.note = "newest release; Spritz Depot's repository has "
				+ repositoryVersion->second;
		}
		state.canInstall = CanInstall(*entry)
			&& (entry->installed.empty() || entry->UpdateAvailable());
		state.installLabel = entry->UpdateAvailable() ? "Update" : "Install";
		state.canUninstall = !Busy(*entry) && !entry->installed.empty();
		const AppInfo* app = App(*entry);
		state.canOpen = !Busy(*entry) && app != nullptr && !app->app.name.empty();
		state.canOpenPage = !PageUrl(*entry).empty();
		for (const std::string& code : entry->categories) {
			for (const HdsCategory& category : fCategories) {
				if (category.code == code) {
					state.categories += (state.categories.empty() ? "" : ", ") + category.name;
					break;
				}
			}
		}
		state.icon = LargeIcon(*entry);
		fInstallItem->SetLabel(state.installLabel);
		fOpenAppItem->SetLabel(state.canOpen ? ("Open " + app->app.name).c_str() : "Open");
	} else {
		fInstallItem->SetLabel("Install");
		fOpenAppItem->SetLabel("Open");
	}
	fDetail->Set(entry, state);
	fInstallItem->SetEnabled(state.canInstall);
	fUninstallItem->SetEnabled(state.canUninstall);
	fOpenAppItem->SetEnabled(state.canOpen);
	fOpenPageItem->SetEnabled(state.canOpenPage);
	fRemoveItem->SetEnabled(entry != nullptr && entry->kind == Entry::ForgeApp
		&& !Busy(*entry));
}


/*!	Reads the installed packages again in another thread, under PackageReadLock
	(Packages.h): MSG_RELOADED. Returns the reload's generation (see fFinishing).
*/
int32
MainWindow::ReloadInstalled()
{
	int32 generation = ++fReloadGeneration;
	BMessenger target(this);
	std::thread([target, generation] {
		PackageData* data = new PackageData;
		{
			std::lock_guard<std::mutex> heavy(PackageReadLock());
			ReadInstalled(data->installed, data->installedFiles);
		}
		BMessage message(MSG_RELOADED);
		message.AddPointer("data", data);
		message.AddInt32("generation", generation);
		if (target.SendMessage(&message) != B_OK) {
			std::lock_guard<std::mutex> heavy(PackageReadLock());
			delete data;
		}
	}).detach();
	return generation;
}


// The old lists freed in another thread, under PackageReadLock (Packages.h)
void
MainWindow::SwapInstalled(PackageData& data)
{
	auto* old = new std::pair<std::vector<PackageRecord>, std::map<std::string, Installed>>(
		std::move(fInstalledRecords), std::move(fInstalled));
	fInstalledRecords = std::move(data.installed);
	fInstalled = std::move(data.installedFiles);
	std::thread([old] {
		std::lock_guard<std::mutex> heavy(PackageReadLock());
		delete old;
	}).detach();
}


// ── Entries ──

const Entry*
MainWindow::Find(const std::string& key) const
{
	auto found = fIndex.find(key);
	return found != fIndex.end() ? &fCatalog[found->second] : nullptr;
}


const Entry*
MainWindow::Selected() const
{
	EntryRow* row = static_cast<EntryRow*>(fList->CurrentSelection());
	return row != nullptr ? Find(row->fKey) : nullptr;
}


MainWindow::ForgeApp*
MainWindow::FindForge(const std::string& address)
{
	for (ForgeApp& app : fForge)
		if (app.address == address)
			return &app;
	return nullptr;
}


void
MainWindow::Select(const std::string& key)
{
	auto found = fRows.find(key);
	if (found == fRows.end()) {
		// filtered out: show the apps, unfiltered
		fShow = ::Show::Apps;
		fCategory.clear();
		fSearch->SetModificationMessage(nullptr);
		fSearch->SetText("");
		fSearch->SetModificationMessage(new BMessage(MSG_SEARCH_CHANGED));
		for (int32 i = 0; BMenuItem* item = fShowMenu->ItemAt(i); i++)
			item->SetMarked(kShows[i].show == fShow);
		UpdateCategoryMenu();
		RebuildRows();
		UpdateSearchSort();
		UpdateHeader();
		found = fRows.find(key);
		if (found == fRows.end())
			return;
	}
	fList->DeselectAll();
	fList->AddToSelection(found->second);
	fList->ScrollTo(found->second);
}


bool
MainWindow::Busy(const Entry& entry) const
{
	auto action = fActions.find(Key(entry));
	return action != fActions.end() && action->second.busy;
}


/*!	An update the header counts as an app's. The rest (haiku, compilers, libraries)
	is a system update: Update all brings it too on Haiku and Renku, as
	SoftwareUpdater does; on V\OS it stays with the system's own updater.
*/
bool
MainWindow::AppUpdate(const Entry& entry) const
{
	// a newer forge release of a Spritz Depot package is installed like an app's,
	// whether or not it is one (UpdateAll): pkgman update can't get it
	return entry.UpdateAvailable() && CanInstall(entry)
		&& (entry.kind == Entry::ForgeApp || entry.desktop
			|| fLatestRepositoryVersions.count(entry.name) > 0 || InHome(entry)
			|| !entry.vendorChangeUrl.empty());
}


bool
MainWindow::InHome(const Entry& entry) const
{
#ifdef APP_VOS
	return false;
#else
	auto installed = fInstalled.find(entry.name);
	BPath home;
	return installed != fInstalled.end()
		&& find_directory(B_USER_CONFIG_DIRECTORY, &home) == B_OK
		&& installed->second.root == home;
#endif
}


bool
MainWindow::SystemUpdate(const Entry& entry) const
{
#ifdef APP_VOS
	return false;
#else
	// held ones aren't UpdateAvailable(); with no plan read, the update is offered as
	// the row offers it
	return entry.UpdateAvailable() && !entry.desktop && PlanCovers(entry) && CanInstall(entry);
#endif
}


// "pkgman update" without names: the system's repository packages, of their vendor
bool
MainWindow::PlanCovers(const Entry& entry) const
{
#ifdef APP_VOS
	return false;
#else
	return entry.kind != Entry::ForgeApp && !entry.otherVendor
		&& fLatestRepositoryVersions.count(entry.name) == 0 && !InHome(entry);
#endif
}


// pkgman was asked about this version (the last check, which didn't fail) and its plan
// left it out: the update can't be made now
bool
MainWindow::PlanLeavesOut(const Entry& entry) const
{
	return fSystemPlanRead && PlanCovers(entry)
		&& fSystemAsked.count({ entry.name, entry.available }) > 0
		&& fSystemPlan.count(entry.name) == 0;
}


/*!	The entry of another project whose package by the same name is installed, or
	nullptr. Only one package per name can be installed, and pkgman won't swap one
	project's for another's without asking about a "vendor change", so that one has
	to be uninstalled first.
*/
const Entry*
MainWindow::NameHolder(const Entry& entry) const
{
	std::string key = Key(entry);
	for (const Entry& other : fCatalog)
		if (other.name == entry.name && !other.installed.empty() && Key(other) != key)
			return &other;
	return nullptr;
}


bool
MainWindow::CanInstall(const Entry& entry) const
{
	if (Busy(entry) || NameHolder(entry) != nullptr)
		return false;
	if (entry.kind == Entry::ForgeApp) {
		for (const ForgeApp& app : fForge)
			if (app.address == entry.address)
				return !app.checking && app.error.empty() && !app.release.tag.empty();
		return false;
	}
	return !entry.available.empty();
}


std::string
MainWindow::StatusText(const Entry& entry, int& kind) const
{
	auto action = fActions.find(Key(entry));
	if (action != fActions.end() && action->second.busy) {
		kind = BusyStatus;
		const Action& a = action->second;
		if (a.bytes < 0)
			return a.text;
		return "Downloading " + Megabytes(a.bytes)
			+ (a.total > 0 ? " of " + Megabytes(a.total) : "");
	}
	if (action != fActions.end() && !action->second.error.empty()) {
		kind = ErrorStatus;
		return action->second.error;
	}
	if (entry.kind == Entry::ForgeApp) {
		for (const ForgeApp& app : fForge) {
			if (app.address != entry.address)
				continue;
			if (app.checking) {
				kind = BusyStatus;
				return "Checking" B_UTF8_ELLIPSIS;
			}
			if (!app.error.empty()) {
				kind = ErrorStatus;
				return app.error;
			}
		}
	}
	if (entry.installed.empty()) {
		kind = entry.available.empty() ? UncheckedStatus : NotInstalledStatus;
		return "";
	}
	if (entry.UpdateAvailable()) {
		kind = UpdateStatus;
		return "Update available";
	}
	if (entry.held) {
		kind = InstalledStatus;
		return "Update held back";
	}
	if (entry.kind == Entry::ForgeApp && !entry.available.empty()
		&& CompareReleaseVersion(entry.installed, entry.available) > 0) {
		kind = NewerStatus;
		return "Newer than the latest release";
	}
	kind = InstalledStatus;
	return "Installed";
}


// ── Icons ──

const MainWindow::AppInfo*
MainWindow::App(const Entry& entry)
{
	auto installed = fInstalled.find(entry.name);
	if (installed == fInstalled.end())
		return nullptr;
	std::string version = installed->second.version;
	AppInfo& info = fApps[entry.name];
	if (info.version == version)
		return &info;
	// read in a worker (MSG_PACKAGE_APP), once per installed version: parsing a big
	// package (gcc, llvm, qt) takes long
	if (info.requested != version) {
		info.requested = version;
		if (fAppQueue.empty())
			PostMessage(MSG_READ_APPS);
		fAppQueue.push_back(entry.name);
	}
	return nullptr;
}


BBitmap*
MainWindow::SmallIcon(const Entry& entry)
{
	auto own = fEntryIcons.find(Key(entry));
	if (own != fEntryIcons.end()) {
		BBitmap*& mine = fSmallIcons["\x01" + own->first];
		if (mine == nullptr)
			mine = HdsIconBitmap(own->second, roundf(16 * Unit()));
		if (mine != nullptr)
			return mine;
	}
	auto cached = fSmallIcons.find(entry.name);
	if (cached != fSmallIcons.end() && cached->second != nullptr)
		return cached->second;
	BBitmap* icon = nullptr;
	auto hds = fHdsIcons.find(entry.name);
	if (hds != fHdsIcons.end())
		icon = HdsIconBitmap(hds->second, roundf(16 * Unit()));
	if (icon != nullptr) {
		fSmallIcons[entry.name] = icon;
		return icon;
	}
	// the installed package's own icon: read for apps only, libraries rarely have one
	if (!entry.installed.empty() && (entry.desktop || entry.kind == Entry::ForgeApp)) {
		const AppInfo* app = App(entry);
		if (app != nullptr && app->app.smallIcon != nullptr)
			return app->app.smallIcon;
	}
	return GenericIcon();
}


BBitmap*
MainWindow::LargeIcon(const Entry& entry)
{
	auto own = fEntryIcons.find(Key(entry));
	if (own != fEntryIcons.end()) {
		BBitmap*& mine = fLargeIcons["\x01" + own->first];
		if (mine == nullptr)
			mine = HdsIconBitmap(own->second, roundf(64 * Unit()));
		if (mine != nullptr)
			return mine;
	}
	auto cached = fLargeIcons.find(entry.name);
	if (cached != fLargeIcons.end())
		return cached->second;
	BBitmap* icon = nullptr;
	auto hds = fHdsIcons.find(entry.name);
	if (hds != fHdsIcons.end())
		icon = HdsIconBitmap(hds->second, roundf(64 * Unit()));
	if (icon != nullptr) {
		fLargeIcons[entry.name] = icon;
		return icon;
	}
	if (!entry.installed.empty()) {
		const AppInfo* app = App(entry);
		if (app != nullptr)
			return app->app.icon;
	}
	return nullptr;
}


// ── Actions ──

/*!	Checks whether the forge an entry from Spritz Depot's repository follows has a
	newer release than the repository (once a session; the answer is cached for
	hours): for the installed ones and the one selected only.
*/
void
MainWindow::AskLatest(const Entry& entry)
{
	if (entry.kind != Entry::RepositoryPackage || entry.source != "Spritz Depot"
		|| fLatestAsked.count(entry.name) > 0)
		return;
	const SpritzApp* app = fSpritz.Find(entry.name);
	if (app == nullptr || app->latestRepo.empty())
		return;
	fLatestAsked.insert(entry.name);
	CheckSpritzLatest(BMessenger(this), entry.name, *app);
}


void
MainWindow::AddForgeApp(const char* address, bool check, bool install)
{
	Source source;
	std::string error;
	if (!ParseSource(address, source, error))
		return;
	// the same project however it's spelled: forges ignore case in addresses
	std::string key = AddressKey(address);
	for (ForgeApp& app : fForge) {
		if (AddressKey(app.address) == key) {
			if (check) {
				Select(app.address);
				if (const Entry* entry = Find(app.address); install && entry != nullptr)
					Install(*entry);
			}
			return;
		}
	}
	ForgeApp app;
	app.source = source;
	app.address = address;
	app.installAfterCheck = install;
	fForge.push_back(app);
	if (check) {
		Check(fForge.back());
		SaveSettings();
		Merge();
		Select(address);
	}
}


void
MainWindow::Check(ForgeApp& app)
{
	if (app.checking)
		return;
	app.checking = true;
	app.error.clear();
	std::thread(CheckThread, BMessenger(this), app.address, app.source, app.release).detach();
}


void
MainWindow::Install(const Entry& entry)
{
	if (!CanInstall(entry) || (!entry.installed.empty() && !entry.UpdateAvailable()))
		return;
	std::string key = Key(entry);
	bool update = !entry.installed.empty();
	BMessage run;
	run.AddString("verb", update ? "update" : "install");
	run.AddString("key", key.c_str());
	run.AddString("name", entry.name.c_str());
	run.AddString("title", entry.title.c_str());
	run.AddBool("home", update && InHome(entry));	// pkgman -H (Work.h)
	Begin(key, update ? "Updating" : "Installing", "");
	Action& action = fActions[key];
	fNotices.erase(key);
	if (update && entry.otherVendor) {
		// the same name from another vendor may be another program (GNU hello for a
		// forge app's hello): the user checks it first, even in Update all and through
		// a Spritz Depot release, as for a forge release that replaces an installed package
		std::string from, to;
		for (const PackageRecord& record : fInstalledRecords)
			if (record.name == entry.name)
				from = record.vendor;
		for (const PackageRecord& record : fRepository)
			if (record.name == entry.name && record.version == entry.available
				&& record.vendor != from)
				to = record.vendor;
		if (from.empty())
			from = "another vendor";
		if (to.empty())
			to = "another vendor";
		run.AddBool("confirm", true);
		run.AddString("note", ("This replaces the installed package from " + from
			+ " with " + to + "'s package of the same name: check it's the same program.").c_str());
	}
	auto repositoryVersion = fLatestRepositoryVersions.find(entry.name);
	const SpritzApp* spritzApp = fSpritz.Find(entry.name);
	SpritzReleaseInstall release;
	if (entry.kind == Entry::RepositoryPackage
		&& repositoryVersion != fLatestRepositoryVersions.end() && spritzApp != nullptr
		&& SpritzLatestForge(*spritzApp, release.source)) {
		// Spritz Depot's repository is behind the forge: the release's package, or
		// the repository's when it can't be had (SpritzReleaseInstallThread)
		release.tag = fLatestTags[entry.name];
		release.match = spritzApp->latestMatch;
		release.package = entry.name;
		release.repositoryVersion = repositoryVersion->second;
		action.text = "Waiting" B_UTF8_ELLIPSIS;
		std::thread(SpritzReleaseInstallThread, BMessenger(this), run, release).detach();
	} else if (entry.kind == Entry::ForgeApp) {
		// downloaded first; its plan follows (ForgeInstallThread)
		ForgeApp* app = FindForge(entry.address);
		action.text = "Waiting" B_UTF8_ELLIPSIS;
		action.total = app->release.size;
		std::thread(ForgeInstallThread, BMessenger(this), run, app->release).detach();
	} else if (update && !entry.vendorChangeUrl.empty() && SafeFileName(
			entry.vendorChangeUrl.substr(entry.vendorChangeUrl.rfind('/') + 1))) {
		// another vendor's package: pkgman takes it only as a file ("Nothing to do"
		// by name), downloaded first like a forge app's (ForgeInstallThread)
		Release file;
		file.assetUrl = entry.vendorChangeUrl;
		file.assetName = entry.vendorChangeUrl.substr(entry.vendorChangeUrl.rfind('/') + 1);	// safe: above
		file.package = entry.name;
		file.version = entry.available;
		file.size = entry.size;
		action.text = "Waiting" B_UTF8_ELLIPSIS;
		action.total = entry.size;
		std::thread(ForgeInstallThread, BMessenger(this), run, file).detach();
	} else {
		// "pkgman install" leaves an installed package as it is: an update is "update"
		run.AddString("argv", update ? "update" : "install");
		if (run.GetBool("home"))
			run.AddString("argv", "-H");	// pkgman: the system's otherwise
		run.AddString("argv", entry.name.c_str());
		action.text = "Preparing" B_UTF8_ELLIPSIS;
		std::thread(PlanThread, BMessenger(this), run).detach();
	}
	UpdateEntry(key);
}


void
MainWindow::Uninstall(const Entry& entry)
{
	if (Busy(entry) || entry.installed.empty())
		return;
	// pkgman's plan first: it uninstalls what needs the package too, which the user
	// sees and confirms (PlanWindow)
	std::string key = Key(entry);
	BMessage run;
	run.AddString("verb", "uninstall");
	run.AddString("argv", "uninstall");
	if (InHome(entry))
		run.AddString("argv", "-H");
	run.AddString("argv", entry.name.c_str());
	run.AddString("key", key.c_str());
	run.AddString("name", entry.name.c_str());
	run.AddString("title", entry.title.c_str());
	Begin(key, "Uninstalling", "Preparing" B_UTF8_ELLIPSIS);
	std::thread(PlanThread, BMessenger(this), run).detach();
	UpdateEntry(key);
}


void
MainWindow::UpdateAll()
{
	std::vector<const Entry*> forge, packages;
	bool system = false;
	for (const Entry& entry : fCatalog) {
		if (SystemUpdate(entry)) {
			system = true;
			packages.push_back(&entry);
		}
		if (!AppUpdate(entry))
			continue;
		// a Spritz Depot app with a newer release than its repository too: alone
		// … an app installed in home, which needs pkgman's -H, and another vendor's
		// newer package, installed from its file
		(entry.kind == Entry::ForgeApp || fLatestRepositoryVersions.count(entry.name) > 0
			|| InHome(entry) || !entry.vendorChangeUrl.empty() ? forge : packages)
			.push_back(&entry);
	}
	for (const Entry* entry : forge)
		Install(*entry);
	if (packages.empty())
		return;
	// one pkgman for the repositories' packages, its plan checked like one's
	BMessage run;
	run.AddString("verb", "update");
	run.AddString("argv", "update");
	// no names: every package, as SoftwareUpdater does; always shown before it's done
	run.AddBool("system", system);
	for (const Entry* entry : packages) {
		std::string key = Key(*entry);
		if (!system)
			run.AddString("argv", entry->name.c_str());
		run.AddString("key", key.c_str());
		run.AddString("name", entry->name.c_str());
		Begin(key, "Updating", "Preparing" B_UTF8_ELLIPSIS);
	}
	UpdateHeader();
	UpdateDetail();
	BString title;
	if (system)
		title = "the system";
	else if (packages.size() == 1)
		title = packages[0]->title.c_str();
	else
		title.SetToFormat("%d apps", (int)packages.size());
	run.AddString("title", title.String());
	std::thread(PlanThread, BMessenger(this), run).detach();
}


void
MainWindow::ApplyPlan(const BMessage& plan)
{
	// the same command with -y: pkgman plans again, so if a repository changed in
	// the meantime the changes can differ a little from the ones shown
	std::vector<std::string> argv;
	const char* arg;
	for (int32 i = 0; plan.FindString("argv", i, &arg) == B_OK; i++) {
		argv.push_back(arg);
		if (i == 0)
			argv.push_back("-y");
	}
	std::string verb = plan.GetString("verb", "install");
	const char* text = verb == "uninstall" ? "Uninstalling" B_UTF8_ELLIPSIS
		: verb == "update" ? "Updating" B_UTF8_ELLIPSIS : "Installing" B_UTF8_ELLIPSIS;
#ifndef APP_VOS
	// the plan updates the haiku package (named or not: "pkgman update" takes all):
	// its keys' end asks for a restart (MSG_PKGMAN_DONE)
	const char* package;
	for (int32 i = 0; plan.FindString("package", i, &package) == B_OK; i++) {
		// haiku_x86: the 32-bit side of a "gcc2h" system
		if (strcmp(package, "haiku") == 0 || strcmp(package, "haiku_x86") == 0) {
			for (const std::string& key : PlanKeys(plan))
				fRestartKeys.insert(key);
			break;
		}
	}
#endif
	std::vector<std::string> keys = PlanKeys(plan);
	if (plan.GetBool("system")) {
		fSystemNote.clear();
		fSystemKeys.insert(keys.begin(), keys.end());
	}
	for (const std::string& key : keys) {
		Action& action = fActions[key];
		action.busy = true;
		action.bytes = -1;
		action.text = text;
		SyncEntryRow(key);
	}
	UpdateHeader();
	UpdateDetail();
	std::vector<std::string> files;
	const char* file;
	for (int32 i = 0; plan.FindString("file", i, &file) == B_OK; i++)
		files.push_back(file);
	std::thread(PkgmanThread, BMessenger(this), argv, keys, files).detach();
}


std::vector<std::string>
MainWindow::PlanKeys(const BMessage& plan)
{
	std::vector<std::string> keys;
	const char* key;
	for (int32 i = 0; plan.FindString("key", i, &key) == B_OK; i++)
		keys.push_back(key);
	return keys;
}


void
MainWindow::EndPlan(const BMessage& plan, const char* error)
{
	const char* file;
	for (int32 i = 0; plan.FindString("file", i, &file) == B_OK; i++)
		unlink(file);
	Finish(PlanKeys(plan), error);
}


// The page "Project page" opens, or "" when the package has none.
std::string
MainWindow::PageUrl(const Entry& entry)
{
	if (entry.kind == Entry::ForgeApp) {
		ForgeApp* app = FindForge(entry.address);
		if (app != nullptr) {
			// the release page when it's a web page (a remembered one may predate the
			// check in ReadRelease), else the project's
			const std::string& page = app->release.page;
			bool web = page.compare(0, 8, "https://") == 0 || page.compare(0, 7, "http://") == 0;
			return web ? page : app->source.WebUrl();
		}
	}
#ifndef APP_VOS
	if (entry.hdsKnown)
		return "https://depot.haiku-os.org/#!/pkg/" + entry.name;
#endif
	// HaikuDepotServer has no page for it (Spritz Depot's, a third party's): its own
	if (const SpritzApp* app = fSpritz.Find(entry.name))
		if (!app->homepage.empty() || !app->project.empty())
			return !app->homepage.empty() ? app->homepage : app->project;
	for (const std::string& url : entry.urls)
		if (url.compare(0, 8, "https://") == 0 || url.compare(0, 7, "http://") == 0)
			return url;
	return "";
}


void
MainWindow::OpenPage(const Entry& entry)
{
	std::string url = PageUrl(entry);
	if (!url.empty())
		OpenUrl(url);
}


void
MainWindow::OpenApp(const Entry& entry)
{
	const AppInfo* app = App(entry);
	if (app == nullptr || app->app.name.empty())
		return;
	entry_ref ref;
	status_t status = get_ref_for_path(app->app.launch.Path(), &ref);
	if (status == B_OK)
		status = be_roster->Launch(&ref);
	if (status != B_OK && status != B_ALREADY_RUNNING) {
		BString text;
		text.SetToFormat("Could not open %s: %s", app->app.name.c_str(), strerror(status));
		(new BAlert("Open", text.String(), "OK", nullptr, nullptr, B_WIDTH_AS_USUAL,
			B_WARNING_ALERT))->Go();
	}
}


void
MainWindow::AskRestart()
{
	BAlert* alert = new BAlert("Restart", "The system was updated. Restart the computer "
		"to finish the update.", "Later", "Restart", nullptr, B_WIDTH_AS_USUAL,
		B_INFO_ALERT);
	alert->SetShortcut(0, B_ESCAPE);
	// it can appear while the user types: Return mustn't restart the computer
	alert->SetDefaultButton(alert->ButtonAt(0));
	if (alert->Go() == 1) {
		// asks the running apps to quit first, as the Deskbar's Restart does
		std::thread([] { std::string output; ::Run({ "shutdown", "-r" }, output); }).detach();
	}
}


void
MainWindow::CheckSystemUpdate()
{
#ifndef APP_VOS
	// one at a time, and not while packages are being changed: each holds pkgman's lock
	// (and refreshes the repositories), so installs would wait behind them
	bool busy = std::any_of(fActions.begin(), fActions.end(),
		[](const auto& action) { return action.second.busy; });
	if (fSystemChecking || busy) {
		fSystemCheckAgain = true;
		return;
	}
	fSystemCheckAgain = false;
	fSystemAsking.clear();
	for (const Entry& entry : fCatalog) {
		// held ones too: asked again, they may be updatable now
		if ((entry.held || entry.UpdateAvailable()) && PlanCovers(entry))
			fSystemAsking.insert({ entry.name, entry.available });
	}
	BMessage run;
	run.AddString("argv", "update");
	run.AddBool("check", true);
	run.AddInt32("checkId", ++fSystemCheck);
	fSystemChecking = true;
	std::thread(PlanThread, BMessenger(this), run).detach();
#endif
}


void
MainWindow::MaybeNotify()
{
	// which packages are apps comes from HaikuDepotServer: guessed from the names
	// until then, which counts libraries and tools too
	if (fNotified || !fPackagesLoaded || !fHdsReceived || fLaunchChecks > 0 || fRefreshing
		|| fMergePending || fSystemChecking || fSystemCheckAgain) {
		return;
	}
	fNotified = true;
	int updates = 0;
	bool system = false;
	for (const Entry& entry : fCatalog) {
		updates += AppUpdate(entry);
		system |= SystemUpdate(entry);
	}
	if (updates == 0 && !system)
		return;
	BNotification notification(B_INFORMATION_NOTIFICATION);
	notification.SetGroup("Power Depot");
	notification.SetTitle("Updates available");
	BString content;
	if (updates == 0)
		content = "A system update is available.";
	else if (updates == 1)
		content = system ? "1 app and the system can be updated." : "1 app can be updated.";
	else {
		content.SetToFormat(system ? "%d apps and the system can be updated."
			: "%d apps can be updated.", updates);
	}
	notification.SetContent(content);
	notification.Send();
}


// ── Messages ──

void
MainWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case MSG_ADD_WINDOW:
			// a messenger, since the Add window closes itself
			if (fAddWindow.SendMessage(MSG_ADD_WINDOW) != B_OK) {
				BWindow* window = NewAddWindow(this);
				fAddWindow = BMessenger(window);
				window->Show();
			}
			break;

		case MSG_SHOW_LOG:
			if (fLogWindow.SendMessage(MSG_SHOW_LOG) != B_OK) {
				BWindow* window = NewLogWindow(this, fLog);
				fLogWindow = BMessenger(window);
				window->Show();
			}
			break;

		case MSG_LOG:
		{
			// shortcut: the last 256 KB only, enough for a few installs
			fLog += message->GetString("text", "");
			if (fLog.size() > 256 * 1024) {
				size_t cut = fLog.find('\n', fLog.size() - 256 * 1024);
				if (cut == std::string::npos) {
					// one long line: not inside a UTF-8 character
					cut = fLog.size() - 256 * 1024;
					while (cut < fLog.size() && (fLog[cut] & 0xC0) == 0x80)
						cut++;
				} else
					cut++;
				fLog.erase(0, cut);
			}
			fLogWindow.SendMessage(message);
			break;
		}

		case MSG_FIND_WINDOW:
			if (fFindWindow.SendMessage(MSG_FIND_WINDOW) != B_OK) {
				BWindow* window = NewFindWindow(this);
				fFindWindow = BMessenger(window);
				window->Show();
			}
			break;

		case MSG_ADD:
		{
			const char* address = message->GetString("address", "");
			// added by hand again: no longer one the user removed
			std::string key = AddressKey(address);
			fRemoved.erase(std::remove(fRemoved.begin(), fRemoved.end(), key), fRemoved.end());
			AddForgeApp(address, true, message->GetBool("install", false));
			break;
		}

		case MSG_REMOVE:
		{
			const Entry* entry = Selected();
			if (entry == nullptr || entry->kind != Entry::ForgeApp || Busy(*entry))
				break;
			// one of the author's apps: don't add it back at the next launch
			std::string key = AddressKey(entry->address);
			if (IsDefaultApp(key)
				&& std::find(fRemoved.begin(), fRemoved.end(), key) == fRemoved.end())
				fRemoved.push_back(key);
			std::string address = entry->address;
			fForge.erase(std::remove_if(fForge.begin(), fForge.end(),
				[&](const ForgeApp& app) { return app.address == address; }), fForge.end());
			SaveSettings();
			Merge();
			break;
		}

		case MSG_INSTALL:
			if (const Entry* entry = Selected())
				Install(*entry);
			break;

		case MSG_UNINSTALL:
			if (const Entry* entry = Selected())
				Uninstall(*entry);
			break;

		case MSG_PLAN:
		{
			if (message->GetBool("check")) {
				if (message->GetInt32("checkId", 0) != fSystemCheck)
					break;		// a newer check is running
				fSystemChecking = false;
				fSystemPlan.clear();
				fSystemAsked = fSystemAsking;
				// pkgman failed (no plan): nothing is held back and updates are offered
				// as before; the header says why if one is then tried and fails
				const char* error = message->GetString("error", nullptr);
				fSystemPlanRead = error == nullptr;
				fSystemCheckError = error != nullptr
					? std::string("pkgman couldn't plan the updates: ") + error : "";
				for (const PkgmanChange& change : PlanChanges(*message)) {
					if (change.kind != PkgmanChange::Uninstall)
						fSystemPlan.insert(change.package);
				}
				Merge();
				if (fSystemCheckAgain)
					CheckSystemUpdate();
				MaybeNotify();
				break;
			}
			bool system = message->GetBool("system");
			if (const char* error = message->GetString("error", nullptr)) {
				if (system)		// its rows are often hidden (Show ▸ Apps): the header says it
					fSystemNote = std::string("The system update failed: ") + error;
				EndPlan(*message, error);
				break;
			}
			std::vector<PkgmanChange> changes = PlanChanges(*message);
			if (changes.empty()) {
				if (system)
					fSystemNote = "pkgman found nothing to update";
				EndPlan(*message, nullptr);		// "Nothing to do."
				break;
			}
			std::vector<std::string> names;
			const char* name;
			for (int32 i = 0; message->FindString("name", i, &name) == B_OK; i++)
				names.push_back(name);
			if (!message->GetBool("system") && !message->GetBool("confirm")
				&& !PlanNeedsConfirmation(message->GetString("verb", ""), changes, names)) {
				ApplyPlan(*message);
				break;
			}
			for (const std::string& key : PlanKeys(*message)) {
				fActions[key].text = "Waiting for you" B_UTF8_ELLIPSIS;
				SyncEntryRow(key);
			}
			UpdateHeader();
			UpdateDetail();
			NewPlanWindow(this, *message)->Show();
			break;
		}

		case MSG_PLAN_CONFIRMED:
			ApplyPlan(*message);
			break;

		case MSG_PLAN_CANCELED:
			EndPlan(*message, nullptr);
			break;

		case MSG_UPDATE_ALL:
			UpdateAll();
			break;

		case MSG_REFRESH:
			if (fRefreshing)
				break;
			fRefreshing = true;
			fLatestAsked.clear();	// asked again, answered from the cache for hours
			for (ForgeApp& app : fForge)
				Check(app);
			std::thread(PackagesThread, BMessenger(this), true, true).detach();
#ifndef APP_VOS
			std::thread(SpritzThread, BMessenger(this)).detach();
#endif
			Merge();
			break;

		case MSG_INVOKE:
			// a double click: the app if it can be opened, else its page
			if (const Entry* entry = Selected()) {
				const AppInfo* app = App(*entry);
				if (app != nullptr && !app->app.name.empty())
					OpenApp(*entry);
				else
					OpenPage(*entry);
			}
			break;

		case MSG_OPEN_APP:
			if (const Entry* entry = Selected())
				OpenApp(*entry);
			break;

		case MSG_OPEN_PAGE:
			if (const Entry* entry = Selected())
				OpenPage(*entry);
			break;

		case MSG_SELECTED:
			UpdateDetail();
			break;

		case MSG_SEARCH_CHANGED:
			RebuildRows();
			UpdateSearchSort();
			UpdateHeader();
			UpdateDetail();
			break;

		case MSG_SHOW:
			fShow = (::Show)message->GetInt32("show", (int32)::Show::Apps);
			RebuildRows();
			UpdateHeader();
			UpdateDetail();
			break;

		case MSG_CATEGORY:
			fCategory = message->GetString("code", "");
			RebuildRows();
			UpdateHeader();
			UpdateDetail();
			break;

		case MSG_READ_APPS:
		{
			std::vector<std::pair<std::string, Installed>> packages;
			for (const std::string& name : fAppQueue) {
				auto installed = fInstalled.find(name);
				if (installed != fInstalled.end())
					packages.push_back(*installed);
			}
			fAppQueue.clear();
			if (!packages.empty()) {
				std::thread(PackageAppsThread, BMessenger(this), packages,
					roundf(64 * Unit()), roundf(16 * Unit())).detach();
			}
			break;
		}

		case MSG_PACKAGE_APP:
		{
			PackageApp* app = nullptr;
			if (message->FindPointer("app", (void**)&app) != B_OK || app == nullptr)
				break;
			std::string name = message->GetString("name", "");
			AppInfo& info = fApps[name];
			PackageApp old = info.app;
			info.app = *app;
			info.version = message->GetString("version", "");
			if (info.requested == info.version)
				info.requested.clear();
			delete app;
			// the rows and the detail view let go of the old icons before they go
			for (const Entry& entry : fCatalog) {
				if (entry.name != name)
					continue;
				auto row = fRows.find(Key(entry));
				if (row != fRows.end() && SyncRow(row->second, entry))
					fList->UpdateRow(row->second);
			}
			const Entry* selected = Selected();
			if (selected != nullptr && selected->name == name)
				UpdateDetail();
			delete old.icon;
			delete old.smallIcon;
			break;
		}

		case MSG_PACKAGES:
		{
			PackageData* data = nullptr;
			if (message->FindPointer("data", (void**)&data) != B_OK || data == nullptr)
				break;
			// the old lists are freed in another thread, under PackageReadLock (Packages.h)
			auto* old = new std::vector<PackageRecord>(std::move(fRepository));
			std::thread([old] {
				std::lock_guard<std::mutex> heavy(PackageReadLock());
				delete old;
			}).detach();
			fRepository = std::move(data->repository);
			SwapInstalled(*data);
			fPackagesError = data->error;
			if (message->GetBool("refreshed"))
				fRefreshing = false;
			bool uncached = !data->uncached.empty();
			delete data;
			fPackagesLoaded = true;
			if (uncached && !fRefreshedForCache && !fRefreshing) {
				// a repository never refreshed (a fresh install): its packages are
				// missing until "pkgman refresh", so that runs once, now
				fRefreshedForCache = true;
				fRefreshing = true;
				std::thread(PackagesThread, BMessenger(this), true, true).detach();
			}
			Merge();
			CheckSystemUpdate();	// asks about the versions this merge shows
			MaybeNotify();
			break;
		}

		case MSG_RELOADED:
		{
			PackageData* data = nullptr;
			if (message->FindPointer("data", (void**)&data) != B_OK || data == nullptr)
				break;
			int32 generation = message->GetInt32("generation", 0);
			if (generation < fShownGeneration) {
				// an older reload that arrived late: a newer one is shown already
				std::thread([data] {
					std::lock_guard<std::mutex> heavy(PackageReadLock());
					delete data;
				}).detach();
				break;
			}
			fShownGeneration = generation;
			SwapInstalled(*data);
			delete data;	// empty now: its lists were moved out
			// the actions this reload (or an earlier one) was started for are done
			for (auto it = fFinishing.begin(); it != fFinishing.end();) {
				if (it->second <= generation) {
					fActions.erase(it->first);
					it = fFinishing.erase(it);
				} else
					++it;
			}
			Merge();
			CheckSystemUpdate();
			MaybeAskRestart();
			break;
		}

		case MSG_ENTRY_ICON:
		{
			std::string key = message->GetString("key", "");
			HdsIcon icon;
			const void* data;
			ssize_t size;
			if (message->FindData("hvif", B_RAW_TYPE, &data, &size) == B_OK)
				icon.hvif.assign((const char*)data, size);
			else if (message->FindData("png", B_RAW_TYPE, &data, &size) == B_OK)
				icon.png16 = icon.png32 = icon.png64 = std::string((const char*)data, size);
			if (key.empty() || (icon.hvif.empty() && icon.png64.empty()))
				break;
			// a row or the detail view may draw the old bitmaps until UpdateEntry()
			std::string cacheKey = "\x01" + key;
			BBitmap* oldSmall = fSmallIcons[cacheKey];
			BBitmap* oldLarge = fLargeIcons[cacheKey];
			fSmallIcons.erase(cacheKey);
			fLargeIcons.erase(cacheKey);
			fEntryIcons[key] = icon;
			UpdateEntry(key);
			delete oldSmall;
			delete oldLarge;
			break;
		}

		case MSG_HDS:
		{
			HdsData* data = nullptr;
			if (message->FindPointer("data", (void**)&data) != B_OK || data == nullptr)
				break;
			// the old data is freed in another thread, under PackageReadLock (Packages.h)
			auto* oldHds = new std::map<std::string, HdsPackage>(std::move(fHds));
			fHds = std::move(data->packages);
			if (!data->categories.empty())
				fCategories = std::move(data->categories);
			// keep the icons made from the same data: a sync usually changes few,
			// and making them again takes long on the window thread
			std::vector<BBitmap*> stale;
			for (auto* cache : { &fSmallIcons, &fLargeIcons }) {
				for (auto it = cache->begin(); it != cache->end();) {
					if (!it->first.empty() && it->first[0] == '\x01') {
						++it;	// an entry's own icon (MSG_ENTRY_ICON), not HDS's
						continue;
					}
					auto before = fHdsIcons.find(it->first);
					auto after = data->icons.find(it->first);
					if (before != fHdsIcons.end() && after != data->icons.end()
						&& SameIcon(before->second, after->second)) {
						++it;
						continue;
					}
					stale.push_back(it->second);
					it = cache->erase(it);
				}
			}
			auto* oldIcons = new std::map<std::string, HdsIcon>(std::move(fHdsIcons));
			fHdsIcons = std::move(data->icons);
			std::thread([oldHds, oldIcons] {
				std::lock_guard<std::mutex> heavy(PackageReadLock());
				delete oldHds;
				delete oldIcons;
			}).detach();
			fHdsError = data->error;
			fHdsLoading = data->more;
			fHdsReceived = true;
			delete data;
			UpdateCategoryMenu();
			Merge();
			// the rows pointed at the stale icons until Merge() synced them
			for (BBitmap* icon : stale)
				delete icon;
			MaybeNotify();
			break;
		}

		case MSG_SPRITZ:
			if (fSpritz.Receive(message))
				MergeSoon();
			break;

		case MSG_MERGE:
			fMergePending = false;
			Merge();
			MaybeNotify();
			break;

		case MSG_REFRESHED:
		{
			// fRefreshing stays until the list read after it arrives (MSG_PACKAGES)
			const char* error = message->GetString("error", nullptr);
			if (error == nullptr) {
				fSystemNote.clear();	// what was found then is out of date
				if (FILE* stamp = fopen(RefreshedStamp().c_str(), "w"))
					fclose(stamp);
			}
			// its own field: the package list read after it doesn't clear it
			fRefreshError = error != nullptr
				? std::string("Refreshing failed: ") + error : "";
			UpdateHeader();
			break;
		}

		case MSG_CHECKED:
		{
			ForgeApp* app = FindForge(message->GetString("address", ""));
			if (app != nullptr) {
				app->checking = false;
				app->error = message->GetString("error", "");
				// a failed check keeps the release seen before, for its name and
				// version, but nothing is installed from it (CanInstall)
				if (app->error.empty()) {
					app->release = ReleaseFrom(*message);
					// its icon from the release's package, its screenshots
					std::thread(ForgeMediaThread, BMessenger(this), app->address,
						app->source, app->release, true).detach();
				}
				std::string address = app->address;
				bool install = app->installAfterCheck;
				app->installAfterCheck = false;
				if (!install)
					MergeSoon();
				else {
					Merge();	// Install() needs its entry now
					if (const Entry* entry = Find(address))
						Install(*entry);
				}
			}
			if (fLaunchChecks > 0)
				fLaunchChecks--;
			MaybeNotify();
			break;
		}

		case MSG_FORGE_MEDIA:
			MergeSoon();	// ForgeEntries() has the new screenshots
			break;

		case MSG_SPRITZ_LATEST:
		{
			std::string package = message->GetString("package", "");
			std::string tag = message->GetString("tag", "");
			auto known = fLatestTags.find(package);
			if (tag.empty() || (known != fLatestTags.end() && known->second == tag))
				break;
			fLatestTags[package] = tag;
			MergeSoon();
			break;
		}

		case MSG_SPRITZ_FALLBACK:
		{
			std::string key = message->GetString("key", "");
			fNotices[key] = message->GetString("notice", "");
			auto action = fActions.find(key);
			if (action != fActions.end() && action->second.busy)
				action->second.text = "Preparing" B_UTF8_ELLIPSIS;
			UpdateEntry(key);
			break;
		}

		case MSG_PROGRESS:
		{
			std::string key = message->GetString("key", "");
			auto action = fActions.find(key);
			if (action == fActions.end() || !action->second.busy)
				break;
			action->second.bytes = message->GetInt64("bytes", -1);
			if (message->HasInt64("total"))
				action->second.total = message->GetInt64("total", 0);
			if (action->second.bytes < 0) {
				const Entry* entry = Find(key);
				action->second.text = entry != nullptr && !entry->installed.empty()
					? "Updating" B_UTF8_ELLIPSIS : "Installing" B_UTF8_ELLIPSIS;
			}
			UpdateEntry(key);
			break;
		}

		case MSG_INSTALLED:
		case MSG_PKGMAN_DONE:
		{
			const char* error = message->GetString("error", "");
			std::vector<std::string> keys = PlanKeys(*message);
#ifndef APP_VOS
			// the kernel and the servers in it run the old version until a restart,
			// asked for once the other updates are done (Finish)
			for (const std::string& key : keys) {
				if (fRestartKeys.erase(key) > 0 && *error == '\0')
					fRestartPending = true;
			}
#endif
			bool system = false;
			for (const std::string& key : keys)
				system |= fSystemKeys.erase(key) > 0;
			if (system && *error != '\0')
				fSystemNote = std::string("The system update failed: ") + error;
			Finish(keys, error);
			break;
		}

		default:
			BWindow::MessageReceived(message);
	}
}
