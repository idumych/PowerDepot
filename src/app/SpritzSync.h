// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// Spritz Depot's catalog (src/core/Spritz.h) for the window: downloaded in a worker
// into B_USER_CACHE_DIRECTORY/PowerDepot/spritz once a day, and applied to the
// catalog with each Merge().
#pragma once

#include <Messenger.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "Spritz.h"

class BMessage;

// MSG_SPRITZ with "data": a SpritzData* the receiver owns.
struct SpritzData {
	SpritzCatalog catalog;
	std::map<std::string, std::string> icons;	// PNG or JPEG data, by package name
};

// Sends the cached catalog, then, when it's older than a day, downloads a fresh one
// (keeping the cached files when that fails) and sends that. One sync at a time.
void SpritzThread(BMessenger target);

// The window's copy.
class SpritzState {
public:
	// Takes MSG_SPRITZ's data; false when it has none.
	bool Receive(BMessage* message);

	// The app whose package is package, nullptr when there's none.
	const SpritzApp* Find(const std::string& package) const
	{
		auto it = fData.catalog.apps.find(package);
		return it != fData.catalog.apps.end() ? &it->second : nullptr;
	}

	// ApplySpritz() on catalog, then MSG_ENTRY_ICON to window for each package it
	// applied to that hasn't had its icon yet.
	void Apply(std::vector<Entry>& catalog, const std::vector<PackageRecord>& repository,
		BMessenger window);

private:
	SpritzData fData;
	std::map<std::string, std::string> fIconsSent;	// package name -> icon data sent
};
