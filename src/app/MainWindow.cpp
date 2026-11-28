#include "MainWindow.h"

#include <Alert.h>
#include <AppFileInfo.h>
#include <Application.h>
#include <Bitmap.h>
#include <Button.h>
#include <CheckBox.h>
#include <ControlLook.h>
#include <Directory.h>
#include <File.h>
#include <FindDirectory.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MenuBar.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Notification.h>
#include <Path.h>
#include <Roster.h>
#include <Screen.h>
#include <ScrollView.h>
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

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "Run.h"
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
	MSG_SELECTED = 'slct',
	MSG_CHECKED = 'chkd',
	MSG_INSTALLED = 'insd',
	MSG_PROGRESS = 'prog',
	MSG_ROW_ACTION = 'rowa',
	MSG_ADDRESS_CHANGED = 'adch',
	MSG_LOOKUP = 'look',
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


// Finds a package's app: the first file with an icon or an app signature (the
// icon may be in its resources only), preferring apps/.
class IconFinder : public BPackageKit::BHPKG::BPackageContentHandler {
public:
	std::string fPath;

	status_t HandleEntry(BPackageKit::BHPKG::BPackageEntry*) override { return B_OK; }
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
		std::string path = entry->Name();
		for (const BPackageKit::BHPKG::BPackageEntry* p = entry->Parent(); p != nullptr;
				p = p->Parent())
			path = std::string(p->Name()) + "/" + path;
		bool app = path.compare(0, 5, "apps/") == 0;
		if (fPath.empty() || (app && fPath.compare(0, 5, "apps/") != 0))
			fPath = path;
		return B_OK;
	}
};


// The icon of an installed package's app, or nullptr.
static BBitmap*
PackageIcon(const Installed& package, float size)
{
	BPackageKit::BHPKG::BNoErrorOutput quiet;
	BPackageKit::BHPKG::BPackageReader reader(&quiet);
	IconFinder finder;
	if (reader.Init(package.file.Path()) != B_OK || reader.ParseContent(&finder) != B_OK
		|| finder.fPath.empty())
		return nullptr;
	BPath path(package.root.Path(), finder.fPath.c_str());
	BFile file(path.Path(), B_READ_ONLY);
	BAppFileInfo info(&file);
	BBitmap* icon = new BBitmap(BRect(0, 0, size - 1, size - 1), B_RGBA32);
	if (info.InitCheck() != B_OK || info.GetIcon(icon, (icon_size)size) != B_OK) {
		delete icon;
		return nullptr;
	}
	return icon;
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


// ── One tracked app ──

class AppItem : public BListItem {
public:
	enum Action { NoAction, InstallAction, UpdateAction, OpenPageAction };

	AppItem(const Source& source, const std::string& address)
		: fSource(source), fAddress(address) {}
	~AppItem() override { delete fIcon; }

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
	bool fPreview = false;		// drawn in the Add window: no action button
	int fOrder = 0;				// installed vs latest: <0 update available
	BBitmap* fIcon = nullptr;	// the installed app's icon
	std::string fIconVersion;	// fInstalled when fIcon was read

	std::string Name() const
	{
		return fRelease.package.empty() ? fSource.Name() : fRelease.package;
	}

	bool CanInstall() const
	{
		return !fBusy && !fRelease.tag.empty() && (fInstalled.empty() || fOrder < 0);
	}

	Action RowAction() const
	{
		if (fPreview || fBusy) return NoAction;
		if (!fError.empty() && fRelease.tag.empty()) return OpenPageAction;
		if (!CanInstall()) return NoAction;
		return fInstalled.empty() ? InstallAction : UpdateAction;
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
			// read the icon again only when the installed version changes
			delete fIcon;
			fIcon = fInstalled.empty() ? nullptr
				: PackageIcon(found->second, roundf(42 * be_plain_font->Size() / 12));
			fIconVersion = fInstalled;
		}
	}

	std::string Forge() const
	{
		if (fSource.kind == Source::GitHub) return "GitHub";
		if (fSource.kind == Source::GitLab) return "GitLab";
		return fSource.base.find("codeberg.org") != std::string::npos ? "Codeberg" : "Forgejo";
	}

	static float RowHeight(const BFont* font)
	{
		font_height plain, bold;
		font->GetHeight(&plain);
		be_bold_font->GetHeight(&bold);
		float text = bold.ascent + bold.descent + plain.ascent + plain.descent + 6;
		return ceilf(std::max(text, 42 * font->Size() / 12) + 22);
	}

	static BRect ButtonFrame(BRect frame, const BFont* font)
	{
		font_height plain;
		font->GetHeight(&plain);
		float w = ceilf(96 * font->Size() / 12), h = ceilf(plain.ascent + plain.descent + 12);
		float top = floorf(frame.top + (frame.Height() - h) / 2);
		return BRect(frame.right - 12 - w, top, frame.right - 12, top + h);
	}

	void Update(BView* owner, const BFont* font) override
	{
		BListItem::Update(owner, font);
		SetHeight(RowHeight(font));
	}

	void DrawItem(BView* owner, BRect frame, bool) override
	{
		rgb_color background = ui_color(IsSelected()
			? B_LIST_SELECTED_BACKGROUND_COLOR : B_LIST_BACKGROUND_COLOR);
		rgb_color text = ui_color(IsSelected()
			? B_LIST_SELECTED_ITEM_TEXT_COLOR : B_LIST_ITEM_TEXT_COLOR);
		rgb_color dim = tint_color(text, IsSelected() ? B_NO_TINT : B_LIGHTEN_1_TINT);
		// the system's green and red are too light to read on a light list
		float darken = background.Brightness() > 127 ? B_DARKEN_3_TINT : B_NO_TINT;
		rgb_color good = tint_color(ui_color(B_SUCCESS_COLOR), darken);
		rgb_color bad = tint_color(ui_color(B_FAILURE_COLOR), darken);
		owner->SetLowColor(background);
		owner->FillRect(frame, B_SOLID_LOW);
		if (!fPreview) {
			owner->SetHighColor(tint_color(ui_color(B_LIST_BACKGROUND_COLOR), B_DARKEN_1_TINT));
			owner->StrokeLine(frame.LeftBottom(), frame.RightBottom());
		}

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

		BRect button = ButtonFrame(frame, &font);
		float x = box.right + 14;
		float right = fPreview ? frame.right - 12 : button.left - 14;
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

		// Action button, or a check mark when up to date
		owner->SetFont(&font);
		Action action = RowAction();
		if (action != NoAction) {
			const char* label = action == InstallAction ? "Install"
				: action == UpdateAction ? "Update" : "Open page";
			rgb_color base = ui_color(B_CONTROL_BACKGROUND_COLOR);
			BRect r = button;
			be_control_look->DrawButtonFrame(owner, r, r, base, background);
			be_control_look->DrawButtonBackground(owner, r, r, base);
			owner->SetHighColor(ui_color(B_CONTROL_TEXT_COLOR));
			be_control_look->DrawLabel(owner, label, r, r, base, 0,
				BAlignment(B_ALIGN_CENTER, B_ALIGN_MIDDLE));
		} else if (!fPreview && !fBusy && fError.empty() && !fRelease.tag.empty()
				&& !fInstalled.empty()) {
			float c = button.right - 12 * unit;
			owner->SetHighColor(good);
			owner->SetPenSize(2.5 * unit);
			owner->StrokeLine(BPoint(c - 13 * unit, mid), BPoint(c - 8 * unit, mid + 5 * unit));
			owner->StrokeLine(BPoint(c - 8 * unit, mid + 5 * unit), BPoint(c, mid - 5 * unit));
			owner->SetPenSize(1);
		}
		owner->SetFont(&font);
	}
};


// Clicks on a row's button post MSG_ROW_ACTION instead of selecting only.
class AppList : public BListView {
public:
	AppList() : BListView("apps") {}

	void MouseDown(BPoint where) override
	{
		int32 index = IndexOf(where);
		AppItem* item = static_cast<AppItem*>(ItemAt(index));
		BFont font;
		GetFont(&font);
		if (item != nullptr && item->RowAction() != AppItem::NoAction
			&& AppItem::ButtonFrame(ItemFrame(index), &font).Contains(where)) {
			Select(index);
			BMessage action(MSG_ROW_ACTION);
			action.AddString("address", item->fAddress.c_str());
			Window()->PostMessage(&action);
			return;
		}
		BListView::MouseDown(where);
	}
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
			fItem->DrawItem(this, r, false);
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


// ── The "Add app" window ──

class AddWindow : public BWindow {
public:
	AddWindow(BWindow* target)
		: BWindow(BRect(0, 0, 480, 100), "Add app", B_TITLED_WINDOW,
			B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_V_RESIZABLE
			| B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
		  fTarget(target)
	{
		fAddress = new BTextControl("Project address", "", nullptr);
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
				item->fPreview = true;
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


// ── Work off the window thread ──

static std::mutex sInstallLock;		// one pkgman at a time

static void
CheckThread(BMessenger target, std::string address, Source source)
{
	BMessage reply(MSG_CHECKED);
	reply.AddString("address", address.c_str());
	std::string output, error;
	Release release;
	int status = Run({"curl", "-fsSL", "--max-time", "60", "-A", "PowerUp",
		"-H", "Accept: application/json", source.ApiUrl()}, output);
	if (status == -1)
		error = "curl is missing (pkgman install curl).";
	else if (status == 22)
		error = "No releases found, or the server refused (try again later).";
	else if (status != 0)
		error = "Could not reach " + source.base.substr(source.base.find("://") + 3) + ".";
	else
		ReadRelease(source.kind, output, POWERUP_ARCH, release, error);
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
		if (Run({"pkgman", "install", "-y", file}, output) != 0) {
			// pkgman's last line says why
			while (!output.empty() && output.back() == '\n') output.pop_back();
			size_t nl = output.rfind('\n');
			std::string why = nl == std::string::npos ? output : output.substr(nl + 1);
			reply.AddString("error", ("Installing failed: " + why).c_str());
		}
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
	menu->AddSeparatorItem();
	menu->AddItem(new BMenuItem("About PowerUp" B_UTF8_ELLIPSIS,
		new BMessage(B_ABOUT_REQUESTED)));
	menu->AddSeparatorItem();
	menu->AddItem(new BMenuItem("Quit", new BMessage(B_QUIT_REQUESTED), 'Q'));
	menu->ItemAt(2)->SetTarget(be_app);
	menuBar->AddItem(menu);

	menu = new BMenu("App");
	menu->AddItem(fInstallItem = new BMenuItem("Install", new BMessage(MSG_INSTALL), 'I'));
	menu->AddItem(fUpdateAllItem = new BMenuItem("Update all", new BMessage(MSG_UPDATE_ALL)));
	menu->AddItem(new BMenuItem("Check for updates", new BMessage(MSG_CHECK), 'R'));
	menu->AddSeparatorItem();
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

	fList = new AppList();
	fList->SetSelectionMessage(new BMessage(MSG_SELECTED));
	fList->SetInvocationMessage(new BMessage(MSG_OPEN_PAGE));
	BScrollView* scroll = new BScrollView("scroll", fList, 0, false, true);

	fRemoveButton = new BButton("Remove", new BMessage(MSG_REMOVE));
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
			.Add(scroll)
			.AddGroup(B_HORIZONTAL)
				.Add(new BButton("Add app" B_UTF8_ELLIPSIS, new BMessage(MSG_ADD_WINDOW)))
				.Add(fRemoveButton)
				.AddGlue()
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

	const char* address;
	for (int32 i = 0; settings.FindString("address", i, &address) == B_OK; i++)
		Add(address, false, false);
	Refresh();
	fLaunchChecks = fList->CountItems();
	PostMessage(MSG_CHECK);
}


bool
MainWindow::QuitRequested()
{
	SaveSettings();
	return true;
}


AppItem*
MainWindow::Selected() const
{
	return static_cast<AppItem*>(fList->ItemAt(fList->CurrentSelection()));
}


AppItem*
MainWindow::Find(const char* address) const
{
	for (int32 i = 0; i < fList->CountItems(); i++) {
		AppItem* item = static_cast<AppItem*>(fList->ItemAt(i));
		if (item->fAddress == address)
			return item;
	}
	return nullptr;
}


void
MainWindow::Add(const char* address, bool check, bool install)
{
	Source source;
	std::string error;
	if (!ParseSource(address, source, error))
		return;
	for (int32 i = 0; i < fList->CountItems(); i++) {
		AppItem* item = static_cast<AppItem*>(fList->ItemAt(i));
		if (item->fSource.WebUrl() == source.WebUrl()) {
			fList->Select(i);
			if (install)
				Install(item);
			return;
		}
	}
	AppItem* item = new AppItem(source, address);
	item->fInstallAfterCheck = install;
	fList->AddItem(item);
	if (check) {
		fList->Select(fList->CountItems() - 1);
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
	fList->InvalidateItem(fList->IndexOf(item));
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
	fList->InvalidateItem(fList->IndexOf(item));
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
MainWindow::Refresh()
{
	std::map<std::string, Installed> installed = InstalledPackages();
	int updates = 0, installing = 0, installedCount = 0;
	bool checking = false;
	for (int32 i = 0; i < fList->CountItems(); i++) {
		AppItem* item = static_cast<AppItem*>(fList->ItemAt(i));
		item->SetInstalled(installed);
		if (item->CanInstall() && !item->fInstalled.empty())
			updates++;
		installing += item->fInstalling;
		installedCount += !item->fInstalled.empty();
		checking |= item->fBusy && !item->fInstalling;
	}
	fList->Invalidate();

	BString title;
	if (fList->IsEmpty())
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
	int32 count = fList->CountItems();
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
	for (int32 i = 0; i < fList->CountItems(); i++)
		settings.AddString("address",
			static_cast<AppItem*>(fList->ItemAt(i))->fAddress.c_str());
	BFile file(SettingsPath().Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (file.InitCheck() == B_OK)
		settings.Flatten(&file);
}


void
MainWindow::MaybeNotify()
{
	int updates = 0;
	for (int32 i = 0; i < fList->CountItems(); i++) {
		AppItem* item = static_cast<AppItem*>(fList->ItemAt(i));
		if (item->CanInstall() && !item->fInstalled.empty())
			updates++;
	}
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

		case MSG_ADD:
			Add(message->GetString("address", ""), true, message->GetBool("install", false));
			Refresh();
			break;

		case MSG_REMOVE:
		{
			AppItem* item = Selected();
			if (item == nullptr || item->fBusy)
				break;
			fList->RemoveItem(item);
			delete item;
			SaveSettings();
			Refresh();
			break;
		}

		case MSG_INSTALL:
			if (AppItem* item = Selected())
				Install(item);
			break;

		case MSG_ROW_ACTION:
		{
			AppItem* item = Find(message->GetString("address", ""));
			if (item == nullptr)
				break;
			if (item->RowAction() == AppItem::OpenPageAction)
				OpenPage(item);
			else
				Install(item);
			break;
		}

		case MSG_UPDATE_ALL:
			for (int32 i = 0; i < fList->CountItems(); i++) {
				AppItem* item = static_cast<AppItem*>(fList->ItemAt(i));
				if (!item->fInstalled.empty())
					Install(item);
			}
			break;

		case MSG_CHECK:
			for (int32 i = 0; i < fList->CountItems(); i++)
				Check(static_cast<AppItem*>(fList->ItemAt(i)));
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
			fList->InvalidateItem(fList->IndexOf(item));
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
