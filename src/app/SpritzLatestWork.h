// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// Spritz Depot's repository behind its catalog (src/core/SpritzLatest.h), for the
// window: the forge's latest tag of an app, checked in one background thread (one
// request at a time, never the forge's API) and kept for 6 hours in
// B_USER_CACHE_DIRECTORY/PowerDepot/spritz/<id>.latest; and an install from the
// release when it's newer than the repository's package.
//
// For tests, POWERDEPOT_TEST_FORGE=http://host:port sends every check and release
// read to a Forgejo-like server there (tools/fake-forge.py) instead of the forge the
// cichéto names.
#pragma once

#include <Message.h>
#include <Messenger.h>

#include <string>

#include "Source.h"
#include "Spritz.h"

// The forge an app's cichéto follows, as SpritzLatestSource(), or the test server.
bool SpritzLatestForge(const SpritzApp& app, Source& out);

// Queues a check of the latest tag of app (the package named package): MSG_SPRITZ_LATEST
// with "package" and "tag" ("" when there's none or the forge couldn't be asked).
// Answers from the cache when it's less than 6 hours old.
void CheckSpritzLatest(BMessenger target, const std::string& package, const SpritzApp& app);

struct SpritzReleaseInstall {
	Source source;
	std::string tag;
	std::string match;				// the cichéto's pattern, {arch} not filled in yet
	std::string package;			// the repository package's name
	std::string repositoryVersion;	// the repository package's version
};

// Reads the release of request.tag with one API call and installs its package like
// ForgeInstallThread() (run as Install() makes it for that). The package must fit the
// cichéto's pattern, have the repository package's name and be newer than its version.
// Otherwise, or when the forge refuses (its rate limit), it installs the repository's
// package instead, like PlanThread() with run's "verb" and the name, after a
// MSG_SPRITZ_FALLBACK with "key" and "notice" saying why.
void SpritzReleaseInstallThread(BMessenger target, BMessage run, SpritzReleaseInstall request);
