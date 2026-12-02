// Copyright 2026, Ian Dumych.
// SPDX-License-Identifier: MIT

#include "SpritzSync.h"

#include <Message.h>

#include <mutex>
#include <thread>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "Common.h"
#include "Packages.h"
#include "Run.h"


// what a download may weigh: a cichéto, the repository page and an icon
static const long kMaxCicheto = 256 * 1024;
static const long kMaxListing = 4 * 1024 * 1024;
static const long kMaxRepoInfo = 16 * 1024;
static const long kMaxIcon = 1024 * 1024;

static const time_t kDay = 24 * 60 * 60;


static bool
ReadSmallFile(const std::string& path, long max, std::string& out)
{
	out.clear();
	FILE* file = fopen(path.c_str(), "rb");
	if (file == nullptr)
		return false;
	char buffer[16384];
	size_t n;
	while ((n = fread(buffer, 1, sizeof(buffer), file)) > 0 && (long)out.size() <= max)
		out.append(buffer, n);
	fclose(file);
	return (long)out.size() <= max;
}


static bool
Exists(const std::string& path)
{
	struct stat st;
	return stat(path.c_str(), &st) == 0;
}


static bool
Fresh(const std::string& path)
{
	struct stat st;
	return stat(path.c_str(), &st) == 0 && st.st_mtime > time(nullptr) - kDay;
}


struct SpritzFiles {
	std::string dir, arch;

	std::string Listing() const { return dir + "/repo-" + arch + ".html"; }
	std::string RepoInfo() const { return dir + "/repo-" + arch + ".info"; }
	// ids passed SafeSpritzId
	std::string Cicheto(const std::string& id) const { return dir + "/" + id + ".json"; }
	std::string Icon(const std::string& id) const { return dir + "/" + id + ".icon"; }
	std::string NoIcon(const std::string& id) const { return dir + "/" + id + ".noicon"; }
};


typedef std::vector<std::pair<std::string, std::string>> DownloadList;	// url, file


// Downloads each url into its file with one curl (one connection for all), through
// file.tmp: a file is replaced only when the download is at most maxBytes and valid
// says it's good, so a failure keeps the old one. Only https. Returns how many it got.
template<typename Valid>
static int
DownloadAll(const DownloadList& list, long maxBytes, Valid valid)
{
	if (list.empty())
		return 0;
	std::string config, output;
	for (const auto& item : list) {
		if (item.first.compare(0, 8, "https://") != 0 || !SafeWebUrl(item.first))
			continue;
		std::string file = item.second + ".tmp", quoted;
		for (char c : file) {
			if (c == '"' || c == '\\')
				quoted += '\\';
			quoted += c;
		}
		config += "url = \"" + item.first + "\"\noutput = \"" + quoted + "\"\n";
	}
	char max[32];
	snprintf(max, sizeof(max), "%ld", maxBytes);
	Run({ "curl", "-g", "-sS", "-f", "-L", "--max-time", "60", "--max-filesize", max,
		"-A", kUserAgent, "--proto", "=https", "--proto-redir", "=https", "-K", "-" },
		output, config);
	int got = 0;
	for (const auto& item : list) {
		std::string temp = item.second + ".tmp", data;
		if (Exists(temp) && ReadSmallFile(temp, maxBytes, data) && valid(data)
			&& rename(temp.c_str(), item.second.c_str()) == 0)
			got++;
		else
			unlink(temp.c_str());
	}
	return got;
}


// One address from a cichéto (http allowed, as the cichéto says) into file, when it's
// an image of at most kMaxIcon bytes.
static bool
DownloadImage(const std::string& url, const std::string& file)
{
	if (!SafeWebUrl(url))
		return false;
	const char* proto = url.compare(0, 8, "https://") == 0 ? "=https" : "=http,https";
	std::string temp = file + ".tmp", output, data;
	char max[32];
	snprintf(max, sizeof(max), "%ld", kMaxIcon);
	int status = Run({ "curl", "-g", "-sS", "-f", "-L", "--max-time", "60",
		"--max-filesize", max, "-A", kUserAgent, "--proto", proto, "--proto-redir", proto,
		"-o", temp, url }, output);
	if (status == 0 && ReadSmallFile(temp, kMaxIcon, data) && LooksLikeBitmapImage(data)
		&& rename(temp.c_str(), file.c_str()) == 0)
		return true;
	unlink(temp.c_str());
	return false;
}


static std::map<std::string, std::string>
Listed(const SpritzFiles& files)
{
	std::map<std::string, std::string> packageById;
	std::string html;
	if (ReadSmallFile(files.Listing(), kMaxListing, html))
		ReadSpritzListing(html, packageById);
	return packageById;
}


static SpritzData*
LoadSpritz(const SpritzFiles& files)
{
	// not while a package is read (see PackageReadLock)
	std::lock_guard<std::mutex> heavy(PackageReadLock());
	SpritzData* data = new SpritzData;
	std::string text, error;
	if (ReadSmallFile(files.RepoInfo(), kMaxRepoInfo, text))
		ReadSpritzRepoInfo(text, data->catalog.repositoryName,
			data->catalog.repositoryIdentifier);
	for (const auto& [id, package] : Listed(files)) {
		SpritzApp app;
		if (data->catalog.apps.count(package) > 0
			|| !ReadSmallFile(files.Cicheto(id), kMaxCicheto, text)
			|| !ReadSpritzCicheto(text, app, error) || app.id != id)
			continue;
		data->catalog.apps[package] = app;
		if (ReadSmallFile(files.Icon(id), kMaxIcon, text) && LooksLikeBitmapImage(text))
			data->icons[package] = text;
	}
	return data;
}


static void
SyncSpritz(BMessenger target)
{
	// one sync at a time: two would write the same .tmp files
	static std::mutex sLock;
	std::lock_guard<std::mutex> lock(sLock);

	std::string arch = HdsArchitecture();
	if (!SafeSpritzId(arch))
		return;
	SpritzFiles files = { std::string(CacheDirectory().Path()) + "/spritz", arch };
	mkdir(files.dir.c_str(), 0755);

	auto send = [&]() {
		SpritzData* data = LoadSpritz(files);
		BMessage message(MSG_SPRITZ);
		message.AddPointer("data", data);
		if (target.SendMessage(&message) != B_OK)
			delete data;
	};

	bool cached = Exists(files.Listing());
	if (cached)
		send();		// at once, the fresh copy below
	if (Fresh(files.Listing()) && Fresh(files.RepoInfo()))
		return;

	if (!Fresh(files.Listing())) {
		DownloadAll({ { SpritzListingUrl(arch), files.Listing() } }, kMaxListing,
			[](const std::string& html) {
				std::map<std::string, std::string> packages;
				return ReadSpritzListing(html, packages);
			});
	}
	if (!Fresh(files.RepoInfo())) {
		DownloadAll({ { SpritzRepoInfoUrl(arch), files.RepoInfo() } }, kMaxRepoInfo,
			[](const std::string& text) {
				std::string name, identifier;
				ReadSpritzRepoInfo(text, name, identifier);
				return !name.empty();
			});
	}

	// the cichétos older than a day
	std::map<std::string, std::string> listed = Listed(files);
	DownloadList list;
	for (const auto& item : listed)
		if (!Fresh(files.Cicheto(item.first)))
			list.push_back({ SpritzCichetoUrl(item.first), files.Cicheto(item.first) });
	DownloadAll(list, kMaxCicheto, [](const std::string& json) {
		SpritzApp app;
		std::string error;
		return ReadSpritzCicheto(json, app, error);
	});

	// the icons not downloaded yet: Spritz Depot's own PNG of the package's icon
	// first, the icon the app has once installed. For a package without one it
	// answers with an SVG letter tile: then the cichéto's icon, when it's a PNG or
	// JPEG. One without either is tried again a day later.
	std::vector<std::string> ids;
	list.clear();
	for (const auto& item : listed) {
		if (!Exists(files.Icon(item.first)) && !Fresh(files.NoIcon(item.first))) {
			ids.push_back(item.first);
			list.push_back({ SpritzIconUrl(item.first), files.Icon(item.first) });
		}
	}
	DownloadAll(list, kMaxIcon, LooksLikeBitmapImage);
	for (const std::string& id : ids) {
		if (Exists(files.Icon(id)))
			continue;
		std::string text, error;
		SpritzApp app;
		if (ReadSmallFile(files.Cicheto(id), kMaxCicheto, text)
			&& ReadSpritzCicheto(text, app, error) && app.id == id
			&& DownloadImage(app.icon, files.Icon(id)))
			continue;
		FILE* marker = fopen(files.NoIcon(id).c_str(), "w");
		if (marker != nullptr)
			fclose(marker);
	}

	if (Exists(files.Listing()))
		send();
}


void
SpritzThread(BMessenger target)
{
	SyncSpritz(target);
}


bool
SpritzState::Receive(BMessage* message)
{
	SpritzData* data = nullptr;
	if (message->FindPointer("data", (void**)&data) != B_OK || data == nullptr)
		return false;
	fData = std::move(*data);
	delete data;
	return true;
}


void
SpritzState::Apply(std::vector<Entry>& catalog, const std::vector<PackageRecord>& repository,
	BMessenger window)
{
	std::set<std::string> applied = ApplySpritz(catalog, fData.catalog, repository);
	std::vector<BMessage> icons;
	for (const std::string& name : applied) {
		auto icon = fData.icons.find(name);
		if (icon == fData.icons.end())
			continue;
		auto sent = fIconsSent.find(name);
		if (sent != fIconsSent.end() && sent->second == icon->second)
			continue;
		fIconsSent[name] = icon->second;
		BMessage message(MSG_ENTRY_ICON);
		message.AddString("key", name.c_str());
		message.AddData("png", B_RAW_TYPE, icon->second.data(), icon->second.size());
		icons.push_back(message);
	}
	if (icons.empty())
		return;
	// from another thread: this runs on the window's, whose port a hundred icons
	// could fill, and a looper waiting on its own port waits forever
	std::thread([window, icons]() mutable {
		for (BMessage& message : icons)
			if (window.SendMessage(&message) != B_OK)
				break;		// the window is gone
	}).detach();
}
