#include "MainWindow.h"

#include <Alert.h>
#include <Application.h>
#include <Button.h>
#include <Directory.h>
#include <File.h>
#include <FindDirectory.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MenuBar.h>
#include <MenuItem.h>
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

#include <map>
#include <mutex>
#include <string>
#include <thread>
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
};


static BPath
SettingsPath()
{
	BPath path;
	find_directory(B_USER_SETTINGS_DIRECTORY, &path);
	path.Append("PowerUp");
	return path;
}


// ── One tracked app ──

class AppItem : public BListItem {
public:
	AppItem(const Source& source, const std::string& address)
		: fSource(source), fAddress(address) {}

	Source fSource;
	std::string fAddress;
	Release fRelease;			// empty tag until a check succeeds
	std::string fError;
	std::string fInstalled;		// installed version, "" if not installed
	bool fBusy = false;
	const char* fBusyText = "";
	int fOrder = 0;				// installed vs latest: <0 update available

	bool CanInstall() const
	{
		return !fBusy && !fRelease.tag.empty() && (fInstalled.empty() || fOrder < 0);
	}

	std::string Status() const
	{
		if (fBusy) return fBusyText;
		if (!fError.empty()) return fError;
		if (fRelease.tag.empty()) return "";
		if (fInstalled.empty()) return "Not installed";
		if (fOrder < 0) return "Update available";
		if (fOrder > 0) return "Newer than the latest release";
		return "Up to date";
	}

	void Update(BView* owner, const BFont* font) override
	{
		BListItem::Update(owner, font);
		font_height plain, bold;
		font->GetHeight(&plain);
		be_bold_font->GetHeight(&bold);
		SetHeight(ceilf(bold.ascent + bold.descent + plain.ascent + plain.descent
			+ plain.leading + 10));
	}

	void DrawItem(BView* owner, BRect frame, bool) override
	{
		rgb_color background = ui_color(IsSelected()
			? B_LIST_SELECTED_BACKGROUND_COLOR : B_LIST_BACKGROUND_COLOR);
		rgb_color text = ui_color(IsSelected()
			? B_LIST_SELECTED_ITEM_TEXT_COLOR : B_LIST_ITEM_TEXT_COLOR);
		owner->SetLowColor(background);
		owner->FillRect(frame, B_SOLID_LOW);

		font_height plain, bold;
		BFont font;
		owner->GetFont(&font);
		font.GetHeight(&plain);
		be_bold_font->GetHeight(&bold);
		float x = frame.left + 6;
		float y1 = frame.top + 4 + bold.ascent;
		float y2 = y1 + bold.descent + plain.leading + plain.ascent + 2;

		owner->SetHighColor(text);
		owner->SetFont(be_bold_font);
		std::string name = fRelease.package.empty() ? fSource.Name() : fRelease.package;
		owner->DrawString(name.c_str(), BPoint(x, y1));

		std::string status = Status();
		owner->SetHighColor(!fError.empty() && !fBusy
			? ui_color(B_FAILURE_COLOR)
			: fOrder < 0 && !fInstalled.empty() && !fBusy
				? ui_color(B_SUCCESS_COLOR) : text);
		owner->DrawString(status.c_str(),
			BPoint(frame.right - 6 - be_bold_font->StringWidth(status.c_str()), y1));

		owner->SetFont(&font);
		owner->SetHighColor(tint_color(text, IsSelected() ? B_NO_TINT : B_LIGHTEN_1_TINT));
		std::string detail = fSource.WebUrl();
		if (!fInstalled.empty())
			detail = "Installed " + fInstalled + (fRelease.version.empty()
				|| fRelease.version == fInstalled ? "" : " · latest " + fRelease.version);
		else if (!fRelease.version.empty())
			detail = "Latest " + fRelease.version + " · " + fSource.WebUrl();
		BString clipped(detail.c_str());
		owner->TruncateString(&clipped, B_TRUNCATE_END, frame.Width() - 12);
		owner->DrawString(clipped.String(), BPoint(x, y2));
	}
};


// ── The "Add app" window ──

class AddWindow : public BWindow {
public:
	AddWindow(BWindow* target)
		: BWindow(BRect(0, 0, 420, 100), "Add app", B_TITLED_WINDOW,
			B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_V_RESIZABLE
			| B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
		  fTarget(target)
	{
		fAddress = new BTextControl("Project address", "", nullptr);
		BStringView* hint = new BStringView("hint",
			"For example https://github.com/owner/project, a GitLab or a Codeberg project.");
		hint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);
		BButton* add = new BButton("Add", new BMessage(MSG_ADD));
		BLayoutBuilder::Group<>(this, B_VERTICAL)
			.SetInsets(B_USE_WINDOW_INSETS)
			.Add(fAddress)
			.Add(hint)
			.AddGroup(B_HORIZONTAL)
				.AddGlue()
				.Add(new BButton("Cancel", new BMessage(B_QUIT_REQUESTED)))
				.Add(add)
			.End();
		add->MakeDefault(true);
		fAddress->MakeFocus(true);
		CenterIn(target->Frame());
	}

	void MessageReceived(BMessage* message) override
	{
		if (message->what == MSG_ADD_WINDOW) {
			Activate();
			return;
		}
		if (message->what != MSG_ADD) {
			BWindow::MessageReceived(message);
			return;
		}
		Source source;
		std::string error;
		if (!ParseSource(fAddress->Text(), source, error)) {
			(new BAlert("Add app", error.c_str(), "OK", nullptr, nullptr,
				B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go();
			return;
		}
		BMessage add(MSG_ADD);
		add.AddString("address", fAddress->Text());
		fTarget->PostMessage(&add);
		Quit();
	}

private:
	BWindow* fTarget;
	BTextControl* fAddress;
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

	std::string output;
	int status = Run({"curl", "-fsSL", "--max-time", "600", "-A", "PowerUp",
		"-o", file, release.assetUrl}, output);
	if (status != 0) {
		reply.AddString("error", "The download failed.");
	} else {
		status = Run({"pkgman", "install", "-y", file}, output);
		if (status != 0) {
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
	: BWindow(BRect(0, 0, 560, 380), "PowerUp", B_DOCUMENT_WINDOW,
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

	fList = new BListView("apps");
	fList->SetSelectionMessage(new BMessage(MSG_SELECTED));
	fList->SetInvocationMessage(new BMessage(MSG_OPEN_PAGE));
	BScrollView* scroll = new BScrollView("scroll", fList, 0, false, true);

	fInstallButton = new BButton("Install", new BMessage(MSG_INSTALL));
	fRemoveButton = new BButton("Remove", new BMessage(MSG_REMOVE));
	fUpdateAllButton = new BButton("Update all", new BMessage(MSG_UPDATE_ALL));

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
		.Add(menuBar)
		.AddGroup(B_VERTICAL)
			.SetInsets(B_USE_WINDOW_INSETS)
			.Add(scroll)
			.AddGroup(B_HORIZONTAL)
				.Add(new BButton("Add" B_UTF8_ELLIPSIS, new BMessage(MSG_ADD_WINDOW)))
				.Add(fRemoveButton)
				.AddGlue()
				.Add(new BButton("Check for updates", new BMessage(MSG_CHECK)))
				.Add(fUpdateAllButton)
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

	const char* address;
	for (int32 i = 0; settings.FindString("address", i, &address) == B_OK; i++)
		Add(address, false);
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
MainWindow::Add(const char* address, bool check)
{
	Source source;
	std::string error;
	if (!ParseSource(address, source, error))
		return;
	for (int32 i = 0; i < fList->CountItems(); i++) {
		AppItem* item = static_cast<AppItem*>(fList->ItemAt(i));
		if (item->fSource.WebUrl() == source.WebUrl()) {
			fList->Select(i);
			return;
		}
	}
	AppItem* item = new AppItem(source, address);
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
	item->fBusyText = item->fInstalled.empty()
		? "Installing" B_UTF8_ELLIPSIS : "Updating" B_UTF8_ELLIPSIS;
	item->fError.clear();
	fList->InvalidateItem(fList->IndexOf(item));
	std::thread(InstallThread, BMessenger(this), item->fAddress, item->fRelease).detach();
	Refresh();
}


void
MainWindow::Refresh()
{
	std::map<std::string, BPackageVersion> installed;
	BPackageRoster roster;
	for (BPackageInstallationLocation location : {B_PACKAGE_INSTALLATION_LOCATION_SYSTEM,
			B_PACKAGE_INSTALLATION_LOCATION_HOME}) {
		BPackageInfoSet packages;
		if (roster.GetActivePackages(location, packages) != B_OK)
			continue;
		BPackageInfoSet::Iterator it = packages.GetIterator();
		while (const BPackageInfo* info = it.Next())
			installed[info->Name().String()] = info->Version();
	}

	bool anyUpdate = false;
	for (int32 i = 0; i < fList->CountItems(); i++) {
		AppItem* item = static_cast<AppItem*>(fList->ItemAt(i));
		item->fInstalled.clear();
		item->fOrder = 0;
		std::string name = item->fRelease.package.empty()
			? item->fSource.Name() : item->fRelease.package;
		auto found = installed.find(name);
		if (found != installed.end()) {
			item->fInstalled = found->second.ToString().String();
			if (!item->fRelease.version.empty())
				item->fOrder = found->second.Compare(
					BPackageVersion(item->fRelease.version.c_str()));
		}
		anyUpdate |= item->CanInstall() && !item->fInstalled.empty();
	}
	fList->Invalidate();

	AppItem* item = Selected();
	bool update = item != nullptr && !item->fInstalled.empty();
	const char* label = update ? "Update" : "Install";
	fInstallButton->SetLabel(label);
	fInstallItem->SetLabel(label);
	fInstallButton->SetEnabled(item != nullptr && item->CanInstall());
	fInstallItem->SetEnabled(fInstallButton->IsEnabled());
	fRemoveButton->SetEnabled(item != nullptr && !item->fBusy);
	fRemoveItem->SetEnabled(fRemoveButton->IsEnabled());
	fOpenPageItem->SetEnabled(item != nullptr);
	fUpdateAllButton->SetEnabled(anyUpdate);
	fUpdateAllItem->SetEnabled(anyUpdate);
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
			Add(message->GetString("address", ""), true);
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
		{
			AppItem* item = Selected();
			if (item == nullptr)
				break;
			std::string url = item->fRelease.page.empty()
				? item->fSource.WebUrl() : item->fRelease.page;
			std::string mime = "application/x-vnd.Be.URL."
				+ url.substr(0, url.find(':'));
			char* argv[] = { const_cast<char*>(url.c_str()) };
			be_roster->Launch(mime.c_str(), 1, argv);
			break;
		}

		case MSG_SELECTED:
			Refresh();
			break;

		case MSG_CHECKED:
		{
			AppItem* item = Find(message->GetString("address", ""));
			if (item != nullptr) {
				item->fBusy = false;
				item->fError = message->GetString("error", "");
				if (item->fError.empty()) {
					Release& r = item->fRelease;
					r.tag = message->GetString("tag", "");
					r.page = message->GetString("page", "");
					r.assetName = message->GetString("asset", "");
					r.assetUrl = message->GetString("url", "");
					SplitPackageFile(r.assetName, r.package, r.version);
				}
				Refresh();
			}
			if (fLaunchChecks > 0 && --fLaunchChecks == 0)
				MaybeNotify();
			break;
		}

		case MSG_INSTALLED:
		{
			AppItem* item = Find(message->GetString("address", ""));
			if (item == nullptr)
				break;
			item->fBusy = false;
			item->fError = message->GetString("error", "");
			Refresh();
			break;
		}

		default:
			BWindow::MessageReceived(message);
	}
}
