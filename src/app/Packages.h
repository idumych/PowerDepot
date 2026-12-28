// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// The package kit: what the system's repositories offer, what is installed, and an
// installed package's app (its icon and Deskbar entry). Also the icons Power Depot
// shows, from HaikuDepotServer's icon archive.
#pragma once

#include <Path.h>

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "Catalog.h"

class BBitmap;

struct Installed {
	std::string name, version;	// version as BPackageVersion::ToString() (or dpkg) writes it
	BPath file;		// the .hpkg (Haiku)
	BPath root;		// where its contents are mounted (Haiku)
};

// Installed package name -> version and file, for the system and home.
std::map<std::string, Installed> InstalledPackages();

// The active packages as catalog records, and the same as InstalledPackages().
void ReadInstalled(std::vector<PackageRecord>& records,
	std::map<std::string, Installed>& installed);

struct Repository {
	std::string name, identifier;
};

// Every package in the system's repository caches for this machine's architecture
// (or "any"), and the repositories themselves. uncached: the configured repositories
// without a cache yet (never refreshed). False with error set when the package kit
// couldn't list the repositories.
bool ReadRepositories(std::vector<PackageRecord>& records,
	std::vector<Repository>& repositories, std::vector<std::string>& uncached,
	std::string& error);

// HaikuDepotServer's name for this machine's architecture ("x86_64").
std::string HdsArchitecture();

struct PackageApp {
	BBitmap* icon = nullptr;
	BBitmap* smallIcon = nullptr;
	std::string name;	// the Deskbar entry's name, "" without one
	BPath launch;		// what that entry opens
};

// An installed package's app: its icon and Deskbar entry, each if found.
// Held while a package file is read (ReadPackageApp, the forge icon reader) and while
// big data is built or freed (HaikuDepotServer's and Spritz Depot's). On Haiku
// R1/beta6 and Renku the kernel has panicked in its I/O scheduler when one thread's
// read() filled a heap buffer while another thread's free() gave heap pages back
// (RenkuOS/Source#836): this keeps Power Depot from doing both at once.
std::mutex& PackageReadLock();

PackageApp ReadPackageApp(const Installed& package, float size, float smallSize);

// Sets app's icon and smallIcon from the app file at path (nullptr each when not found).
void ReadAppIcons(const char* path, float size, float smallSize, PackageApp& app);

// An icon from HaikuDepotServer's archive at size x size: the vector icon, else the
// png nearest the size. nullptr when there's none or it can't be read.
BBitmap* HdsIconBitmap(const HdsIcon& icon, float size);
