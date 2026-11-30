#pragma once

#include <Messenger.h>
#include <Window.h>

#include <time.h>

#include <string>
#include <vector>

class AppItem;
class AppRow;
class BButton;
class BColumnListView;
class BMenuItem;
class BStringView;


class MainWindow : public BWindow {
public:
	MainWindow();

	bool QuitRequested() override;
	void MessageReceived(BMessage* message) override;

private:
	std::vector<AppRow*> Rows() const;
	AppItem* Selected() const;
	AppItem* Find(const char* address) const;
	void Redraw(AppItem* item);	// its row again, after a change
	void Select(AppRow* row);
	void Add(const char* address, bool check, bool install);
	void Check(AppItem* item);
	void Install(AppItem* item);
	void OpenPage(AppItem* item);
	void OpenApp(AppItem* item);	// its Deskbar entry, like HaikuDepot's Open
	void Refresh();			// installed versions, statuses, buttons
	void SaveSettings();
	void MaybeNotify();

	BColumnListView* fList;
	BStringView* fTitle;
	BStringView* fSubtitle;
	BButton* fRemoveButton;
	BButton* fUpdateAllButton;
	BButton* fOpenButton;
	BButton* fInstallButton;
	BMenuItem* fInstallItem;
	BMenuItem* fRemoveItem;
	BMenuItem* fUpdateAllItem;
	BMenuItem* fOpenPageItem;
	BMenuItem* fOpenAppItem;
	BMessenger fAddWindow;
	BMessenger fFindWindow;
	std::vector<std::string> fRemoved;	// AddressKeys of default apps the user removed
	time_t fLastCheck = 0;
	int fLaunchChecks = 0;	// checks still running from launch, for the notification
};
