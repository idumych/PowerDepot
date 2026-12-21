// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// Work off the window thread: curl downloads, reading the package kit, syncing
// HaikuDepotServer's data, screenshots, forge checks and searches, and pkgman.
// Each thread function answers with a message to target (codes in Common.h).
#pragma once

#include <Messenger.h>

#include <map>
#include <string>
#include <vector>

#include "Catalog.h"
#include "Hds.h"
#include "Packages.h"
#include "Search.h"
#include "Source.h"

// GETs url with curl into body. Returns the HTTP status, or 0 with error set when
// curl couldn't run or reach the server. GitHub's limit for requests without a token
// (60 an hour) is told apart from other refusals.
int Fetch(const std::string& url, const char* seconds, std::string& body, std::string& error);

// Downloads url into file (through file.tmp, so a failure keeps the old file).
bool Download(const std::string& url, const std::string& file, const char* seconds,
	std::string& error, const char* maxSize = "100M");

// MSG_PACKAGES with "data": a PackageData* the receiver owns.
struct PackageData {
	std::vector<PackageRecord> repository, installed;
	std::map<std::string, Installed> installedFiles;
	std::vector<Repository> repositories;
	std::vector<std::string> uncached;	// configured repositories never refreshed
	std::string error;
};

// MSG_HDS with "data": an HdsData* the receiver owns.
struct HdsData {
	std::map<std::string, HdsPackage> packages;
	std::vector<HdsCategory> categories;
	std::map<std::string, HdsIcon> icons;
	std::string error;		// short, for the window's subtitle
	bool more = false;		// a fresher copy is being downloaded
};

// Reads the repositories and the installed packages (after "pkgman refresh" when
// refresh is set: MSG_REFRESHED, with "error" when it failed). Then, when hds is
// set, syncs HaikuDepotServer's data: the cached copy at once, then a fresh one for
// files older than a day.
void PackagesThread(BMessenger target, bool refresh, bool hds);

// Reads each installed package's app (icons at size and smallSize, Deskbar entry):
// a MSG_PACKAGE_APP per package with "name", "version" and "app", a PackageApp* the
// receiver owns. Parsing an .hpkg takes long for big packages: never on a window.
void PackageAppsThread(BMessenger target,
	std::vector<std::pair<std::string, Installed>> packages, float size, float smallSize);

// Stops the package readers and waits for them (each finishes the package it reads),
// before quitting. (Seen once in testing on Haiku R1/beta6: a kernel panic in the
// I/O scheduler after the app was killed while a reader was in a read.)
void StopPackageApps();

// MSG_SCREENSHOT with "code" and "path", or "error": the screenshot scaled to fit
// width x height, downloaded into the cache unless it's there already.
void ScreenshotThread(BMessenger target, std::string code, int width, int height);

// MSG_CHECKED with "address" and the latest release ("tag", "page", "asset", "url",
// "size") or "error". known: the release seen before (empty when none); when the
// release page's redirect still names its tag, it's the answer, without the forge's
// rate-limited API.
void CheckThread(BMessenger target, std::string address, Source source, Release known);

// MSG_SEARCHED with "generation", "forge", "project" messages and maybe "error".
void SearchThread(BMessenger target, int32 generation, SearchRequest request);

// What pkgman would do, without doing it: run holds "argv" (pkgman's arguments
// without -y, e.g. "uninstall", "yatzy"), the window's "key"s and whatever else the
// window needs back. Answers run as MSG_PLAN with the plan added ("kind" int32 as
// PkgmanChange::Kind, "package", "version", "newVersion" per change; none for
// "Nothing to do.") or "error".
void PlanThread(BMessenger target, BMessage run);

// Adds release.others and othersRead to message ("other", "otherUrl", "otherSize",
// "othersRead"), and reads them back, for the messages a release travels in.
void AddReleaseOthers(BMessage& message, const Release& release);
void ReadReleaseOthers(const BMessage& message, Release& release);

// Downloads a forge release's package (MSG_PROGRESS with "key" and "bytes"), and the
// release's other packages it needs (NeededPackages: xine's xine_lib), then answers
// like PlanThread with "argv" {"install", file…} and a "file" for each added to run,
// or MSG_INSTALLED ("key", "error") when a download failed. The window installs the
// files with PkgmanThread, which deletes them.
void ForgeInstallThread(BMessenger target, BMessage run, Release release);

// Runs pkgman (argv without "pkgman") for keys: MSG_PKGMAN_DONE with every "key" and
// "error" when it failed; then deletes removeFiles. One pkgman at a time.
void PkgmanThread(BMessenger target, std::vector<std::string> argv,
	std::vector<std::string> keys, std::vector<std::string> removeFiles = {});
