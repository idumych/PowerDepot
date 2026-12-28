// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// What the window, the detail view, the forge windows and the worker threads share:
// message codes and a few small drawing and formatting helpers.
#pragma once

#include <InterfaceDefs.h>
#include <Path.h>
#include <SupportDefs.h>

#include <string>

class BBitmap;
class BView;
struct Source;

enum {
	// menus and buttons
	MSG_ADD_WINDOW = 'addw',
	MSG_FIND_WINDOW = 'find',
	MSG_ADD = 'add ',
	MSG_REMOVE = 'remv',
	MSG_INSTALL = 'inst',
	MSG_UNINSTALL = 'unin',
	MSG_UPDATE_ALL = 'upal',
	MSG_REFRESH = 'rfsh',
	MSG_OPEN_PAGE = 'open',
	MSG_OPEN_APP = 'opap',
	MSG_SELECTED = 'slct',
	MSG_INVOKE = 'invk',
	MSG_SEARCH_CHANGED = 'qchg',
	MSG_SHOW = 'show',
	MSG_CATEGORY = 'catg',

	// from the worker threads
	MSG_CHECKED = 'chkd',		// a forge's latest release
	MSG_PROGRESS = 'prog',		// a forge download's progress
	MSG_INSTALLED = 'insd',		// a forge install finished
	MSG_PKGMAN_DONE = 'pkgd',	// a pkgman install or uninstall finished
	MSG_PACKAGES = 'pkgs',		// the package kit's packages (PackageData*)
	MSG_RELOADED = 'rlod',		// the installed packages again (PackageData*, "generation")
	MSG_HDS = 'hdsd',			// HaikuDepotServer's data (HdsData*)
	MSG_REFRESHED = 'rfsd',		// pkgman refresh finished
	MSG_SCREENSHOT = 'shot',	// a screenshot is in the cache
	MSG_PACKAGE_APP = 'papp',	// an installed package's app (PackageApp*)
	MSG_PLAN = 'plan',			// what pkgman would do (Work.h: PlanThread)
	MSG_PLAN_CONFIRMED = 'plok',	// the user said yes to it (PlanWindow.h)
	MSG_PLAN_CANCELED = 'plno',	// or didn't
	// an entry's own icon, from elsewhere than HaikuDepotServer (Spritz Depot, a
	// forge release): "key" (MainWindow::Key) and "hvif", or "png" (any size)
	MSG_ENTRY_ICON = 'eicn',
	MSG_SPRITZ = 'sprz',		// Spritz Depot's catalog (SpritzSync.h: SpritzData*)
	MSG_FORGE_MEDIA = 'fmed',	// a forge app's screenshots (ForgeMediaWork.h)
	// a Spritz Depot app's latest release, and an install from Spritz Depot's
	// repository instead of it (SpritzLatestWork.h)
	MSG_SPRITZ_LATEST = 'sprl',
	MSG_SPRITZ_FALLBACK = 'sprf',
	MSG_MERGE = 'mrge',			// MainWindow::MergeSoon()
	MSG_LOG = 'logt',			// "text" for the log: a command and its output as it comes
	MSG_SHOW_LOG = 'slog',

	// the forge windows
	MSG_ADDRESS_CHANGED = 'adch',
	MSG_LOOKUP = 'look',
	MSG_SEARCH = 'srch',
	MSG_SEARCHED = 'srcd',
	MSG_RESULT_SELECTED = 'rsel',

	// the detail view's screenshot buttons
	MSG_SHOT_PREVIOUS = 'shpv',
	MSG_SHOT_NEXT = 'shnx',
};

// What curl sends as its user agent: the app's name.
extern const char* const kUserAgent;

// B_USER_CACHE_DIRECTORY/PowerDepot, created when missing.
BPath CacheDirectory();

// B_USER_SETTINGS_DIRECTORY/name ("PowerDepot", "PowerUp").
BPath SettingsPath(const char* name = "PowerDepot");

// n "m" widths of the plain font, for column widths.
float Em(float n);

// The plain font's size / 12: sizes are given for a 12 point font.
float Unit();

std::string Megabytes(long long bytes);

// 2431 -> "2,431".
std::string Thousands(long long n);

// "GitHub", "GitLab", "Codeberg" or "Forgejo".
std::string ForgeName(const Source& source);

// color, darkened or lightened until it stands out from background: Haiku's own
// green and red are too light to read on a light list, a theme's may already be dark.
rgb_color Readable(rgb_color color, rgb_color background);

// Haiku's icon for programs, at the list's icon size; owned here.
BBitmap* GenericIcon();

// PowerUp's tile with a name's first letter, for apps without an icon.
void DrawLetterTile(BView* view, BRect box, const std::string& name);

// Opens a web address (http or https, nothing else) in the preferred browser.
void OpenUrl(const std::string& url);
