// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "ForgeMediaWork.h"

#include <File.h>
#include <Message.h>
#include <Resources.h>
// V\OS: releases ship .debs, read with dpkg-deb (ReadPackageIcon)
#ifndef APP_VOS
#include <package/hpkg/DataReader.h>
#include <package/hpkg/NoErrorOutput.h>
#include <package/hpkg/PackageContentHandler.h>
#include <package/hpkg/PackageEntry.h>
#include <package/hpkg/PackageEntryAttribute.h>
#include <package/hpkg/PackageReader.h>
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "Catalog.h"
#include "Common.h"
#include "ForgeMedia.h"
#include "Packages.h"
#include "Run.h"
#include "Work.h"

#ifndef APP_VOS
using namespace BPackageKit;
#endif

static const long long kMaxPackageSize = 32 * 1024 * 1024;
static const size_t kMaxIconSize = 256 * 1024;

static std::mutex sLock;
static std::map<std::string, std::vector<std::string>> sScreenshots;	// by address
static std::set<std::string> sReadmeTried;		// addresses asked for this session
static std::set<std::string> sPackagesBusy;		// kept packages' names being downloaded or read

// the package reads under way, and whether the app is quitting
static std::condition_variable sReadersDone;
static int sReaders = 0;
static std::atomic<bool> sStopping{false};


static std::string
Directory()
{
	std::string cache = CacheDirectory().Path();
	std::string dir = cache + "/forge2";
	if (mkdir(dir.c_str(), 0755) == 0) {
		// first use: "forge" holds files by names no clean-up matches any more
		std::string output;
		Run({ "rm", "-rf", "--", cache + "/forge" }, output);
	}
	return dir;
}


static bool
ReadFile(const std::string& path, std::string& out)
{
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return false;
	std::ostringstream buffer;
	buffer << in.rdbuf();
	out = buffer.str();
	return true;
}


// Through path.tmp, so a failure keeps the old file.
static bool
WriteFile(const std::string& path, const std::string& data)
{
	std::string temp = path + ".tmp";
	{
		std::ofstream out(temp, std::ios::binary | std::ios::trunc);
		if (!out || !out.write(data.data(), data.size()))
			return false;
	}
	if (rename(temp.c_str(), path.c_str()) != 0) {
		unlink(temp.c_str());
		return false;
	}
	return true;
}


static bool
Fresh(const std::string& path)
{
	struct stat st;
	return stat(path.c_str(), &st) == 0 && st.st_mtime > time(nullptr) - 24 * 60 * 60;
}


static long long
FileSize(const std::string& path)
{
	struct stat st;
	return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) ? st.st_size : -1;
}


// Deletes the files in dir that start with prefix and end with suffix, but keep.
static void
DeleteOthers(const std::string& dir, const std::string& prefix, const std::string& suffix,
	const std::string& keep)
{
	DIR* d = opendir(dir.c_str());
	if (d == nullptr)
		return;
	while (dirent* e = readdir(d)) {
		std::string name = e->d_name;
		if (name != keep && name.size() > prefix.size() + suffix.size()
			&& name.compare(0, prefix.size(), prefix) == 0
			&& name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
			unlink((dir + "/" + name).c_str());
	}
	closedir(d);
}


// ── Screenshots ──

static void
SetScreenshots(BMessenger& target, const std::string& address,
	const std::vector<std::string>& urls)
{
	{
		std::lock_guard<std::mutex> lock(sLock);
		auto known = sScreenshots.find(address);
		if (known != sScreenshots.end() && known->second == urls)
			return;
		sScreenshots[address] = urls;
	}
	BMessage message(MSG_FORGE_MEDIA);
	message.AddString("address", address.c_str());
	target.SendMessage(&message);
}


static void
UpdateScreenshots(BMessenger& target, const std::string& address, const Source& source,
	bool online)
{
	std::string file = Directory() + "/" + ForgeCacheName(address) + ".screenshots";
	std::string text;
	if (ReadFile(file, text))
		SetScreenshots(target, address, ReadUrlList(text));
	if (!online || Fresh(file))
		return;
	{
		// once a session at most, also when it failed: GitHub allows 60 requests
		// an hour without a token, shared with the release checks
		std::lock_guard<std::mutex> lock(sLock);
		if (!sReadmeTried.insert(address).second)
			return;
	}
	std::vector<std::string> options = { "-A", kUserAgent, "-sSL", "--max-time", "30",
		"--max-filesize", "1000000", "-w", "\n%{http_code}" };
	if (source.kind == Source::GitHub)
		options.insert(options.end(), { "-H", "Accept: application/vnd.github.raw" });
	std::string readme;
	if (Run(Curl(ReadmeUrl(source), options), readme) != 0)
		return;
	int code = TakeHttpCode(readme);
	if (code == 404)
		readme.clear();		// no README: no screenshots, asked again tomorrow
	else if (code != 200)
		return;				// refused (GitHub's limit): asked again next time
	std::vector<std::string> urls = ReadmeImages(readme, source,
		source.base.compare(0, 7, "http://") == 0);
	WriteFile(file, WriteUrlList(urls));
	SetScreenshots(target, address, urls);
}


std::vector<HdsScreenshot>
ForgeScreenshots(const std::string& address)
{
	std::vector<HdsScreenshot> screenshots;
	std::lock_guard<std::mutex> lock(sLock);
	auto known = sScreenshots.find(address);
	if (known != sScreenshots.end()) {
		for (const std::string& url : known->second) {
			HdsScreenshot shot;
			shot.code = url;
			screenshots.push_back(shot);
		}
	}
	return screenshots;
}


// ── The icon ──

static bool
IsHvif(const std::string& data)
{
	return data.size() > 4 && data.compare(0, 4, "ncif") == 0;
}


// The app icon in an app file's resources, "" when it has none.
static std::string
ResourceIcon(BFile& file)
{
	BResources resources;
	size_t size = 0;
	const void* data = nullptr;
	if (resources.SetTo(&file) == B_OK)
		data = resources.LoadResource('VICN', "BEOS:ICON", &size);
	std::string icon;
	if (data != nullptr && size <= kMaxIconSize)
		icon.assign((const char*)data, size);
	return IsHvif(icon) ? icon : "";
}

#ifndef APP_VOS

static bool
ReadData(BHPKG::BPackageReader& reader, BHPKG::BPackageData& data, size_t max,
	std::string& out)
{
	if (data.Size() > max)
		return false;
	if (data.IsEncodedInline()) {
		out.assign((const char*)data.InlineData(), data.Size());
		return true;
	}
	out.resize(data.Size());
	if (reader.HeapReader() == nullptr
		|| reader.HeapReader()->ReadData(data.Offset(), &out[0], data.Size()) != B_OK) {
		out.clear();
		return false;
	}
	return true;
}


static std::string
EntryPath(const BHPKG::BPackageEntry* entry)
{
	std::string path = entry->Name();
	for (const BHPKG::BPackageEntry* p = entry->Parent(); p != nullptr; p = p->Parent())
		path = std::string(p->Name()) + "/" + path;
	return path;
}


// The app's icon: a file's BEOS:ICON attribute, preferring one in apps/; and the
// first file right in apps/, whose resources hold the icon when no file has the
// attribute (a package made where files have no attributes).
class IconScanner : public BHPKG::BPackageContentHandler {
public:
	IconScanner(BHPKG::BPackageReader& reader) : fReader(reader) {}

	BHPKG::BPackageReader& fReader;
	std::string fIcon, fIconPath;
	std::string fApp;
	BHPKG::BPackageData fAppData;

	status_t HandleEntry(BHPKG::BPackageEntry* entry) override
	{
		if (fApp.empty() && S_ISREG(entry->Mode())) {
			std::string path = EntryPath(entry);
			if (path.compare(0, 5, "apps/") == 0 && path.find('/', 5) == std::string::npos) {
				fApp = path;
				fAppData = entry->Data();
			}
		}
		return B_OK;
	}
	status_t HandleEntryDone(BHPKG::BPackageEntry*) override { return B_OK; }
	status_t HandlePackageAttribute(const BHPKG::BPackageInfoAttributeValue&) override
	{
		return B_OK;
	}
	void HandleErrorOccurred() override {}

	status_t HandleEntryAttribute(BHPKG::BPackageEntry* entry,
		BHPKG::BPackageEntryAttribute* attribute) override
	{
		if (!S_ISREG(entry->Mode()) || strcmp(attribute->Name(), "BEOS:ICON") != 0)
			return B_OK;
		std::string path = EntryPath(entry);
		bool app = path.compare(0, 5, "apps/") == 0;
		if (!fIcon.empty() && (!app || fIconPath.compare(0, 5, "apps/") == 0))
			return B_OK;
		std::string data;
		if (ReadData(fReader, attribute->Data(), kMaxIconSize, data) && IsHvif(data)) {
			fIcon = data;
			fIconPath = path;
		}
		return B_OK;
	}
};


// The HVIF icon of the app in the package at path, "" when it has none.
static std::string
ReadPackageIcon(const std::string& path, const std::string& dir)
{
	std::lock_guard<std::mutex> reading(PackageReadLock());
	BHPKG::BNoErrorOutput quiet;
	BHPKG::BPackageReader reader(&quiet);
	IconScanner scanner(reader);
	if (reader.Init(path.c_str()) != B_OK || reader.ParseContent(&scanner) != B_OK)
		return "";
	if (!scanner.fIcon.empty() || scanner.fApp.empty()
		|| scanner.fAppData.IsEncodedInline()
		|| scanner.fAppData.Size() > (uint64)kMaxPackageSize
		|| reader.HeapReader() == nullptr)
		return scanner.fIcon;

	// the app's resources: the file copied out, then read with BResources
	std::string temp = dir + "/app.tmp", icon;
	{
		BFile file(temp.c_str(), B_READ_WRITE | B_CREATE_FILE | B_ERASE_FILE);
		if (file.InitCheck() == B_OK
			&& reader.HeapReader()->ReadDataToOutput(scanner.fAppData.Offset(),
				scanner.fAppData.Size(), &file) == B_OK)
			icon = ResourceIcon(file);
	}
	unlink(temp.c_str());
	return icon;
}

#else

// The HVIF icon of the app in the .deb at path: the resources of its first file right
// in system/apps (dpkg keeps no attributes), "" when it has none.
static std::string
ReadPackageIcon(const std::string& path, const std::string& dir)
{
	// one at a time: every read unpacks into the same deb.tmp (a lock of its own: the
	// Renku bug PackageReadLock is for doesn't apply here, and dpkg-deb takes seconds)
	static std::mutex sDebLock;
	std::lock_guard<std::mutex> reading(sDebLock);
	std::string temp = dir + "/deb.tmp", output, icon;
	// a small .deb can unpack to gigabytes (zeros compress well): sizes are listed
	// first (tar -tv: the 3rd column) and over 64 MB in all isn't unpacked
	if (Run({ "dpkg-deb", "-c", path }, output) != 0)
		return icon;
	long long total = 0;
	std::istringstream lines(output);
	std::string line;
	while (std::getline(lines, line)) {
		std::istringstream fields(line);
		std::string mode, owner;
		long long size = 0;
		if (fields >> mode >> owner >> size)
			total += size;
	}
	if (total > 64LL * 1024 * 1024)
		return icon;
	Run({ "rm", "-rf", temp }, output);
	if (Run({ "dpkg-deb", "-x", path, temp }, output) == 0) {
		std::string apps = temp + "/system/apps";
		if (DIR* list = opendir(apps.c_str())) {
			while (dirent* entry = readdir(list)) {
				std::string file = apps + "/" + entry->d_name;
				struct stat st;
				if (lstat(file.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
					continue;
				BFile app(file.c_str(), B_READ_ONLY);
				icon = ResourceIcon(app);
				break;
			}
			closedir(list);
		}
	}
	Run({ "rm", "-rf", temp }, output);
	return icon;
}

#endif	// APP_VOS


static void
SendIcon(BMessenger& target, const std::string& address, const std::string& hvif)
{
	if (hvif.empty())
		return;
	BMessage message(MSG_ENTRY_ICON);
	message.AddString("key", address.c_str());
	message.AddData("hvif", B_RAW_TYPE, hvif.data(), hvif.size());
	target.SendMessage(&message);
}


static bool
InstalledAtLeast(const Release& release)
{
	// read at most once a minute: it reads every installed package's info
	static std::mutex sInstalledLock;
	static std::map<std::string, Installed> sInstalled;
	static time_t sRead = 0;
	std::lock_guard<std::mutex> lock(sInstalledLock);
	if (time(nullptr) - sRead > 60) {
		// built and freed: not while a package is read (see PackageReadLock)
		std::lock_guard<std::mutex> heavy(PackageReadLock());
		sInstalled = InstalledPackages();
		sRead = time(nullptr);
	}
	// that version or a newer one (built locally, say): its own icon shows
	auto installed = sInstalled.find(release.package);
	return installed != sInstalled.end() && CompareReleaseVersion(
		installed->second.version, release.version) >= 0;
}


// Sends the release's cached icon; else, when online, reads it from the release's
// package. True when the cache had it.
static bool
UpdateIcon(BMessenger& target, const std::string& address, const Release& release,
	bool online)
{
	if (release.assetName.empty() || !SafeFileName(release.assetName)
		|| release.package.empty())
		return false;
	std::string dir = Directory();
	std::string name = ForgeCacheName(address);
	// '@' is in neither name: one project's files can't look like another's
	std::string iconName = name + "@" + release.assetName + "@"
		+ std::to_string(release.size) + ".hvif";
	std::string iconFile = dir + "/" + iconName;
	std::string packageName = name + "@" + release.assetName;
	std::string hvif;
	if (ReadFile(iconFile, hvif)) {
		SendIcon(target, address, hvif);	// empty: the package has no icon
		return true;
	}
	if (!online || release.size > kMaxPackageSize || sStopping)
		return false;
	if (InstalledAtLeast(release))
		return false;		// the installed package's icon shows
	{
		std::lock_guard<std::mutex> lock(sLock);
		if (sStopping || !sPackagesBusy.insert(packageName).second)
			return false;
	}

	std::string package = dir + "/" + packageName;
	bool have = release.size > 0 && FileSize(package) == release.size;
	if (!have) {
		std::string temp = package + ".tmp", output;
		int status = Run(Curl(release.assetUrl, { "-A", kUserAgent, "-fsSL", "--max-time",
			"300", "--max-filesize", std::to_string(kMaxPackageSize), "-o", temp }), output);
		long long size = FileSize(temp);
		have = status == 0 && size > 0 && (release.size == 0 || size == release.size)
			&& rename(temp.c_str(), package.c_str()) == 0;
		if (!have)
			unlink(temp.c_str());
	}
	// counted only while reading: quitting waits for readers, not for a download
	bool reading = false;
	if (have) {
		std::lock_guard<std::mutex> lock(sLock);
		reading = !sStopping;
		sReaders += reading;
	}
	if (reading) {
		hvif = ReadPackageIcon(package, dir);
		{
			std::lock_guard<std::mutex> lock(sLock);
			sReaders--;
			sReadersDone.notify_all();
		}
		// kept for an install (TakeForgePackage) when its size can be checked
		if (release.size == 0)
			unlink(package.c_str());
		if (WriteFile(iconFile, hvif)) {
			DeleteOthers(dir, name + "@", ".hvif", iconName);
			DeleteOthers(dir, name + "@" + release.package + "-", ".hpkg", packageName);
			DeleteOthers(dir, name + "@" + release.package + "_", ".deb", packageName);
			// downloads cut short by quitting
			DeleteOthers(dir, name + "@", ".tmp", "");
		}
		SendIcon(target, address, hvif);
	}

	std::lock_guard<std::mutex> lock(sLock);
	sPackagesBusy.erase(packageName);
	return false;
}


void
ForgeMediaThread(BMessenger target, std::string address, Source source, Release release,
	bool online)
{
	bool cached = UpdateIcon(target, address, release, false);
	UpdateScreenshots(target, address, source, online);
	if (online && !cached)
		UpdateIcon(target, address, release, true);
}


bool
TakeForgePackage(const std::string& address, const Release& release, const std::string& file)
{
	if (release.size <= 0 || !SafeFileName(release.assetName))
		return false;
	// only the package this project's release was read from (UpdateIcon)
	std::string packageName = ForgeCacheName(address) + "@" + release.assetName;
	std::lock_guard<std::mutex> lock(sLock);
	if (sPackagesBusy.count(packageName) != 0)
		return false;
	std::string package = Directory() + "/" + packageName;
	if (FileSize(package) != release.size || rename(package.c_str(), file.c_str()) != 0)
		return false;
	// rename keeps the download's time: EmptyInstallDirectory goes by it
	utimes(file.c_str(), nullptr);
	return true;
}


void
StopForgeMedia()
{
	std::unique_lock<std::mutex> lock(sLock);
	sStopping = true;
	sReadersDone.wait_for(lock, std::chrono::seconds(10), [] { return sReaders == 0; });
}
