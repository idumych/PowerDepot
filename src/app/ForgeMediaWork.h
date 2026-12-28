// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// A forge app's icon and screenshots before it's installed: the icon read from its
// release's package (downloaded once per release), the screenshots found in its
// project's README (asked for once a day). Both are kept in
// B_USER_CACHE_DIRECTORY/PowerDepot/forge, so the next start shows them at once.
#pragma once

#include <Messenger.h>

#include <string>
#include <vector>

#include "Hds.h"
#include "Source.h"

// Sends what's cached for the forge app at address: MSG_ENTRY_ICON ("key" address,
// "hvif") for release's icon, MSG_FORGE_MEDIA ("address") when its screenshots are
// first known. With online (after a successful check), it also reads the README
// when its cached copy is a day old, and, unless the release's version (or a newer
// one) is installed, downloads the release's package (https only unless the forge
// is http, at most 32 MB) to read the app's icon from it, once per release.
void ForgeMediaThread(BMessenger target, std::string address, Source source,
	Release release, bool online);

// The screenshots found for the forge app at address, as HdsScreenshot codes (their
// addresses); empty when there are none or they aren't known yet.
std::vector<HdsScreenshot> ForgeScreenshots(const std::string& address);

// When ForgeMediaThread kept release's package for the forge app at address and it
// still has the release's size, moves it to file (for an install) and returns true.
bool TakeForgePackage(const std::string& address, const Release& release,
	const std::string& file);

// Waits for the package reads under way (each finishes the package it reads), before
// quitting: see StopPackageApps().
void StopForgeMedia();
