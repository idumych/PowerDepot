// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// Spritz Depot (https://spritzdepot.desktoponfire.com), a Haiku app catalog with its
// own package repository ("spritz-depot-<arch>"). HaikuDepotServer doesn't know that
// repository, so its packages' titles, descriptions, screenshots and icons come from
// here. Portable: no Haiku headers, tested on the host.
//
//   /repo/<arch>/current             the repository's page: every app (/app/<id>)
//                                    with its package file, the only place that
//                                    says which package an app is
//   /repo/<arch>/current/repo.info   the repository's name and identifier
//   /cicheto/<id>                    an app's "cichéto" as JSON: name, summary,
//                                    description, screenshots, categories, icon
//   /icon/<id>                       the package's own icon as a 64x64 PNG, or an
//                                    SVG letter tile when it has none
// Everything read here comes from the network: addresses are http(s) only, ids
// and package names are checked before they name a file.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "Catalog.h"

extern const char* const kSpritzBaseUrl;	// "https://spritzdepot.desktoponfire.com"

std::string SpritzListingUrl(const std::string& arch);
std::string SpritzRepoInfoUrl(const std::string& arch);
std::string SpritzCichetoUrl(const std::string& id);
std::string SpritzIconUrl(const std::string& id);

// An app's id ("io.github.idumych.powertheme"): letters, digits and ._- only, no
// leading dot, no "..", at most 128 characters. Safe as a file name and in an address.
bool SafeSpritzId(const std::string& id);

// An http or https address without spaces, control characters, quotes or
// backslashes, at most 2000 characters.
bool SafeWebUrl(const std::string& url);

// The repository page: the package name of each app it lists, by id ("powertheme" for
// io.github.idumych.powertheme, from powertheme-1.3.4-1-x86_64.hpkg). Skips entries
// whose id or file name isn't safe. False when it lists none.
bool ReadSpritzListing(const std::string& html, std::map<std::string, std::string>& packageById);

// repo.info's name and identifier ("" when missing).
void ReadSpritzRepoInfo(const std::string& text, std::string& name, std::string& identifier);

struct SpritzApp {
	std::string id, name, summary, description;
	std::string homepage;			// "" unless http(s)
	std::string project;			// the forge project its releases come from, as an
									// address ("https://github.com/idumych/power-theme"),
									// else ""
	std::string icon;				// the icon's address, "" unless http(s)
	std::string author;				// the cichéto's author's name
	// the stable channel when it follows a forge's latest release ("github-latest"
	// or "codeberg-latest", with a safe "owner/name"), else all empty
	std::string latestSource, latestRepo;
	std::string latestMatch;		// its asset pattern ("name-*-{arch}.hpkg"), may be ""
	bool latestPrerelease = false;	// prereleases count as the latest
	std::vector<std::string> categories;	// HaikuDepotServer's codes ("audio")
	std::vector<std::string> screenshots;	// http(s) addresses
};

// A cichéto (/cicheto/<id>). False with error set when it isn't one: malformed JSON,
// no or an unsafe id, no name. Texts are cut to sane lengths, and only http(s)
// addresses and lower case category codes are kept.
bool ReadSpritzCicheto(const std::string& json, SpritzApp& out, std::string& error);

// Whether data starts like a PNG or a JPEG image (what the icon may be).
bool LooksLikeBitmapImage(const std::string& data);

struct SpritzCatalog {
	std::map<std::string, SpritzApp> apps;	// by package name
	std::string repositoryName, repositoryIdentifier;	// from repo.info, may be ""
};

// Applies Spritz Depot's data to the repository packages it is about, after
// MergeCatalog (before MergeForgeApps, which sorts):
// - a package that comes from Spritz Depot's repository (entry.source is a repository
//   whose identifier or name is spritz's, or whose name starts with "spritz-depot")
//   takes Spritz's title, summary, screenshots and categories, and its description
//   unless the package's is longer (white space aside), over HaikuDepotServer's (whose data is by name only, so it
//   may be another project's) and the package kit's;
// - a package from another repository, or installed from a file, takes them only when
//   HaikuDepotServer doesn't know it and one of the package's URLs is the app's
//   homepage or forge project (SameProject): the same project, not another one that
//   only shares the name.
// Forge apps are left alone. Returns the package names it applied data to (whose
// entries may take Spritz Depot's icon).
std::set<std::string> ApplySpritz(std::vector<Entry>& catalog, const SpritzCatalog& spritz,
	const std::vector<PackageRecord>& repository);
