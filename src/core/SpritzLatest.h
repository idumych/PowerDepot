// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// Spritz Depot's catalog shows a forge's latest release for an app whose cichéto
// follows one ("source": "github-latest" or "codeberg-latest"), but its package
// repository, which pkgman installs from, holds its own copies and is rebuilt now and
// then: right after a release it still serves the version before. This finds the
// forge's latest tag without the forge's rate-limited API (the web page's redirect,
// or the releases feed for an app that takes prereleases), tells when it's newer than
// the repository's package, and names the one API call that lists its files.
// Portable: no Haiku headers, tested on the host.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "Catalog.h"
#include "Source.h"

struct SpritzApp;

// The forge a cichéto's stable channel follows: github.com or codeberg.org and its
// "owner/name". False for any other channel (a pinned one, for example).
bool SpritzLatestSource(const SpritzApp& app, Source& out);

// The address that redirects to the latest release's page (…/releases/tag/<tag>):
// GitHub answers 302, Forgejo 303. Prereleases are skipped.
std::string LatestReleasePageUrl(const Source& source);

// The releases feed, newest first, prereleases included: GitHub's Atom, Forgejo's RSS.
std::string ReleaseFeedUrl(const Source& source);

// The release's JSON for one tag (the forge's API: GitHub counts it against its limit).
std::string ReleaseByTagApiUrl(const Source& source, const std::string& tag);

// The tag in a release page's address ("https://github.com/o/n/releases/tag/v1.2"
// -> "v1.2", %XX decoded), or "" when it isn't one or the tag has characters other
// than letters, digits and ._+~-.
std::string TagFromReleaseUrl(const std::string& url);

// The first release's tag in a releases feed (Atom <entry> or RSS <item>), or "".
std::string TagFromFeed(const std::string& xml);

// A tag as a package version: "v0.3.2" -> "0.3.2". Numbers separated by dots, at
// most one "~prerelease" after them; "" for anything else ("1.0-beta", "nightly").
std::string TagVersion(const std::string& tag);

// Whether the version from a tag is clearly newer than a repository package's
// version: greater than its major.minor.micro, its prerelease and revision aside
// ("0.3.2" is newer than "0.3.1-1", "0.3.1" and "1.3.0" aren't newer than "0.3.1-1"
// and "1.3.0~2026-6"). False when either is empty.
bool NewerThanRepository(const std::string& tagVersion, const std::string& repositoryVersion);

// A cichéto's "match" ("name-*-{arch}.hpkg") with {arch} filled in.
std::string MatchPattern(const std::string& match, const std::string& arch);

// Whether name fits pattern, where '*' stands for any run of characters.
bool MatchesPattern(const std::string& name, const std::string& pattern);

// For each entry from Spritz Depot's repository (entry.source "Spritz Depot", as
// ApplySpritz leaves it) whose package has a tag version newer than the version
// available (NewerThanRepository): available becomes the tag's version. Returns the
// repository's versions of the entries it changed, by package name.
std::map<std::string, std::string> ApplySpritzLatest(std::vector<Entry>& catalog,
	const std::map<std::string, std::string>& tagVersionByPackage);
