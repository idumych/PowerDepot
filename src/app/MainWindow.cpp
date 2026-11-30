#include "MainWindow.h"

#include <Alert.h>
#include <AppFileInfo.h>
#include <Application.h>
#include <Bitmap.h>
#include <Button.h>
#include <CheckBox.h>
#include <Clipboard.h>
#include <ColumnListView.h>
#include <ColumnTypes.h>
#include <ControlLook.h>
#include <Directory.h>
#include <File.h>
#include <FindDirectory.h>
#include <LayoutBuilder.h>
#include <MenuBar.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <MimeType.h>
#include <Notification.h>
#include <Path.h>
#include <Roster.h>
#include <Screen.h>
#include <StringView.h>
#include <TextControl.h>
#include <package/PackageInfo.h>
#include <package/PackageInfoSet.h>
#include <package/PackageRoster.h>
#include <package/hpkg/NoErrorOutput.h>
#include <package/hpkg/PackageContentHandler.h>
#include <package/hpkg/PackageEntry.h>
#include <package/hpkg/PackageEntryAttribute.h>
#include <package/hpkg/PackageReader.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "Defaults.h"
#include "Run.h"
#include "Search.h"
#include "Source.h"

using namespace BPackageKit;

enum {
	MSG_ADD_WINDOW = 'addw',
	MSG_ADD = 'add ',
	MSG_REMOVE = 'remv',
	MSG_INSTALL = 'inst',
	MSG_UPDATE_ALL = 'upal',
	MSG_CHECK = 'chck',
	MSG_OPEN_PAGE = 'open',
	MSG_OPEN_APP = 'opap',
	MSG_SELECTED = 'slct',
	MSG_CHECKED = 'chkd',
	MSG_INSTALLED = 'insd',
	MSG_PROGRESS = 'prog',
	MSG_INVOKE = 'invk',
	MSG_ADDRESS_CHANGED = 'adch',
	MSG_LOOKUP = 'look',
	MSG_FIND_WINDOW = 'find',
	MSG_SEARCH = 'srch',
	MSG_SEARCHED = 'srcd',
	MSG_RESULT_SELECTED = 'rsel',
};


static BPath
SettingsPath()
{
	BPath path;
	find_directory(B_USER_SETTINGS_DIRECTORY, &path);
	path.Append("PowerUp");
	return path;
}


struct Installed {
	BPackageVersion version;
	BPath file;		// the .hpkg
	BPath root;		// where its contents are mounted
};


// Installed package name -> version and file, from the package kit.
static std::map<std::string, Installed>
InstalledPackages()
{
	std::map<std::string, Installed> installed;
	BPackageRoster roster;
	struct { BPackageInstallationLocation location; directory_which packages, root; }
		locations[] = {
			{ B_PACKAGE_INSTALLATION_LOCATION_SYSTEM, B_SYSTEM_PACKAGES_DIRECTORY,
				B_SYSTEM_DIRECTORY },
			{ B_PACKAGE_INSTALLATION_LOCATION_HOME, B_USER_PACKAGES_DIRECTORY,
				B_USER_CONFIG_DIRECTORY } };
	for (const auto& l : locations) {
		BPackageInfoSet packages;
		if (roster.GetActivePackages(l.location, packages) != B_OK)
			continue;
		BPath dir, root;
		find_directory(l.packages, &dir);
		find_directory(l.root, &root);
		BPackageInfoSet::Iterator it = packages.GetIterator();
		while (const BPackageInfo* info = it.Next()) {
			Installed& entry = installed[info->Name().String()];
			entry.version = info->Version();
			entry.file.SetTo(dir.Path(), info->FileName().String());
			entry.root = root;
		}
	}
	return installed;
}


static std::string
EntryPath(const BPackageKit::BHPKG::BPackageEntry* entry)
{
	std::string path = entry->Name();
	for (const BPackageKit::BHPKG::BPackageEntry* p = entry->Parent(); p != nullptr;
			p = p->Parent())
		path = std::string(p->Name()) + "/" + path;
	return path;
}


// Finds a package's app: the first file with an icon or an app signature (the
// icon may be in its resources only), preferring apps/; and its first Deskbar
// menu link, which HaikuDepot's Open button launches too.
class PackageScanner : public BPackageKit::BHPKG::BPackageContentHandler {
public:
	std::string fPath;
	std::string fLink;		// e.g. data/deskbar/menu/Applications/PowerUp
	std::string fLinkTarget;	// what the link points to, often relative

	status_t HandleEntry(BPackageKit::BHPKG::BPackageEntry* entry) override
	{
		if (fLink.empty() && entry->SymlinkPath() != nullptr) {
			std::string path = EntryPath(entry);
			if (path.compare(0, 18, "data/deskbar/menu/") == 0) {
				fLink = path;
				fLinkTarget = entry->SymlinkPath();
			}
		}
		return B_OK;
	}
	status_t HandleEntryDone(BPackageKit::BHPKG::BPackageEntry*) override { return B_OK; }
	status_t HandlePackageAttribute(
		const BPackageKit::BHPKG::BPackageInfoAttributeValue&) override { return B_OK; }
	void HandleErrorOccurred() override {}

	status_t HandleEntryAttribute(BPackageKit::BHPKG::BPackageEntry* entry,
		BPackageKit::BHPKG::BPackageEntryAttribute* attribute) override
	{
		if (!S_ISREG(entry->Mode()) || (strcmp(attribute->Name(), "BEOS:ICON") != 0
				&& strcmp(attribute->Name(), "BEOS:APP_SIG") != 0))
			return B_OK;
		std::string path = EntryPath(entry);
		bool app = path.compare(0, 5, "apps/") == 0;
		if (fPath.empty() || (app && fPath.compare(0, 5, "apps/") != 0))
			fPath = path;
		return B_OK;
	}
};


struct PackageApp {
	BBitmap* icon = nullptr;
	BBitmap* smallIcon = nullptr;
	std::string name;	// the Deskbar entry's name, "" without one
	BPath launch;		// what that entry opens
};


// An installed package's app: its icon and Deskbar entry, each if found.
static PackageApp
ReadPackageApp(const Installed& package, float size, float smallSize)
{
	PackageApp app;
	BPackageKit::BHPKG::BNoErrorOutput quiet;
	BPackageKit::BHPKG::BPackageReader reader(&quiet);
	PackageScanner scanner;
	if (reader.Init(package.file.Path()) != B_OK || reader.ParseContent(&scanner) != B_OK)
		return app;

	if (!scanner.fLink.empty()) {
		app.name = scanner.fLink.substr(scanner.fLink.rfind('/') + 1);
		if (scanner.fLinkTarget[0] == '/')
			app.launch.SetTo(scanner.fLinkTarget.c_str());
		else {
			BPath link(package.root.Path(), scanner.fLink.c_str()), dir;
			link.GetParent(&dir);
			app.launch.SetTo(dir.Path(), scanner.fLinkTarget.c_str(), true);
		}
	}

	if (!scanner.fPath.empty()) {
		BPath path(package.root.Path(), scanner.fPath.c_str());
		BFile file(path.Path(), B_READ_ONLY);
		BAppFileInfo info(&file);
		auto read = [&](float edge) {
			BBitmap* icon = new BBitmap(BRect(0, 0, edge - 1, edge - 1), B_RGBA32);
			if (info.InitCheck() != B_OK || info.GetIcon(icon, (icon_size)edge) != B_OK) {
				delete icon;
				icon = nullptr;
			}
			return icon;
		};
		app.icon = read(size);
		app.smallIcon = read(smallSize);
	}
	return app;
}


static std::string
Megabytes(long long bytes)
{
	char text[32];
	if (bytes < 1000 * 1000)
		snprintf(text, sizeof(text), "%lld KB", (bytes + 999) / 1000);
	else
		snprintf(text, sizeof(text), "%.1f MB", bytes / 1e6);
	return text;
}


static std::string
ForgeName(const Source& source)
{
	if (source.kind == Source::GitHub) return "GitHub";
	if (source.kind == Source::GitLab) return "GitLab";
	return source.base.find("codeberg.org") != std::string::npos ? "Codeberg" : "Forgejo";
}


// color, darkened or lightened until it stands out from background: Haiku's own
// green and red are too light to read on a light list, a theme's may already be dark
static rgb_color
Readable(rgb_color color, rgb_color background)
{
	bool light = background.Brightness() > 127;
	for (int i = 0; i < 8 && abs(color.Brightness() - background.Brightness()) < 110; i++)
		color = tint_color(color, light ? B_DARKEN_1_TINT : B_LIGHTEN_1_TINT);
	return color;
}


// ── One tracked app ──

class AppItem {
public:
	enum Action { NoAction, InstallAction, UpdateAction, OpenPageAction, OpenAppAction };
	// in the order the Status column sorts them: updates first
	enum Status { UpdateStatus, ErrorStatus, BusyStatus, NotInstalledStatus,
		UpToDateStatus, NewerStatus, UncheckedStatus };

	AppItem(const Source& source, const std::string& address)
		: fSource(source), fAddress(address) {}
	~AppItem() { delete fIcon; delete fSmallIcon; }

	Source fSource;
	std::string fAddress;
	Release fRelease;			// empty tag until a check succeeds
	std::string fError;
	std::string fInstalled;		// installed version, "" if not installed
	bool fBusy = false;
	bool fInstalling = false;	// busy installing, not checking
	const char* fBusyText = "";
	long long fBytes = -1;		// downloaded so far, -1 when not downloading
	bool fInstallAfterCheck = false;
	int fOrder = 0;				// installed vs latest: <0 update available
	BBitmap* fIcon = nullptr;	// the installed app's icon, for the preview
	BBitmap* fSmallIcon = nullptr;	// and for the list
	std::string fAppName;		// its Deskbar entry, "" without one
	BPath fLaunch;				// what Open opens
	std::string fIconVersion;	// fInstalled when the icons and fLaunch were read

	std::string Name() const
	{
		return fRelease.package.empty() ? fSource.Name() : fRelease.package;
	}

	bool CanInstall() const
	{
		return !fBusy && !fRelease.tag.empty() && (fInstalled.empty() || fOrder < 0);
	}

	bool CanOpen() const
	{
		return !fBusy && !fInstalled.empty() && !fAppName.empty();
	}

	Status StatusKind() const
	{
		if (fBusy) return BusyStatus;
		if (!fError.empty()) return ErrorStatus;
		if (fRelease.tag.empty()) return UncheckedStatus;
		if (fInstalled.empty()) return NotInstalledStatus;
		if (fOrder < 0) return UpdateStatus;
		return fOrder > 0 ? NewerStatus : UpToDateStatus;
	}

	std::string StatusText() const
	{
		switch (StatusKind()) {
			case BusyStatus:
				if (fBytes < 0)
					return fBusyText;
				return "Downloading " + Megabytes(fBytes)
					+ (fRelease.size > 0 ? " of " + Megabytes(fRelease.size) : "");
			case ErrorStatus: return fError;
			case UncheckedStatus: return "";
			case NotInstalledStatus: return "Not installed";
			case UpdateStatus: return "Update available";
			case NewerStatus: return "Newer than the latest release";
			default: return "Up to date";
		}
	}

	// 0…1 while downloading, else -1
	float Progress() const
	{
		if (!fBusy || fBytes < 0 || fRelease.size <= 0)
			return -1;
		return std::min(1.0, (double)fBytes / fRelease.size);
	}

	void SetInstalled(const std::map<std::string, Installed>& installed)
	{
		fInstalled.clear();
		fOrder = 0;
		auto found = installed.find(Name());
		if (found != installed.end()) {
			fInstalled = found->second.version.ToString().String();
			if (!fRelease.version.empty())
				fOrder = found->second.version.Compare(
					BPackageVersion(fRelease.version.c_str()));
		}
		if (fInstalled != fIconVersion) {
			// read the package again only when the installed version changes
			delete fIcon;
			delete fSmallIcon;
			PackageApp app;
			if (!fInstalled.empty()) {
				float unit = be_plain_font->Size() / 12;
				app = ReadPackageApp(found->second, roundf(42 * unit), roundf(16 * unit));
			}
			fIcon = app.icon;
			fSmallIcon = app.smallIcon;
			fAppName = app.name;
			fLaunch = app.launch;
			fIconVersion = fInstalled;
		}
	}

	std::string Forge() const { return ForgeName(fSource); }

	static float RowHeight(const BFont* font)
	{
		font_height plain, bold;
		font->GetHeight(&plain);
		be_bold_font->GetHeight(&bold);
		float text = bold.ascent + bold.descent + plain.ascent + plain.descent + 6;
		return ceilf(std::max(text, 42 * font->Size() / 12) + 22);
	}

	// The release preview in the Add and Find windows: icon, name, version, state.
	void DrawCard(BView* owner, BRect frame)
	{
		rgb_color background = ui_color(B_LIST_BACKGROUND_COLOR);
		rgb_color text = ui_color(B_LIST_ITEM_TEXT_COLOR);
		rgb_color dim = tint_color(text, B_LIGHTEN_1_TINT);
		rgb_color good = Readable(ui_color(B_SUCCESS_COLOR), background);
		rgb_color bad = Readable(ui_color(B_FAILURE_COLOR), background);
		owner->SetLowColor(background);
		owner->FillRect(frame, B_SOLID_LOW);

		BFont font;
		owner->GetFont(&font);
		float unit = font.Size() / 12;
		font_height plain, bold;
		font.GetHeight(&plain);
		be_bold_font->GetHeight(&bold);
		float mid = frame.top + frame.Height() / 2;
		float y1 = floorf(mid - 3 - bold.descent);
		float y2 = ceilf(mid + 3 + plain.ascent);

		// Letter tile
		static const rgb_color tints[] = { {194, 96, 58, 255}, {74, 111, 176, 255},
			{138, 79, 168, 255}, {46, 138, 72, 255}, {184, 134, 43, 255}, {90, 98, 110, 255} };
		std::string name = Name();
		size_t hash = std::hash<std::string>()(name);
		float tile = roundf(42 * unit);
		BRect box(frame.left + 12, floorf(mid - tile / 2), frame.left + 12 + tile - 1,
			floorf(mid - tile / 2) + tile - 1);
		if (fIcon != nullptr) {
			owner->SetDrawingMode(B_OP_ALPHA);
			owner->DrawBitmap(fIcon, fIcon->Bounds(), box);
			owner->SetDrawingMode(B_OP_COPY);
		} else {
			owner->SetHighColor(tints[hash % 6]);
			owner->FillRoundRect(box, 9 * unit, 9 * unit);
			owner->SetHighColor(tint_color(tints[hash % 6], B_DARKEN_2_TINT));
			owner->StrokeRoundRect(box, 9 * unit, 9 * unit);
			BFont tileFont(be_bold_font);
			tileFont.SetSize(18 * unit);
			font_height tileHeight;
			tileFont.GetHeight(&tileHeight);
			std::string letter(1, toupper((unsigned char)name[0]));
			owner->SetFont(&tileFont);
			owner->SetHighColor(255, 255, 255);
			owner->DrawString(letter.c_str(), BPoint(
				box.left + (tile - tileFont.StringWidth(letter.c_str())) / 2,
				mid + (tileHeight.ascent - tileHeight.descent) / 2));
		}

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
		std::string forge = Forge();
		font_height smallHeight;
		small.GetHeight(&smallHeight);
		BRect chip(x, y2 - smallHeight.ascent - 2, x + small.StringWidth(forge.c_str()) + 12,
			y2 + smallHeight.descent + 1);
		owner->SetHighColor(tint_color(background, B_DARKEN_1_TINT));
		owner->FillRoundRect(chip, chip.Height() / 2, chip.Height() / 2);
		owner->SetHighColor(dim);
		owner->DrawString(forge.c_str(), BPoint(chip.left + 6, y2));
		clipped = fSource.path.c_str();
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
		const std::string& latest = fRelease.version;
		if (fBusy && fBytes >= 0) {
			std::string s = "Downloading " + latest + " · " + Megabytes(fBytes);
			if (fRelease.size > 0)
				s += " of " + Megabytes(fRelease.size);
			line(&font, text, s, y1);
			if (fRelease.size > 0) {
				BRect bar(x2, y2 - plain.ascent + 1, x2 + std::min(width, 220 * unit), y2);
				be_control_look->DrawStatusBar(owner, bar, bar,
					ui_color(B_PANEL_BACKGROUND_COLOR), ui_color(B_STATUS_BAR_COLOR),
					bar.left + bar.Width() * std::min(1.0, (double)fBytes / fRelease.size));
			}
		} else if (fBusy) {
			line(&font, text, fBusyText, y1);
		} else if (!fError.empty()) {
			line(&font, bad, fError, y1);
			line(&small, dim, fInstalled.empty() ? fSource.WebUrl()
				: "Installed " + fInstalled, y2);
		} else if (fRelease.tag.empty()) {
			line(&font, text, fInstalled, y1);
		} else if (fInstalled.empty()) {
			line(&font, text, latest + (fRelease.size > 0
				? " · " + Megabytes(fRelease.size) : ""), y1);
			line(&small, dim, "Not installed", y2);
		} else if (fOrder < 0) {
			std::string from = fInstalled + "  →  ";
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
			line(&font, text, fInstalled, y1);
			line(&small, dim, fOrder > 0 ? "Newer than the latest release" : "Up to date", y2);
		}

		owner->SetFont(&font);
	}
};


// ── The list of apps, in columns ──

enum { kIconColumn, kNameColumn, kInstalledColumn, kLatestColumn, kStatusColumn,
	kForgeColumn, kProjectColumn };


static float
Em(float n)
{
	return ceilf(be_plain_font->StringWidth("m") * n);
}


// A column list whose last column ends at the list's right edge, so no empty heading
// shows after it, and so needs no horizontal scroll bar. (The empty strip on the
// left stays: BColumnListView keeps a fixed margin there for nested rows' triangles,
// whatever SetLatchWidth() says.)
class ColumnList : public BColumnListView {
public:
	ColumnList(const char* name)
		: BColumnListView(name, B_NAVIGABLE, B_FANCY_BORDER, false)
	{
		SetSelectionMode(B_SINGLE_SELECTION_LIST);
	}

	void FrameResized(float width, float height) override
	{
		BColumnListView::FrameResized(width, height);
		// as BColumnListView lays the titles out: the left margin, then each column
		// and a 1 pixel line
		BColumn* last = nullptr;
		float left = LatchWidth();
		for (int32 i = 0; i < CountColumns(); i++) {
			BColumn* column = ColumnAt(i);
			if (!column->IsVisible())
				continue;
			if (last != nullptr)
				left += last->Width() + 1;
			last = column;
		}
		if (last == nullptr)
			return;
		last->SetWidth(std::max(last->MinWidth(),
			floorf(ScrollView()->Bounds().Width() - left)));
		for (int32 i = 0; i < CountChildren(); i++)
			ChildAt(i)->Invalidate();
	}
};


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
		return BPackageVersion(x).Compare(BPackageVersion(y));
	}
};


class StatusField : public BStringField {
public:
	StatusField() : BStringField("") {}

	int fKind = AppItem::UncheckedStatus;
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
			float unit = be_plain_font->Size() / 12;
			BRect bar(rect.left + 6, rect.top + 3,
				rect.left + 6 + std::min(rect.Width() * 0.4f, 80 * unit), rect.bottom - 3);
			be_control_look->DrawStatusBar(parent, bar, bar,
				ui_color(B_PANEL_BACKGROUND_COLOR), ui_color(B_STATUS_BAR_COLOR),
				bar.left + bar.Width() * status->fProgress);
			rect.left = bar.right + 2;
		}
		rgb_color high = parent->HighColor();
		if (status->fKind == AppItem::UpdateStatus)
			parent->SetHighColor(Readable(ui_color(B_SUCCESS_COLOR), parent->LowColor()));
		else if (status->fKind == AppItem::ErrorStatus)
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


// Haiku's icon for programs, for apps whose package has no icon.
static BBitmap*
GenericIcon()
{
	static BBitmap* icon = nullptr;
	if (icon == nullptr) {
		float size = roundf(16 * be_plain_font->Size() / 12);
		icon = new BBitmap(BRect(0, 0, size - 1, size - 1), B_RGBA32);
		if (BMimeType("application/x-vnd.Be-elfexecutable").GetIcon(icon,
				(icon_size)size) != B_OK)
			memset(icon->Bits(), 0, icon->BitsLength());
	}
	return icon;
}


class AppRow : public BRow {
public:
	AppRow(AppItem* item)
		: BRow(std::max(roundf(16 * be_plain_font->Size() / 12) + 6,
			be_plain_font->Size() + 10)),
		  fItem(item)
	{
		SetField(new BBitmapField(nullptr), kIconColumn);
		SetField(new BStringField(""), kNameColumn);
		SetField(new BStringField(""), kInstalledColumn);
		SetField(new BStringField(""), kLatestColumn);
		SetField(new StatusField(), kStatusColumn);
		SetField(new BStringField(""), kForgeColumn);
		SetField(new BStringField(""), kProjectColumn);
		Sync();
	}

	~AppRow() override { delete fItem; }

	// Copies the app's state into the fields; BColumnListView::UpdateRow() after.
	void Sync()
	{
		static_cast<BBitmapField*>(GetField(kIconColumn))->SetBitmap(
			fItem->fSmallIcon != nullptr ? fItem->fSmallIcon : GenericIcon());
		static_cast<BStringField*>(GetField(kNameColumn))->SetString(fItem->Name().c_str());
		static_cast<BStringField*>(GetField(kInstalledColumn))->SetString(
			fItem->fInstalled.c_str());
		static_cast<BStringField*>(GetField(kLatestColumn))->SetString(
			fItem->fRelease.version.c_str());
		StatusField* status = static_cast<StatusField*>(GetField(kStatusColumn));
		status->SetString(fItem->StatusText().c_str());
		status->fKind = fItem->StatusKind();
		status->fProgress = fItem->Progress();
		static_cast<BStringField*>(GetField(kForgeColumn))->SetString(fItem->Forge().c_str());
		static_cast<BStringField*>(GetField(kProjectColumn))->SetString(
			fItem->fSource.path.c_str());
	}

	AppItem* fItem;
};


// The app's own icon, for the header.
class IconView : public BView {
public:
	IconView()
		: BView("icon", B_WILL_DRAW)
	{
		float size = roundf(48 * be_plain_font->Size() / 12);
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


// A preview of the release an address points to, drawn like a list row.
class PreviewView : public BView {
public:
	PreviewView()
		: BView("preview", B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE)
	{
		SetExplicitMinSize(BSize(B_SIZE_UNSET, AppItem::RowHeight(be_plain_font)));
	}

	~PreviewView() override { delete fItem; }

	void Set(AppItem* item, const char* message)
	{
		delete fItem;
		fItem = item;
		fMessage = message;
		Invalidate();
	}

	void Draw(BRect) override
	{
		BRect r = Bounds();
		SetLowUIColor(B_LIST_BACKGROUND_COLOR);
		FillRect(r, B_SOLID_LOW);
		if (fItem != nullptr)
			fItem->DrawCard(this, r);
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
	AppItem* fItem = nullptr;
	BString fMessage;
};


static void
ReadReleaseMessage(BMessage* message, Release& r)
{
	r.tag = message->GetString("tag", "");
	r.page = message->GetString("page", "");
	r.assetName = message->GetString("asset", "");
	r.assetUrl = message->GetString("url", "");
	r.size = message->GetInt64("size", 0);
	SplitPackageFile(r.assetName, r.package, r.version);
}


static void CheckThread(BMessenger target, std::string address, Source source);
static void SearchThread(BMessenger target, int32 generation, SearchRequest request);


// ── The "Add app" window ──

class AddWindow : public BWindow {
public:
	AddWindow(BWindow* target)
		: BWindow(BRect(0, 0, 480, 100), "Add app", B_TITLED_WINDOW,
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
					fPreview->Set(nullptr, "The latest release shows here.");
					break;
				}
				fPreview->Set(nullptr, "Looking up the latest release" B_UTF8_ELLIPSIS);
				std::thread(CheckThread, BMessenger(this), std::string(fAddress->Text()),
					source).detach();
				break;
			}

			case MSG_CHECKED:
			{
				Source source;
				std::string error;
				const char* address = message->GetString("address", "");
				if (strcmp(address, fAddress->Text()) != 0
					|| !ParseSource(address, source, error))
					break;	// an answer for an older address
				AppItem* item = new AppItem(source, address);
				item->fError = message->GetString("error", "");
				if (item->fError.empty())
					ReadReleaseMessage(message, item->fRelease);
				item->SetInstalled(InstalledPackages());
				fPreview->Set(item, "");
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
				fTarget->PostMessage(&add);
				Quit();
				break;
			}

			default:
				BWindow::MessageReceived(message);
		}
	}

private:
	BWindow* fTarget;
	BTextControl* fAddress;
	PreviewView* fPreview;
	BCheckBox* fInstallNow;
	BMessageRunner* fLookup = nullptr;
};


// ── The "Find apps" window ──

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
		: BWindow(BRect(0, 0, 560, 540), "Find apps", B_TITLED_WINDOW,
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
		float unit = be_plain_font->Size() / 12;
		fResults->SetExplicitMinSize(BSize(480 * unit, 260 * unit));
		fPreview = new PreviewView();
		fPreview->SetExplicitMaxSize(
			BSize(B_SIZE_UNLIMITED, AppItem::RowHeight(be_plain_font)));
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
					fPreview->Set(nullptr, "Select a project to see its latest release.");
					break;
				}
				if (item->fProject.source.WebUrl() == fPreviewAddress)
					break;	// the same project after the list was rebuilt
				fPreviewAddress = item->fProject.source.WebUrl();
				fPreview->Set(nullptr, "Looking up the latest release" B_UTF8_ELLIPSIS);
				std::thread(CheckThread, BMessenger(this), fPreviewAddress,
					item->fProject.source).detach();
				break;
			}

			case MSG_CHECKED:
			{
				ResultRow* selected = _Selected();
				const char* address = message->GetString("address", "");
				if (selected == nullptr || selected->fProject.source.WebUrl() != address)
					break;	// an answer for another project
				AppItem* item = new AppItem(selected->fProject.source, address);
				item->fError = message->GetString("error", "");
				if (item->fError.empty())
					ReadReleaseMessage(message, item->fRelease);
				item->SetInstalled(InstalledPackages());
				fPreview->Set(item, "");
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
				fTarget->PostMessage(&add);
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

	BWindow* fTarget;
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


// ── Work off the window thread ──

static std::mutex sInstallLock;		// one pkgman at a time

static std::string
Host(const std::string& url)
{
	size_t start = url.find("://");
	start = start == std::string::npos ? 0 : start + 3;
	return url.substr(start, url.find('/', start) - start);
}


/*!	GETs url with curl into body. Returns the HTTP status, or 0 with error set
	when curl couldn't run or reach the server. GitHub's limit for checks without
	a token (60 an hour) is told apart from other refusals.
*/
static int
Fetch(const std::string& url, const char* seconds, std::string& body, std::string& error)
{
	int status = Run({"curl", "-sSL", "--max-time", seconds, "-A", "PowerUp",
		"-H", "Accept: application/json", "-w", "\n%{http_code}", url}, body);
	if (status == -1) {
		error = "curl is missing (pkgman install curl).";
		return 0;
	}
	if (status != 0) {
		error = "Could not reach " + Host(url) + ".";
		return 0;
	}
	int code = TakeHttpCode(body);
	if ((code == 403 || code == 429) && Host(url) == "api.github.com")
		error = "GitHub's limit of 60 checks an hour is used up; try again later.";
	return code;
}


static void
CheckThread(BMessenger target, std::string address, Source source)
{
	BMessage reply(MSG_CHECKED);
	reply.AddString("address", address.c_str());
	std::string output, error;
	Release release;
	int code = Fetch(source.ApiUrl(), "60", output, error);
	if (error.empty()) {
		if (code == 404)
			error = "No releases found.";
		else if (code != 200)
			error = "The server refused (try again later).";
		else
			ReadRelease(source.kind, output, POWERUP_ARCH, release, error, source.Name());
	}
	if (error.empty()) {
		reply.AddString("tag", release.tag.c_str());
		reply.AddString("page", release.page.c_str());
		reply.AddString("asset", release.assetName.c_str());
		reply.AddString("url", release.assetUrl.c_str());
		reply.AddInt64("size", release.size);
	} else
		reply.AddString("error", error.c_str());
	target.SendMessage(&reply);
}


static void
SearchThread(BMessenger target, int32 generation, SearchRequest request)
{
	BMessage reply(MSG_SEARCHED);
	reply.AddInt32("generation", generation);
	reply.AddString("forge", request.forge.c_str());
	std::string output, error;
	std::vector<Project> projects;
	int code = Fetch(request.url, "30", output, error);
	if (error.empty()) {
		if (code != 200)
			error = "Refused the search (try again in a minute).";
		else
			ReadSearch(request.kind, output, projects, error);
	}
	if (!error.empty())
		reply.AddString("error", error.c_str());
	for (const Project& p : projects) {
		if (!ForHaikuOrRenku(p))
			continue;	// filtered here: fewer to send
		BMessage found;
		found.AddString("address", p.source.WebUrl().c_str());
		found.AddString("description", p.description.c_str());
		found.AddInt64("stars", p.stars);
		for (const std::string& topic : p.topics)
			found.AddString("topic", topic.c_str());
		reply.AddMessage("project", &found);
	}
	target.SendMessage(&reply);
}


static void
InstallThread(BMessenger target, std::string address, Release release)
{
	std::lock_guard<std::mutex> lock(sInstallLock);
	BMessage reply(MSG_INSTALLED);
	reply.AddString("address", address.c_str());

	BPath dir;
	find_directory(B_USER_CACHE_DIRECTORY, &dir);
	dir.Append("PowerUp");
	create_directory(dir.Path(), 0755);
	// assetName passed SafeFileName in PickAsset
	std::string file = std::string(dir.Path()) + "/" + release.assetName;

	// download in a second thread, reporting the file's size as it grows
	std::string output;
	std::atomic<int> status{0};
	std::atomic<bool> done{false};
	std::thread download([&] {
		status = Run({"curl", "-fsSL", "--max-time", "600", "-A", "PowerUp",
			"-o", file, release.assetUrl}, output);
		done = true;
	});
	while (!done) {
		struct stat st;
		BMessage progress(MSG_PROGRESS);
		progress.AddString("address", address.c_str());
		progress.AddInt64("bytes", stat(file.c_str(), &st) == 0 ? st.st_size : 0);
		target.SendMessage(&progress);
		usleep(250000);
	}
	download.join();

	if (status != 0) {
		reply.AddString("error", "The download failed.");
	} else {
		BMessage installing(MSG_PROGRESS);
		installing.AddString("address", address.c_str());
		installing.AddInt64("bytes", -1);
		target.SendMessage(&installing);
		output.clear();
		if (Run({"pkgman", "install", "-y", file}, output) != 0)
			reply.AddString("error", ("Installing failed: " + PkgmanReason(output)).c_str());
	}
	unlink(file.c_str());
	target.SendMessage(&reply);
}


// ── The window ──

MainWindow::MainWindow()
	: BWindow(BRect(0, 0, 720, 500), "PowerUp", B_DOCUMENT_WINDOW,
		B_AUTO_UPDATE_SIZE_LIMITS | B_QUIT_ON_WINDOW_CLOSE)
{
	BMenuBar* menuBar = new BMenuBar("menu");
	BMenu* menu = new BMenu("File");
	menu->AddItem(new BMenuItem("Add app" B_UTF8_ELLIPSIS, new BMessage(MSG_ADD_WINDOW), 'N'));
	menu->AddItem(new BMenuItem("Find apps" B_UTF8_ELLIPSIS, new BMessage(MSG_FIND_WINDOW),
		'F'));
	menu->AddSeparatorItem();
	BMenuItem* about = new BMenuItem("About PowerUp" B_UTF8_ELLIPSIS,
		new BMessage(B_ABOUT_REQUESTED));
	about->SetTarget(be_app);
	menu->AddItem(about);
	menu->AddSeparatorItem();
	menu->AddItem(new BMenuItem("Quit", new BMessage(B_QUIT_REQUESTED), 'Q'));
	menuBar->AddItem(menu);

	menu = new BMenu("App");
	menu->AddItem(fInstallItem = new BMenuItem("Install", new BMessage(MSG_INSTALL), 'I'));
	menu->AddItem(fUpdateAllItem = new BMenuItem("Update all", new BMessage(MSG_UPDATE_ALL)));
	menu->AddItem(new BMenuItem("Check for updates", new BMessage(MSG_CHECK), 'R'));
	menu->AddSeparatorItem();
	menu->AddItem(fOpenAppItem = new BMenuItem("Open", new BMessage(MSG_OPEN_APP), 'O'));
	menu->AddItem(fOpenPageItem = new BMenuItem("Open release page",
		new BMessage(MSG_OPEN_PAGE)));
	menu->AddSeparatorItem();
	menu->AddItem(fRemoveItem = new BMenuItem("Remove from list", new BMessage(MSG_REMOVE)));
	menuBar->AddItem(menu);

	fTitle = new BStringView("title", "");
	BFont big(be_bold_font);
	big.SetSize(be_bold_font->Size() * 1.5);
	fTitle->SetFont(&big);
	fSubtitle = new BStringView("subtitle", "");
	fSubtitle->SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);

	fList = new ColumnList("apps");
	float icon = roundf(16 * be_plain_font->Size() / 12) + 10;
	fList->AddColumn(new BBitmapColumn("", icon, icon, icon, B_ALIGN_CENTER), kIconColumn);
	fList->AddColumn(new BStringColumn("Name", Em(10), Em(4), Em(30), B_TRUNCATE_END),
		kNameColumn);
	fList->AddColumn(new VersionColumn("Installed", Em(6)), kInstalledColumn);
	fList->AddColumn(new VersionColumn("Latest", Em(6)), kLatestColumn);
	fList->AddColumn(new StatusColumn("Status", Em(13)), kStatusColumn);
	fList->AddColumn(new BStringColumn("Forge", Em(5), Em(3), Em(10), B_TRUNCATE_END),
		kForgeColumn);
	fList->AddColumn(new BStringColumn("Project", Em(12), Em(4), Em(30),
		B_TRUNCATE_MIDDLE), kProjectColumn);
	fList->SetSortColumn(fList->ColumnAt(kNameColumn), false, true);
	fList->SetSelectionMessage(new BMessage(MSG_SELECTED));
	fList->SetInvocationMessage(new BMessage(MSG_INVOKE));

	fRemoveButton = new BButton("Remove", new BMessage(MSG_REMOVE));
	fOpenButton = new BButton("Open", new BMessage(MSG_OPEN_APP));
	fInstallButton = new BButton("Install", new BMessage(MSG_INSTALL));
	fUpdateAllButton = new BButton("Update all", new BMessage(MSG_UPDATE_ALL));

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
		.Add(menuBar)
		.AddGroup(B_VERTICAL)
			.SetInsets(B_USE_WINDOW_INSETS)
			.AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
				.Add(new IconView())
				.AddGroup(B_VERTICAL, 0)
					.Add(fTitle)
					.Add(fSubtitle)
				.End()
				.AddGlue()
				.Add(new BButton("Check for updates", new BMessage(MSG_CHECK)))
				.Add(fUpdateAllButton)
			.End()
			.Add(fList)
			.AddGroup(B_HORIZONTAL)
				.Add(new BButton("Add app" B_UTF8_ELLIPSIS, new BMessage(MSG_ADD_WINDOW)))
				.Add(new BButton("Find apps" B_UTF8_ELLIPSIS, new BMessage(MSG_FIND_WINDOW)))
				.Add(fRemoveButton)
				.AddGlue()
				.Add(fOpenButton)
				.Add(fInstallButton)
			.End()
		.End();

	BMessage settings;
	BFile file(SettingsPath().Path(), B_READ_ONLY);
	BRect frame;
	if (file.InitCheck() == B_OK && settings.Unflatten(&file) == B_OK
		&& settings.FindRect("frame", &frame) == B_OK
		&& BScreen(this).Frame().Contains(frame.LeftTop() + BPoint(20, 20))) {
		MoveTo(frame.LeftTop());
		ResizeTo(frame.Width(), frame.Height());
	} else
		CenterOnScreen();
	// column widths, order and sorting
	BMessage columns;
	if (settings.FindMessage("columns", &columns) == B_OK)
		fList->LoadState(&columns);

	const char* address;
	std::vector<std::string> listed;
	for (int32 i = 0; settings.FindString("address", i, &address) == B_OK; i++) {
		Add(address, false, false);
		listed.push_back(address);
	}
	// the author's apps, for everyone, except the ones this user removed
	for (int32 i = 0; settings.FindString("removed", i, &address) == B_OK; i++)
		fRemoved.push_back(address);
	std::vector<std::string> defaults = DefaultsToAdd(listed, fRemoved);
	for (const std::string& app : defaults)
		Add(app.c_str(), false, false);
	if (!defaults.empty())
		SaveSettings();
	Refresh();
	fLaunchChecks = fList->CountRows();
	PostMessage(MSG_CHECK);
}


bool
MainWindow::QuitRequested()
{
	SaveSettings();
	return true;
}


// A copy of the rows: UpdateRow() sorts the list again, moving rows under a loop.
std::vector<AppRow*>
MainWindow::Rows() const
{
	std::vector<AppRow*> rows;
	for (int32 i = 0; i < fList->CountRows(); i++)
		rows.push_back(static_cast<AppRow*>(fList->RowAt(i)));
	return rows;
}


AppItem*
MainWindow::Selected() const
{
	AppRow* row = static_cast<AppRow*>(fList->CurrentSelection());
	return row != nullptr ? row->fItem : nullptr;
}


AppItem*
MainWindow::Find(const char* address) const
{
	for (AppRow* row : Rows())
		if (row->fItem->fAddress == address)
			return row->fItem;
	return nullptr;
}


void
MainWindow::Redraw(AppItem* item)
{
	for (AppRow* row : Rows()) {
		if (row->fItem == item) {
			row->Sync();
			fList->UpdateRow(row);
		}
	}
}


void
MainWindow::Select(AppRow* row)
{
	fList->DeselectAll();
	fList->AddToSelection(row);
	fList->ScrollTo(row);
}


void
MainWindow::Add(const char* address, bool check, bool install)
{
	Source source;
	std::string error;
	if (!ParseSource(address, source, error))
		return;
	for (AppRow* row : Rows()) {
		if (row->fItem->fSource.WebUrl() == source.WebUrl()) {
			Select(row);
			if (install)
				Install(row->fItem);
			return;
		}
	}
	AppItem* item = new AppItem(source, address);
	item->fInstallAfterCheck = install;
	AppRow* row = new AppRow(item);
	fList->AddRow(row);
	if (check) {
		Select(row);
		Check(item);
		SaveSettings();
	}
}


void
MainWindow::Check(AppItem* item)
{
	if (item->fBusy)
		return;
	item->fBusy = true;
	item->fBusyText = "Checking" B_UTF8_ELLIPSIS;
	item->fError.clear();
	Redraw(item);
	std::thread(CheckThread, BMessenger(this), item->fAddress, item->fSource).detach();
}


void
MainWindow::Install(AppItem* item)
{
	if (!item->CanInstall())
		return;
	item->fBusy = true;
	item->fInstalling = true;
	item->fBusyText = "Waiting" B_UTF8_ELLIPSIS;
	item->fError.clear();
	Redraw(item);
	std::thread(InstallThread, BMessenger(this), item->fAddress, item->fRelease).detach();
	Refresh();
}


void
MainWindow::OpenPage(AppItem* item)
{
	std::string url = item->fRelease.page.empty()
		? item->fSource.WebUrl() : item->fRelease.page;
	std::string mime = "application/x-vnd.Be.URL." + url.substr(0, url.find(':'));
	char* argv[] = { const_cast<char*>(url.c_str()) };
	be_roster->Launch(mime.c_str(), 1, argv);
}


void
MainWindow::OpenApp(AppItem* item)
{
	if (!item->CanOpen())
		return;
	entry_ref ref;
	status_t status = get_ref_for_path(item->fLaunch.Path(), &ref);
	if (status == B_OK)
		status = be_roster->Launch(&ref);
	if (status != B_OK && status != B_ALREADY_RUNNING) {
		BString text;
		text.SetToFormat("Could not open %s: %s", item->fAppName.c_str(), strerror(status));
		(new BAlert("Open", text.String(), "OK", nullptr, nullptr, B_WIDTH_AS_USUAL,
			B_WARNING_ALERT))->Go();
	}
}


void
MainWindow::Refresh()
{
	std::map<std::string, Installed> installed = InstalledPackages();
	int updates = 0, installing = 0, installedCount = 0;
	bool checking = false;
	for (AppRow* row : Rows()) {
		AppItem* item = row->fItem;
		item->SetInstalled(installed);
		row->Sync();
		fList->UpdateRow(row);
		if (item->CanInstall() && !item->fInstalled.empty())
			updates++;
		installing += item->fInstalling;
		installedCount += !item->fInstalled.empty();
		checking |= item->fBusy && !item->fInstalling;
	}

	BString title;
	if (fList->CountRows() == 0)
		title = "No apps yet";
	else if (installing > 0)
		title.SetToFormat(installing == 1 ? "Installing %d app" B_UTF8_ELLIPSIS
			: "Installing %d apps" B_UTF8_ELLIPSIS, installing);
	else if (updates == 0 && installedCount == 0)
		title = "Nothing installed yet";
	else if (updates == 0)
		title = "Everything is up to date";
	else if (updates == 1)
		title = "1 update available";
	else
		title.SetToFormat("%d updates available", updates);
	fTitle->SetText(title);

	BString subtitle;
	int32 count = fList->CountRows();
	if (count == 0)
		subtitle = "Add a project's address to install its app.";
	else {
		subtitle.SetToFormat(count == 1 ? "%" B_PRId32 " app" : "%" B_PRId32 " apps", count);
		if (checking)
			subtitle << " · checking" B_UTF8_ELLIPSIS;
		else if (fLastCheck != 0) {
			// shortcut: 24-hour time, not the locale's format; use BTimeFormat when localized
			char when[16];
			strftime(when, sizeof(when), "%H:%M", localtime(&fLastCheck));
			subtitle << " · checked at " << when;
		}
	}
	fSubtitle->SetText(subtitle);

	AppItem* item = Selected();
	bool update = item != nullptr && !item->fInstalled.empty();
	fInstallItem->SetLabel(update ? "Update" : "Install");
	fInstallItem->SetEnabled(item != nullptr && item->CanInstall());
	fInstallButton->SetLabel(fInstallItem->Label());
	fInstallButton->SetEnabled(fInstallItem->IsEnabled());
	bool open = item != nullptr && item->CanOpen();
	fOpenAppItem->SetLabel(open ? ("Open " + item->fAppName).c_str() : "Open");
	fOpenAppItem->SetEnabled(open);
	fOpenButton->SetEnabled(open);
	fRemoveButton->SetEnabled(item != nullptr && !item->fBusy);
	fRemoveItem->SetEnabled(fRemoveButton->IsEnabled());
	fOpenPageItem->SetEnabled(item != nullptr);
	fUpdateAllButton->SetEnabled(updates > 0);
	fUpdateAllItem->SetEnabled(updates > 0);
}


void
MainWindow::SaveSettings()
{
	BMessage settings;
	settings.AddRect("frame", Frame());
	for (AppRow* row : Rows())
		settings.AddString("address", row->fItem->fAddress.c_str());
	for (const std::string& key : fRemoved)
		settings.AddString("removed", key.c_str());
	BMessage columns;
	fList->SaveState(&columns);
	settings.AddMessage("columns", &columns);
	// written beside it and moved over it, so a crash can't leave it empty
	BString temp(SettingsPath().Path());
	temp << ".new";
	BFile file(temp.String(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (file.InitCheck() == B_OK && settings.Flatten(&file) == B_OK && file.Sync() == B_OK)
		rename(temp.String(), SettingsPath().Path());
}


void
MainWindow::MaybeNotify()
{
	int updates = 0;
	for (AppRow* row : Rows())
		if (row->fItem->CanInstall() && !row->fItem->fInstalled.empty())
			updates++;
	if (updates == 0)
		return;
	BNotification notification(B_INFORMATION_NOTIFICATION);
	notification.SetGroup("PowerUp");
	notification.SetTitle("Updates available");
	BString content;
	if (updates == 1)
		content = "1 app can be updated.";
	else
		content.SetToFormat("%d apps can be updated.", updates);
	notification.SetContent(content);
	notification.Send();
}


void
MainWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case MSG_ADD_WINDOW:
			// A messenger, since the Add window closes itself
			if (fAddWindow.SendMessage(MSG_ADD_WINDOW) != B_OK) {
				AddWindow* window = new AddWindow(this);
				fAddWindow = BMessenger(window);
				window->Show();
			}
			break;

		case MSG_FIND_WINDOW:
			if (fFindWindow.SendMessage(MSG_FIND_WINDOW) != B_OK) {
				FindWindow* window = new FindWindow(this);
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
			Add(address, true, message->GetBool("install", false));
			Refresh();
			break;
		}

		case MSG_REMOVE:
		{
			AppRow* row = static_cast<AppRow*>(fList->CurrentSelection());
			if (row == nullptr || row->fItem->fBusy)
				break;
			// one of the author's apps: don't add it back at the next launch
			std::string key = AddressKey(row->fItem->fAddress);
			if (IsDefaultApp(key)
				&& std::find(fRemoved.begin(), fRemoved.end(), key) == fRemoved.end())
				fRemoved.push_back(key);
			fList->RemoveRow(row);
			delete row;
			SaveSettings();
			Refresh();
			break;
		}

		case MSG_INSTALL:
			if (AppItem* item = Selected())
				Install(item);
			break;

		case MSG_INVOKE:
			// a double click: the app if it can be opened, else its release page
			if (AppItem* item = Selected()) {
				if (item->CanOpen())
					OpenApp(item);
				else
					OpenPage(item);
			}
			break;

		case MSG_OPEN_APP:
			if (AppItem* item = Selected())
				OpenApp(item);
			break;

		case MSG_UPDATE_ALL:
			for (AppRow* row : Rows())
				if (!row->fItem->fInstalled.empty())
					Install(row->fItem);
			break;

		case MSG_CHECK:
			for (AppRow* row : Rows())
				Check(row->fItem);
			Refresh();
			break;

		case MSG_OPEN_PAGE:
			if (AppItem* item = Selected())
				OpenPage(item);
			break;

		case MSG_SELECTED:
			Refresh();
			break;

		case MSG_CHECKED:
		{
			AppItem* item = Find(message->GetString("address", ""));
			if (item != nullptr) {
				item->fBusy = false;
				item->fError = message->GetString("error", "");
				if (item->fError.empty())
					ReadReleaseMessage(message, item->fRelease);
				else
					item->fRelease = Release();	// nothing to install from an old check
				fLastCheck = time(nullptr);
				Refresh();
				if (item->fInstallAfterCheck) {
					item->fInstallAfterCheck = false;
					Install(item);
				}
			}
			if (fLaunchChecks > 0 && --fLaunchChecks == 0)
				MaybeNotify();
			break;
		}

		case MSG_PROGRESS:
		{
			AppItem* item = Find(message->GetString("address", ""));
			if (item == nullptr || !item->fBusy)
				break;
			item->fBytes = message->GetInt64("bytes", -1);
			if (item->fBytes < 0)
				item->fBusyText = item->fInstalled.empty()
					? "Installing" B_UTF8_ELLIPSIS : "Updating" B_UTF8_ELLIPSIS;
			Redraw(item);
			break;
		}

		case MSG_INSTALLED:
		{
			AppItem* item = Find(message->GetString("address", ""));
			if (item == nullptr)
				break;
			item->fBusy = false;
			item->fInstalling = false;
			item->fBytes = -1;
			item->fError = message->GetString("error", "");
			Refresh();
			break;
		}

		default:
			BWindow::MessageReceived(message);
	}
}
