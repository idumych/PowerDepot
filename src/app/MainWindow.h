// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// Power Depot's window: the catalog's filters, the list, the detail view and the
// actions on packages (install, update, uninstall, open).
#pragma once

#include <Message.h>
#include <Messenger.h>
#include <Window.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "Catalog.h"
#include "Packages.h"
#include "Source.h"
#include "SpritzSync.h"

struct PackageData;

class BBitmap;
class BButton;
class BMenuItem;
class BPopUpMenu;
class BSplitView;
class BStringView;
class BTextControl;
class ColumnList;
class DetailView;
class EntryRow;


class MainWindow : public BWindow {
public:
	MainWindow();
	~MainWindow() override;

	bool QuitRequested() override;
	void MessageReceived(BMessage* message) override;

private:
	// A project PowerUp tracked: its latest release from the forge.
	struct ForgeApp {
		Source source;
		std::string address;
		Release release;			// empty tag until a check succeeds
		std::string error;			// the last check's
		bool checking = false;
		bool installAfterCheck = false;

		// The package name: the release's, else the project's as a package would
		// be named (lower case, no '-': "power-theme" is powertheme), so an installed
		// package still matches before the first check succeeds.
		std::string Name() const
		{
			return release.package.empty()
				? ProjectPackageName(source.Name()) : release.package;
		}
	};

	// An install or uninstall under way, or how the last one failed.
	struct Action {
		bool busy = false;
		const char* verb = "Installing";	// for the header: or "Updating", "Uninstalling"
		std::string text;			// "Installing…"
		std::string error;
		long long bytes = -1;		// a forge download: so far, -1 when not downloading
		long long total = 0;
	};

	// An installed package's app, read once per installed version, in a worker.
	struct AppInfo {
		std::string version;		// of the package app was read from
		std::string requested;		// the version being read, "" when none
		PackageApp app;
	};

	static std::string Key(const Entry& entry);

	void LoadSettings();
	void SaveSettings();
	void Merge();					// the catalog again from its parts, then the rows
	void MergeSoon();				// Merge() once the queued messages are handled
	std::vector<Entry> ForgeEntries() const;
	void RebuildRows();				// only the rows that match the filter
	bool SyncRow(EntryRow* row, const Entry& entry);
	void UpdateCategoryMenu();
	void UpdateHeader();
	void UpdateDetail();			// the detail view and the Package menu
	void UpdateEntry(const std::string& key);	// its row, the header and the detail
	void UpdateSearchSort();		// by relevance while searching
	int32 ReloadInstalled();

	const Entry* Selected() const;
	const Entry* Find(const std::string& key) const;
	ForgeApp* FindForge(const std::string& address);
	void Select(const std::string& key);

	void AskLatest(const Entry& entry);	// a Spritz Depot app's latest release
	void AddForgeApp(const char* address, bool check, bool install);
	void Check(ForgeApp& app);
	void Install(const Entry& entry);
	void Uninstall(const Entry& entry);
	void UpdateAll();
	void ApplyPlan(const BMessage& plan);	// runs a plan's pkgman with -y
	void EndPlan(const BMessage& plan, const char* error);	// canceled, failed or nothing to do
	static std::vector<std::string> PlanKeys(const BMessage& plan);
	std::string PageUrl(const Entry& entry);
	void OpenPage(const Entry& entry);
	void OpenApp(const Entry& entry);
	void MaybeNotify();			// once, when the launch's data is in

	bool CanInstall(const Entry& entry) const;
	const Entry* NameHolder(const Entry& entry) const;
	bool AppUpdate(const Entry& entry) const;
	bool SystemUpdate(const Entry& entry) const;	// Haiku/Renku: not an app's
	bool InHome(const Entry& entry) const;		// installed in ~/config/packages
	void AskRestart();
	void SyncEntryRow(const std::string& key);
	void Begin(const std::string& key, const char* verb, const char* text);
	void Finish(const std::vector<std::string>& keys, const char* error);
	void MaybeAskRestart();
	void SwapInstalled(PackageData& data);
	bool Busy(const Entry& entry) const;
	const AppInfo* App(const Entry& entry);
	BBitmap* SmallIcon(const Entry& entry);
	BBitmap* LargeIcon(const Entry& entry);
	std::string StatusText(const Entry& entry, int& kind) const;

	// the catalog and its parts
	std::vector<PackageRecord> fRepository, fInstalledRecords;
	bool fRestartPending = false;	// the haiku package was updated (Finish)
	std::set<std::string> fRestartKeys;	// a running plan's keys that update haiku
	// done actions waiting for the installed packages to be read again: key ->
	// the reload generation that shows them (ReloadInstalled)
	std::map<std::string, int32> fFinishing;
	int32 fReloadGeneration = 0;
	int32 fShownGeneration = 0;	// of the installed packages shown (MSG_RELOADED)
	std::map<std::string, Installed> fInstalled;
	std::map<std::string, HdsPackage> fHds;
	std::vector<HdsCategory> fCategories;
	std::map<std::string, HdsIcon> fHdsIcons;
	std::vector<ForgeApp> fForge;
	std::vector<Entry> fCatalog;
	std::map<std::string, size_t> fIndex;		// key -> fCatalog index
	std::map<std::string, Action> fActions;		// by key
	bool fPackagesLoaded = false;
	bool fHdsLoading = true;
	bool fRefreshing = false;
	bool fMergePending = false;
	bool fRefreshedForCache = false;	// refreshed once for a repository without a cache
	std::string fPackagesError, fRefreshError, fHdsError;
	std::string fSystemNote;		// how the last system update ended, if not well
	std::set<std::string> fSystemKeys;	// the keys of a running system update
	// Haiku/Renku: what "pkgman update" would change, so an update it refuses (one an
	// installed package's dependency holds back) isn't offered
	std::set<std::string> fSystemPlan;
	// the updates (name, version) pkgman was asked about: the plan says nothing of a
	// version that came after (a refresh), which stays offered until the next check
	std::set<std::pair<std::string, std::string>> fSystemAsked, fSystemAsking;
	bool fSystemPlanRead = false;	// fSystemPlan is pkgman's (its last check didn't fail)
	int32 fSystemCheck = 0;			// the latest check started
	bool fSystemChecking = false;
	bool fSystemCheckAgain = false;	// asked for while one ran or packages were busy
	std::string fSystemCheckError;	// why the last check got no plan from pkgman
	void CheckSystemUpdate();
	bool PlanCovers(const Entry& entry) const;	// "pkgman update" would update it
	bool PlanLeavesOut(const Entry& entry) const;

	// icons and apps, by package name
	std::map<std::string, BBitmap*> fSmallIcons, fLargeIcons;
	// icons from elsewhere than HaikuDepotServer, by Key(): preferred to HDS's by name
	std::map<std::string, HdsIcon> fEntryIcons;
	std::map<std::string, AppInfo> fApps;
	SpritzState fSpritz;			// Spritz Depot's catalog and the icons sent from it
	// Spritz Depot's apps whose forge has a newer release than its repository
	// (SpritzLatestWork.h): the latest tags by package name, the ones asked for, and
	// the repository's versions of the entries showing a newer release
	std::map<std::string, std::string> fLatestTags;
	std::set<std::string> fLatestAsked;
	std::map<std::string, std::string> fLatestRepositoryVersions;
	std::map<std::string, std::string> fNotices;	// by key: installed from the repository instead

	// filters
	::Show fShow = ::Show::Apps;
	bool fSearching = false;		// sorted by relevance, fUserColumns kept
	BMessage fUserColumns;			// the user's column state while searching
	std::string fCategory;

	// the window
	BTextControl* fSearch;
	BPopUpMenu* fShowMenu;
	BPopUpMenu* fCategoryMenu;
	ColumnList* fList;
	std::map<std::string, EntryRow*> fRows;		// by key
	DetailView* fDetail;
	BSplitView* fSplit;
	BStringView* fTitle;
	BStringView* fSubtitle;
	BButton* fUpdateAllButton;
	BMenuItem* fInstallItem;
	BMenuItem* fUninstallItem;
	BMenuItem* fOpenAppItem;
	BMenuItem* fOpenPageItem;
	BMenuItem* fUpdateAllItem;
	BMenuItem* fRemoveItem;
	BMenuItem* fRefreshItem;
	BMessenger fAddWindow;
	BMessenger fFindWindow;
	BMessenger fLogWindow;
	std::string fLog;		// what the log window shows (MSG_LOG)

	std::vector<std::string> fRemoved;	// AddressKeys of default apps the user removed
	int fLaunchChecks = 0;	// forge checks still running from launch, for the notification
	bool fHdsReceived = false;	// any HaikuDepotServer data yet: which packages are apps
	bool fNotified = false;
	std::vector<std::string> fAppQueue;	// package names whose app App() asked for
};
