// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// V\OS: Packages.h from dpkg instead of the package kit. Only the apps are read
// (packages with a file in /system/apps), not every Debian package, and V\OS itself
// (the "vos" package, which holds the system's own apps) is left out. There are no
// repositories: on V\OS Power Depot installs apps from forge releases only.

#include "Packages.h"

#include <AppFileInfo.h>
#include <Bitmap.h>
#include <Entry.h>
#include <File.h>
#include <Path.h>

#include <fstream>
#include <sstream>

#include "Run.h"
#include "Source.h"


static std::string
FileList(const std::string& package)
{
	// Multi-Arch packages name the list after the arch too
	for (const char* suffix : { ".list", ":amd64.list", ":arm64.list" }) {
		std::ifstream in("/var/lib/dpkg/info/" + package + suffix);
		if (in) {
			std::ostringstream text;
			text << in.rdbuf();
			return text.str();
		}
	}
	return "";
}


void
ReadInstalled(std::vector<PackageRecord>& records, std::map<std::string, Installed>& installed)
{
	records.clear();
	installed.clear();
	std::string output;
	if (Run({ "dpkg-query", "-W", "-f", "${db:Status-Status}\t${Package}\t${Version}\t"
			"${Maintainer}\t${Homepage}\t${binary:Summary}\n" }, output) != 0)
		return;
	for (PackageRecord& record : ReadDpkgPackages(output)) {
		std::string app, link;
		FindDpkgApp(FileList(record.name), app, link);
		if (app.empty() || record.name == "vos")
			continue;
		record.providesApp = 1;
		Installed& entry = installed[record.name];
		entry.name = record.name;
		entry.version = record.version;
		records.push_back(std::move(record));
	}
}


std::map<std::string, Installed>
InstalledPackages()
{
	std::vector<PackageRecord> records;
	std::map<std::string, Installed> installed;
	ReadInstalled(records, installed);
	return installed;
}


std::string
HdsArchitecture()
{
	return POWERUP_ARCH;
}


bool
ReadRepositories(std::vector<PackageRecord>& records, std::vector<Repository>& repositories,
	std::vector<std::string>& uncached, std::string& error)
{
	records.clear();
	repositories.clear();
	uncached.clear();
	return true;
}


PackageApp
ReadPackageApp(const Installed& package, float size, float smallSize)
{
	PackageApp app;
	std::string path, link;
	FindDpkgApp(FileList(package.name), path, link);
	if (!link.empty()) {
		app.name = link.substr(link.rfind('/') + 1);
		BEntry entry(link.c_str(), true);
		entry.GetPath(&app.launch);
	}
	if (path.empty())
		return app;
	BFile file(path.c_str(), B_READ_ONLY);
	BAppFileInfo info(&file);
	auto read = [&](float edge) {
		BBitmap* icon = new BBitmap(BRect(0, 0, edge - 1, edge - 1), B_RGBA32);
		if (info.InitCheck() != B_OK || info.GetIcon(icon, (icon_size)edge) != B_OK) {
			delete icon;
			icon = nullptr;
		}
		return icon;
	};
	app.icon = read(size);
	app.smallIcon = read(smallSize);
	return app;
}
