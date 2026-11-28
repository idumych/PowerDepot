#pragma once

#include <Messenger.h>
#include <Window.h>

class AppItem;
class BButton;
class BListView;
class BMenuItem;


class MainWindow : public BWindow {
public:
	MainWindow();

	bool QuitRequested() override;
	void MessageReceived(BMessage* message) override;

private:
	AppItem* Selected() const;
	AppItem* Find(const char* address) const;
	void Add(const char* address, bool check);
	void Check(AppItem* item);
	void Install(AppItem* item);
	void Refresh();			// installed versions, statuses, buttons
	void SaveSettings();
	void MaybeNotify();

	BListView* fList;
	BButton* fInstallButton;
	BButton* fRemoveButton;
	BButton* fUpdateAllButton;
	BMenuItem* fInstallItem;
	BMenuItem* fRemoveItem;
	BMenuItem* fUpdateAllItem;
	BMenuItem* fOpenPageItem;
	BMessenger fAddWindow;
	int fLaunchChecks = 0;	// checks still running from launch, for the notification
};
