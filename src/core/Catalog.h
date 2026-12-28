// Power Depot's catalog: packages from the system's repositories, the extras
// HaikuDepotServer has for them, and apps from forge releases (PowerUp's sources),
// merged into one list, with the filters and search the window offers.
// Portable: no Haiku headers, tested on the host.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "Hds.h"

// A package as the package kit reports it, from a repository's cache or from the
// active (installed) packages.
struct PackageRecord {
	std::string name, version;		// version as BPackageVersion::ToString() writes it
	std::string summary, description;
	std::string repository;			// the repository's name ("HaikuPorts"), "" when installed
	std::string repositoryIdentifier;
	long long size = 0;				// 0 when unknown
	int priority = 0;				// the repository's: lower is preferred, as in Haiku's
									// solver (its default is 50)
	int providesApp = -1;			// provides an "app:" resolvable (has an app): 1 or 0,
									// -1 when unknown
	std::vector<std::string> urls;	// its homepage and source URLs, from its package info
	std::vector<std::string> copyrights;	// "2015 Markus Himmel", as the package lists them
	std::string vendor;				// "Haiku Project", "" when unknown (V\OS)
	std::string fileUrl;			// the package file in its repository, "" when unknown
};

struct Entry {
	enum Kind { RepositoryPackage, ForgeApp } kind = RepositoryPackage;

	std::string name;				// the package name: what pkgman installs
	std::string title;				// HDS title, else name
	std::string summary, description;
	std::string source;				// repository name, or the forge ("GitHub")
	std::string address;			// ForgeApp: the project's web address
	std::string author;				// the forge project's owner, Spritz Depot's author, else
									// the package's first copyright holder; "" when unknown
	long long date = 0;				// when the newest version came out (seconds since
									// 1970 UTC): HDS's or the forge release's; 0 when unknown
	std::string available;			// newest version offered, "" when unknown
	std::string installed;			// "" when not installed
	// available is another vendor's package than the installed one's: pkgman won't
	// update to it by name ("Nothing to do"), only from this file, downloaded
	std::string vendorChangeUrl;
	std::vector<std::string> categories;
	std::vector<HdsScreenshot> screenshots;
	double rating = -1;
	int ratingCount = 0;
	long long size = 0;
	bool desktop = false;			// an app, not a library or a tool
	bool hdsKnown = false;			// HaikuDepotServer had data for it
	int prominence = 1000;
	std::vector<std::string> urls;			// the repository package's URLs
	std::vector<std::string> installedUrls;	// the installed package's URLs

	// Haiku/Renku: pkgman's own plan leaves this update out (an installed package needs
	// the version installed), so it isn't offered: UpdateAvailable() is false
	bool held = false;
	// the newest version is only another vendor's package of the same name (it may be
	// another program): pkgman takes it only as a file, vendorChangeUrl
	bool otherVendor = false;

	bool UpdateAvailable() const;	// installed, older than available, and not held
};

// Haiku's version order, as BPackageVersion::Compare(): major.minor.micro compared
// part by part, numbers as numbers and text as text; a "~pre" release sorts before
// the release; then the revision after the last '-'; Debian's "epoch:" first. <0, 0, >0.
int CompareVersions(const std::string& a, const std::string& b);

// CompareVersions(installed, release) for a version read from a package's file name,
// which leaves Debian's epoch out ("foo_2.1_amd64.deb" of "1:2.1"): it takes the
// installed one's.
int CompareReleaseVersion(const std::string& installed, const std::string& release);

// Whether a package is an app by its name alone: not a _devel, _debuginfo, _source or
// _doc package, not lib…, not a font or a haiku system package. Only for a package
// whose provides aren't known (PackageRecord::providesApp -1) and HaikuDepotServer
// doesn't know either: the "app:" provides say it exactly.
bool LooksLikeApp(const std::string& name);

// One entry per package name. repository: every repository's packages (the same name
// in several repositories: the newest version wins; the same version, the repository
// with the lower priority number); installed: the active packages;
// hds: HaikuDepotServer's data by package name (may be empty). An entry is an app
// (desktop) when HDS says so, else when its package provides an "app:" resolvable.
// The result is sorted by title, case aside.
std::vector<Entry> MergeCatalog(const std::vector<PackageRecord>& repository,
	const std::vector<PackageRecord>& installed,
	const std::map<std::string, HdsPackage>& hds);

// Adds or replaces the forge apps (kind ForgeApp, matched by address) and keeps catalog
// sorted by title. A forge app takes over the entry with its package name only when it's
// the same project: an installed package no repository has, or a repository package one
// of whose URLs is the forge project (SameProject); it then keeps that entry's texts and
// HaikuDepotServer data when it has none of its own. Another project that only shares
// the package name keeps its own entry, and the installed package (there is one per name)
// counts for the entry it belongs to: the repository's when the installed package shares
// a URL with it and isn't the forge project, else the forge app's. The caller fills each
// forge app's installed version by package name.
// V\OS: the installed packages from dpkg-query -W -f with the fields
// ${db:Status-Status} ${Package} ${Version} ${Maintainer} ${Homepage} ${binary:Summary},
// tab-separated, a line each. Only packages whose status is "installed"; the
// maintainer (without the e-mail address) stands in for the copyright.
std::vector<PackageRecord> ReadDpkgPackages(const std::string& output);

// V\OS: a repository's package index, as apt keeps it (/var/lib/apt/lists/…_Packages:
// "Package: …" stanzas with "Version", "Description" (the summary, then the description
// on lines starting with a space), "Size", "Homepage", "Maintainer", "Section"), with
// repository as each record's repository. Libraries, debug symbols, documentation and
// development packages (by Section, or a -dbgsym name) don't provide an app; for the
// others it's unknown.
std::vector<PackageRecord> ReadAptPackages(const std::string& text, const std::string& repository);

// V\OS: from an apt Release or InRelease file, its "Origin" and "Suite" ("" when missing).
void ReadAptRelease(const std::string& text, std::string& origin, std::string& suite);

// V\OS: the Store's catalog (/system/data/store/catalog.json), standing in for
// HaikuDepotServer: the native apps (origin "native", kind "app") by package name, with
// the Store's name as the title, its summary and category (its name in lower case as
// the code), as desktop apps; the categories in the order first seen; and each app's
// icon address. False with error set on malformed JSON.
bool ReadStoreCatalog(const std::string& json, std::map<std::string, HdsPackage>& packages,
	std::vector<HdsCategory>& categories, std::map<std::string, std::string>& icons,
	std::string& error);

// V\OS: from a package's file list (/var/lib/dpkg/info/NAME.list), its app (the first
// path right inside /system/apps) and its Deskbar menu link (under
// /system/data/deskbar/menu/), each "" when it has none.
void FindDpkgApp(const std::string& list, std::string& app, std::string& link);

// Who a copyright line names: "Copyright (C) 2015-2021, Markus Himmel" -> "Markus Himmel".
// "" when it's only years.
std::string CopyrightHolder(const std::string& copyright);

void MergeForgeApps(std::vector<Entry>& catalog, const std::vector<Entry>& forgeApps);

// PowerApps last: the settings keep the number
enum class Show { Featured, Apps, AllPackages, Installed, Updates, PowerApps };

// The window's filter: what to show, a category code ("" for all) and the search
// text (every word must appear in the name, title or summary, case aside; the
// description counts too when a word is 3 letters or longer).
bool Matches(const Entry& entry, Show show, const std::string& category,
	const std::string& query);

// How well an entry that Matches() fits the search text, for sorting the results:
// 0 the name or title is the text, 1 it starts with it, 2 it contains it, 3 it
// contains every word, 4 the words are only in the summary or description. Case
// aside; an empty text is 0 for everything.
int SearchRank(const Entry& entry, const std::string& query);
