// Copyright 2026, Ian Dumych.
// SPDX-License-Identifier: MIT

#include "Work.h"

#include "Packages.h"

#include <Bitmap.h>
#include <Message.h>
#include <TranslationUtils.h>
#include <View.h>
#ifndef APP_VOS
#include <package/PackageInfo.h>
#include <package/PackageInfoSet.h>
#include <package/PackageResolvable.h>
#include <package/PackageRoster.h>
#endif

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <sstream>
#include <functional>
#include <thread>
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "Archive.h"
#include "Common.h"
#include "ForgeMediaWork.h"
#include "Run.h"
#include "SpritzLatest.h"

static std::mutex sPkgmanLock;		// one pkgman at a time


static void
Log(BMessenger target, const std::string& text)
{
	BMessage message(MSG_LOG);
	message.AddString("text", text.c_str());
	target.SendMessage(&message);
}


// Runs argv like Run(), its command line and output going to the log as they come.
static int
RunLogged(BMessenger target, const std::vector<std::string>& argv, std::string& output)
{
	std::string line = "\n$";
	for (const std::string& arg : argv)
		line += " " + arg;
	Log(target, line + "\n");
	int status = Run(argv, output, [&](const std::string& piece) { Log(target, piece); });
	if (status != 0)
		Log(target, status < 0 ? "(could not start)\n" : "(exit status " + std::to_string(status) + ")\n");
	return status;
}

// shortcut: English only; HaikuDepotServer has the descriptions in other languages too
static const char* kLanguage = "en";


static std::string
Host(const std::string& url)
{
	size_t start = url.find("://");
	start = start == std::string::npos ? 0 : start + 3;
	return url.substr(start, url.find('/', start) - start);
}


std::vector<std::string>
Curl(const std::string& url, std::vector<std::string> options)
{
	std::vector<std::string> argv = { "curl", "-g" };
	argv.insert(argv.end(), options.begin(), options.end());
	if (url.compare(0, 8, "https://") == 0)
		argv.insert(argv.end(), { "--proto", "=https", "--proto-redir", "=https" });
	argv.push_back(url);
	return argv;
}


int
Fetch(const std::string& url, const char* seconds, std::string& body, std::string& error)
{
	// API answers are small: a cap keeps a bad server from filling memory
	int status = Run(Curl(url, { "-sSL", "--max-time", seconds, "--max-filesize", "8M",
		"-A", kUserAgent, "-H", "Accept: application/json", "-w", "\n%{http_code}" }), body);
	if (status == -1) {
		error = "curl is missing (pkgman install curl).";
		return 0;
	}
	if (status != 0) {
		error = "Could not reach " + Host(url) + ".";
		return 0;
	}
	int code = TakeHttpCode(body);
	if ((code == 403 || code == 429) && Host(url) == "api.github.com")
		error = "GitHub's limit of 60 checks an hour is used up; try again later.";
	return code;
}


bool
Download(const std::string& url, const std::string& file, const char* seconds,
	std::string& error, const char* maxSize)
{
	std::string temp = file + ".tmp", output;
	// files from the network are capped: HaikuDepotServer's are a few MB
	int status = Run(Curl(url, { "-fsSL", "--max-time", seconds, "--max-filesize", maxSize,
		"-A", kUserAgent, "-o", temp }), output);
	if (status != 0) {
		unlink(temp.c_str());
		error = status == -1 ? "curl is missing" : "could not reach " + Host(url);
		return false;
	}
	if (rename(temp.c_str(), file.c_str()) != 0) {
		unlink(temp.c_str());
		error = "could not write the cache";
		return false;
	}
	return true;
}


// ── The package kit and HaikuDepotServer ──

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


// A cached HaikuDepotServer file, gunzipped. A damaged one is deleted, so the next
// sync downloads it again.
static bool
ReadCached(const std::string& path, std::string& out)
{
	std::string gz, error;
	if (!ReadFile(path, gz))
		return false;
	if (Gunzip(gz, out, error))
		return true;
	unlink(path.c_str());
	return false;
}


static bool
Fresh(const std::string& path)
{
	struct stat st;
	return stat(path.c_str(), &st) == 0 && st.st_mtime > time(nullptr) - 24 * 60 * 60;
}


struct HdsFiles {
	std::string dir;

	std::string Repository() const
	{
		return dir + "/hds-repository-" + kLanguage + ".json.gz";
	}
	std::string Reference() const
	{
		return dir + "/hds-reference-" + kLanguage + ".json.gz";
	}
	std::string Icons() const { return dir + "/hds-icons.tar.gz"; }
	std::string Packages(const std::string& code) const
	{
		return dir + "/hds-pkg-" + code + "-" + kLanguage + ".json.gz";
	}
};


// The server's source codes for the local repositories, from the cached repository
// list; empty when it's missing.
static std::vector<std::string>
SourceCodes(const HdsFiles& files, const std::vector<Repository>& repositories)
{
	std::vector<std::string> codes;
	// big JSON is built and freed here: not while a package is read (see PackageReadLock)
	std::lock_guard<std::mutex> heavy(PackageReadLock());
	std::string json, error;
	std::vector<HdsSource> sources;
	if (!ReadCached(files.Repository(), json) || !ReadHdsSources(json, sources, error))
		return codes;
	for (const Repository& repository : repositories) {
		std::string code = HdsSourceCode(sources, repository.identifier, HdsArchitecture());
		if (!code.empty() && std::find(codes.begin(), codes.end(), code) == codes.end())
			codes.push_back(code);
	}
	return codes;
}


// Everything cached, read. Missing files are skipped.
static HdsData*
LoadHds(const HdsFiles& files, const std::vector<std::string>& codes)
{
	// big JSON is built and freed here: not while a package is read (see PackageReadLock)
	std::lock_guard<std::mutex> heavy(PackageReadLock());
	HdsData* data = new HdsData;
	std::string text, error;
	if (ReadCached(files.Reference(), text))
		ReadHdsCategories(text, data->categories, error);
	for (const std::string& code : codes) {
		std::map<std::string, HdsPackage> packages;
		if (ReadCached(files.Packages(code), text)
			&& ReadHdsPackages(text, HdsArchitecture(), packages, error)) {
			// the first repository listed wins
			data->packages.insert(packages.begin(), packages.end());
		}
	}
	if (ReadCached(files.Icons(), text))
		ReadHdsIcons(text, data->icons, error);
	return data;
}


typedef std::vector<std::pair<std::string, std::string>> DownloadList;	// url, file


static DownloadList
StaleFiles(const HdsFiles& files, const std::vector<std::string>& codes)
{
	DownloadList list;
	if (!Fresh(files.Repository()))
		list.push_back({ std::string(kHdsBaseUrl) + "/__repository/all-" + kLanguage
			+ ".json.gz", files.Repository() });
	if (!Fresh(files.Reference()))
		list.push_back({ std::string(kHdsBaseUrl) + "/__reference/all-" + kLanguage
			+ ".json.gz", files.Reference() });
	for (const std::string& code : codes)
		if (!Fresh(files.Packages(code)))
			list.push_back({ HdsPackagesUrl(code, kLanguage), files.Packages(code) });
	if (!Fresh(files.Icons()))
		list.push_back({ std::string(kHdsBaseUrl) + "/__pkgicon/all.tar.gz", files.Icons() });
	return list;
}


[[maybe_unused]] static void	// V\OS has the Store's data instead
SyncHds(BMessenger target, const std::vector<Repository>& repositories)
{
	// one sync at a time (launch and Check for updates can overlap): two would
	// write the same .tmp files, and their answers could arrive out of order
	static std::mutex sLock;
	std::lock_guard<std::mutex> lock(sLock);

	HdsFiles files = { CacheDirectory().Path() };
	std::vector<std::string> codes = SourceCodes(files, repositories);
	auto send = [&](bool more, std::string error) {
		HdsData* data = LoadHds(files, codes);
		data->more = more;
		if (!more && codes.empty() && error.empty())
			error = "doesn't know these repositories";
		if (!error.empty())
			data->error = "HaikuDepotServer " + error;
		BMessage message(MSG_HDS);
		message.AddPointer("data", data);
		if (target.SendMessage(&message) != B_OK)
			delete data;
	};

	DownloadList downloads = StaleFiles(files, codes);
	if (downloads.empty()) {
		// all fresh: the cached copy, also when the server knows none of the
		// repositories (Renku's), for its categories and icons
		send(false, "");
		return;
	}
	if (!codes.empty())
		send(true, "");		// the cached copy at once, the fresh one below

	std::string error;
	// the repository list first: it says which package files there are
	if (downloads.front().second == files.Repository()) {
		Download(downloads.front().first, files.Repository(), "120", error);
		codes = SourceCodes(files, repositories);
		downloads = StaleFiles(files, codes);
	}
	for (const auto& download : downloads) {
		if (download.second == files.Repository())
			continue;	// already tried
		std::string failed;
		if (!Download(download.first, download.second, "120", failed) && error.empty())
			error = failed;
	}
	send(false, error);
}


#ifdef APP_VOS
// V\OS: the Store's catalog in place of HaikuDepotServer's data (HaikuDepotServer
// knows Haiku's packages only): titles, categories and icons of V\OS's native apps.
// The icons are downloaded into the cache once: the cached ones at once, then all.
static void
SyncStore(BMessenger target)
{
	static std::mutex sLock;
	std::lock_guard<std::mutex> lock(sLock);

	// shortcut: the catalog V\OS ships, updated with the vos package, not the Store's online one
	std::string json, error;
	HdsData data;
	std::map<std::string, std::string> iconUrls;
	if (!ReadFile("/system/data/store/catalog.json", json)
		|| !ReadStoreCatalog(json, data.packages, data.categories, iconUrls, error))
		data.error = "V\\OS's Store catalog is missing";
	std::string dir = std::string(CacheDirectory().Path()) + "/store";
	mkdir(dir.c_str(), 0755);
	auto send = [&](bool more) {
		HdsData* copy = new HdsData;
		copy->packages = data.packages;
		copy->categories = data.categories;
		copy->error = data.error;
		copy->more = more;
		for (const auto& [name, url] : iconUrls) {
			std::string png;
			if (ReadFile(dir + "/" + name + ".png", png) && !png.empty())
				copy->icons[name].png16 = copy->icons[name].png32 = copy->icons[name].png64 = png;
		}
		BMessage message(MSG_HDS);
		message.AddPointer("data", copy);
		if (target.SendMessage(&message) != B_OK)
			delete copy;
	};

	std::vector<std::pair<std::string, std::string>> missing;
	for (const auto& [name, url] : iconUrls) {
		struct stat st;
		// package names have no '/' (Debian's rules); checked as they name a file
		if (name.find('/') == std::string::npos && stat((dir + "/" + name + ".png").c_str(), &st) != 0)
			missing.push_back({ url, dir + "/" + name + ".png" });
	}
	send(!missing.empty());
	if (missing.empty())
		return;
	for (const auto& [url, file] : missing) {
		std::string failed;
		Download(url, file, "30", failed, "1M");
	}
	send(false);
}
#endif


void
PackagesThread(BMessenger target, bool refresh, bool hds)
{
	if (refresh) {
		BMessage refreshed(MSG_REFRESHED);
		std::string output;
		{
			std::lock_guard<std::mutex> lock(sPkgmanLock);
#ifdef APP_VOS
			// root, through V\OS's own helper and its password window
			if (RunLogged(target, {"pkexec", "/usr/libexec/vos-apt-helper", "update"}, output) != 0)
				refreshed.AddString("error", AptReason(output).c_str());
#else
			if (RunLogged(target, {"pkgman", "refresh"}, output) != 0)
				refreshed.AddString("error", PkgmanReason(output).c_str());
#endif
		}
		target.SendMessage(&refreshed);
	}

	PackageData* data = new PackageData;
	{
		// big lists are built here: not while a package is read (see PackageReadLock)
		std::lock_guard<std::mutex> heavy(PackageReadLock());
		ReadRepositories(data->repository, data->repositories, data->uncached, data->error);
		ReadInstalled(data->installed, data->installedFiles);
	}
	std::vector<Repository> repositories = data->repositories;
	BMessage message(MSG_PACKAGES);
	message.AddPointer("data", data);
	message.AddBool("refreshed", refresh);	// the refresh is over once this is shown
	if (target.SendMessage(&message) != B_OK) {
		delete data;
		return;
	}
#ifdef APP_VOS
	if (hds)
		SyncStore(target);
#else
	if (hds)
		SyncHds(target, repositories);
#endif
}


// The package readers running, and whether the app is quitting: see StopPackageApps().
static std::mutex sReadersLock;
static std::condition_variable sReadersDone;
static int sReaders = 0;
static std::atomic<bool> sStopReading{false};


static void
DeletePackageApp(PackageApp* app)
{
	delete app->icon;
	delete app->smallIcon;
	delete app;
}


void
PackageAppsThread(BMessenger target, std::vector<std::pair<std::string, Installed>> packages,
	float size, float smallSize)
{
	{
		std::lock_guard<std::mutex> lock(sReadersLock);
		if (sStopReading)
			return;
		sReaders++;
	}
	for (const auto& package : packages) {
		if (sStopReading)
			break;
		PackageApp* app = new PackageApp(ReadPackageApp(package.second, size, smallSize));
		BMessage message(MSG_PACKAGE_APP);
		message.AddString("name", package.first.c_str());
		message.AddString("version", package.second.version.c_str());
		message.AddPointer("app", app);
		// with a timeout: the window waits for this thread when it quits
		if (sStopReading || target.SendMessage(&message, (BHandler*)nullptr, 2000000) != B_OK) {
			DeletePackageApp(app);
			break;		// the window is gone or going
		}
	}
	std::lock_guard<std::mutex> lock(sReadersLock);
	sReaders--;
	sReadersDone.notify_all();
}


void
StopPackageApps()
{
	sStopReading = true;
	std::unique_lock<std::mutex> lock(sReadersLock);
	sReadersDone.wait_for(lock, std::chrono::seconds(10), [] { return sReaders == 0; });
}


// A screenshot from file scaled to fit width x height, or nullptr when it can't be read
// or is bigger than 4096 x 4096 (a tiny PNG can claim a gigabyte's worth).
static BBitmap*
ReadScreenshot(const std::string& file, int width, int height)
{
	const uint32 kMaxSide = 4096;
	unsigned char header[24];
	FILE* in = fopen(file.c_str(), "rb");
	if (in == nullptr)
		return nullptr;
	size_t got = fread(header, 1, sizeof(header), in);
	fclose(in);
	auto big = [](const unsigned char* p) {
		return ((uint32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]) > kMaxSide;
	};
	// a PNG's size is in its header: checked before decoding it
	if (got == sizeof(header) && memcmp(header, "\x89PNG", 4) == 0
		&& (big(header + 16) || big(header + 20)))
		return nullptr;
	BBitmap* bitmap = BTranslationUtils::GetBitmap(file.c_str());
	if (bitmap == nullptr)
		return nullptr;
	BRect b = bitmap->Bounds();
	if (b.Width() + 1 > kMaxSide || b.Height() + 1 > kMaxSide) {
		delete bitmap;
		return nullptr;
	}
	float scale = std::min(1.0f, std::min(width / (b.Width() + 1), height / (b.Height() + 1)));
	if (scale == 1.0f)
		return bitmap;
	float w = std::max(1.0f, roundf((b.Width() + 1) * scale));
	float h = std::max(1.0f, roundf((b.Height() + 1) * scale));
	BBitmap* scaled = new BBitmap(BRect(0, 0, w - 1, h - 1), B_RGBA32, true);
	BView* view = new BView(scaled->Bounds(), "scale", 0, 0);
	scaled->AddChild(view);
	scaled->Lock();
	memset(scaled->Bits(), 0, scaled->BitsLength());
	view->SetDrawingMode(B_OP_ALPHA);
	view->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_COMPOSITE);
	view->DrawBitmap(bitmap, bitmap->Bounds(), scaled->Bounds(), B_FILTER_BITMAP_BILINEAR);
	view->Sync();
	scaled->Unlock();
	delete bitmap;
	return scaled;
}


void
ScreenshotThread(BMessenger target, std::string code, int width, int height)
{
	BMessage reply(MSG_SCREENSHOT);
	reply.AddString("code", code.c_str());
	char name[64];
	snprintf(name, sizeof(name), "/shot-%dx%d-", width, height);
	// the code comes from the network: keep it to a safe file name (an address,
	// from Spritz Depot or a forge, by its hash)
	std::string url = ScreenshotUrl(code, width, height), safe;
	if (code.find("://") != std::string::npos) {
		char hash[32];
		snprintf(hash, sizeof(hash), "url-%zx", std::hash<std::string>()(code));
		safe = hash;
	} else {
		for (char c : code)
			safe += isalnum((unsigned char)c) || c == '-' ? c : '_';
	}
	std::string file = std::string(CacheDirectory().Path()) + name + safe + ".png";
	struct stat st;
	std::string error = "Not a web address.";
	if (stat(file.c_str(), &st) == 0
		|| (!url.empty() && Download(url, file, "60", error, "20M"))) {
		BBitmap* shot = ReadScreenshot(file, width, height);
		reply.AddPointer("bitmap", shot);
		if (target.SendMessage(&reply) != B_OK)
			delete shot;
		return;
	}
	reply.AddString("error", error.c_str());
	target.SendMessage(&reply);
}


// ── Forges ──

std::string
LatestTag(const Source& source, bool* reached)
{
	if (reached != nullptr)
		*reached = false;
	std::string output;
	if (Run(Curl(LatestReleasePageUrl(source), { "-sS", "-o", "/dev/null", "--max-time",
			"20", "-A", kUserAgent, "-w", "%{http_code} %{redirect_url}" }), output) != 0)
		return "";
	int code = atoi(output.c_str());
	if (reached != nullptr)
		*reached = (code >= 300 && code < 400) || code == 404;
	size_t space = output.find(' ');
	if (code < 300 || code >= 400 || space == std::string::npos)
		return "";
	return TagFromReleaseUrl(output.substr(space + 1));
}


// For the forge windows' cards: adds "installed" (the installed version of release's
// package) and "icon" (a BBitmap* at iconSize) to reply, when it's installed.
static void
AddInstalled(BMessage& reply, const Source& source, const Release& release, float iconSize)
{
	std::string package, version;
	if (!SplitPackageFile(release.assetName, package, version) || package.empty())
		package = ProjectPackageName(source.Name());
	Installed installed;
	{
		// the big map is built and freed here: not while a package is read (see
		// PackageReadLock); ReadPackageApp takes that lock itself
		std::lock_guard<std::mutex> heavy(PackageReadLock());
		std::map<std::string, Installed> packages = InstalledPackages();
		auto found = packages.find(package);
		if (found == packages.end())
			return;
		installed = found->second;
	}
	reply.AddString("installed", installed.version.c_str());
	{
		// counted as a reader: StopPackageApps() waits for it
		std::lock_guard<std::mutex> lock(sReadersLock);
		if (sStopReading)
			return;
		sReaders++;
	}
	PackageApp app = ReadPackageApp(installed, iconSize, iconSize);
	delete app.smallIcon;
	if (app.icon != nullptr)
		reply.AddPointer("icon", app.icon);
	std::lock_guard<std::mutex> lock(sReadersLock);
	sReaders--;
	sReadersDone.notify_all();
}


static void
Check(BMessenger target, const std::string& address, const Source& source,
	const Release& known, float iconSize)
{
	BMessage reply(MSG_CHECKED);
	reply.AddString("address", address.c_str());
	std::string output, error;
	Release release;
	// GitLab has no such redirect
	bool unchanged = !known.tag.empty() && !known.assetUrl.empty()
		&& source.kind != Source::GitLab && LatestTag(source) == known.tag;
	// a release remembered without its date or its other packages (before Power
	// Depot kept them) is asked for once more, and stays as it was when the API refuses
	if (unchanged && known.date != 0 && known.othersRead)
		release = known;
	else {
		int code = Fetch(source.ApiUrl(), "60", output, error);
		if (error.empty()) {
			if (code == 404)
				error = "No releases found.";
			else if (code != 200)
				error = "The server refused (try again later).";
			else
				ReadRelease(source.kind, output, POWERUP_ARCH, release, error, source.Name(),
					source.base.compare(0, 7, "http://") == 0);
		}
		if (!error.empty() && unchanged) {
			release = known;
			error.clear();
		}
	}
	if (error.empty()) {
		reply.AddString("tag", release.tag.c_str());
		reply.AddString("page", release.page.c_str());
		reply.AddString("asset", release.assetName.c_str());
		reply.AddString("url", release.assetUrl.c_str());
		reply.AddInt64("size", release.size);
		reply.AddInt64("date", release.date);
		AddReleaseOthers(reply, release);
	} else
		reply.AddString("error", error.c_str());
	if (iconSize > 0)
		AddInstalled(reply, source, error.empty() ? release : Release(), iconSize);
	if (target.SendMessage(&reply) != B_OK) {
		BBitmap* icon = nullptr;
		if (reply.FindPointer("icon", (void**)&icon) == B_OK)
			delete icon;
	}
}


void
CheckThread(BMessenger target, std::string address, Source source, Release known)
{
	Check(target, address, source, known, 0);
}


void
CheckInstalledThread(BMessenger target, std::string address, Source source, float iconSize)
{
	Check(target, address, source, Release(), iconSize);
}


void
SearchThread(BMessenger target, int32 generation, SearchRequest request)
{
	BMessage reply(MSG_SEARCHED);
	reply.AddInt32("generation", generation);
	reply.AddString("forge", request.forge.c_str());
	std::string output, error;
	std::vector<Project> projects;
	int code = Fetch(request.url, "30", output, error);
	if (error.empty()) {
		if (code != 200)
			error = "Refused the search (try again in a minute).";
		else
			ReadSearch(request.kind, output, projects, error);
	}
	if (!error.empty())
		reply.AddString("error", error.c_str());
	for (const Project& p : projects) {
		BMessage found;
		found.AddString("address", p.source.WebUrl().c_str());
		found.AddString("description", p.description.c_str());
		found.AddInt64("stars", p.stars);
		for (const std::string& topic : p.topics)
			found.AddString("topic", topic.c_str());
		reply.AddMessage("project", &found);
	}
	target.SendMessage(&reply);
}


// ── pkgman ──

#ifdef APP_VOS
// V\OS: pkgman's arguments ("install FILE", "install NAME…", "update NAME…",
// "uninstall NAME…", with or without -y) as apt's. simulate: apt-get -s, which plans
// without root; else through pkexec, whose password window is V\OS's own: apt-get for
// a downloaded .deb, V\OS's package helper for package names (it takes names only).
static std::vector<std::string>
AptCommand(std::vector<std::string> argv, bool simulate)
{
	argv.erase(std::remove(argv.begin(), argv.end(), "-y"), argv.end());
	if (argv.empty())
		return argv;
	bool remove = argv[0] == "uninstall";
	argv.erase(argv.begin());
	std::vector<std::string> command;
	if (simulate)
		command = { "env", "LC_ALL=C", "apt-get", "-s", remove ? "remove" : "install", "--" };
	else if (remove)
		command = { "pkexec", "/usr/libexec/vos-apt-helper", "remove" };
	else if (argv[0].find('/') != std::string::npos)
		// dpkg can't ask about a changed config file here (no terminal): keep it
		command = { "pkexec", "/usr/bin/apt-get", "install", "-y",
			"-o", "Dpkg::Options::=--force-confdef", "-o", "Dpkg::Options::=--force-confold",
			"--" };
	else
		command = { "pkexec", "/usr/libexec/vos-apt-helper", "install" };
	command.insert(command.end(), argv.begin(), argv.end());
	return command;
}
#endif

// Adds what pkgman would do for run's "argv" to run (see PlanThread). Holds the
// pkgman lock.
static void
AddPlan(BMessage& run)
{
	std::vector<std::string> argv = { "pkgman" };
	const char* arg;
	for (int32 i = 0; run.FindString("argv", i, &arg) == B_OK; i++)
		argv.push_back(arg);
	std::string output;
	std::vector<PkgmanChange> changes;
#ifdef APP_VOS
	argv.erase(argv.begin());
	{
		std::lock_guard<std::mutex> lock(sPkgmanLock);
		Run(AptCommand(argv, true), output);
	}
	if (!ReadAptPlan(output, changes)) {
		run.AddString("error", AptReason(output).c_str());
		return;
	}
#else
	{
		std::lock_guard<std::mutex> lock(sPkgmanLock);
		// without -y, answering its question with no: the plan, and nothing done
		Run(argv, output, "n\n");
	}
	if (!ReadPkgmanPlan(output, changes)) {
		run.AddString("error", PkgmanReason(output).c_str());
		return;
	}
#endif
	for (const PkgmanChange& change : changes) {
		run.AddInt32("kind", change.kind);
		run.AddString("package", change.package.c_str());
		run.AddString("version", change.version.c_str());
		run.AddString("newVersion", change.newVersion.c_str());
	}
}


void
PlanThread(BMessenger target, BMessage run)
{
	run.what = MSG_PLAN;
	AddPlan(run);
	target.SendMessage(&run);
}


void
AddReleaseOthers(BMessage& message, const Release& release)
{
	for (const ReleaseAsset& other : release.others) {
		message.AddString("other", other.name.c_str());
		message.AddString("otherUrl", other.url.c_str());
		message.AddInt64("otherSize", other.size);
	}
	message.AddBool("othersRead", release.othersRead);
}


void
ReadReleaseOthers(const BMessage& message, Release& release)
{
	release.others.clear();
	const char* name;
	const char* url;
	for (int32 i = 0; message.FindString("other", i, &name) == B_OK
			&& message.FindString("otherUrl", i, &url) == B_OK; i++) {
		// from the settings file too: checked again as they name a file
		if (SafeFileName(name))
			release.others.push_back({ name, url, message.GetInt64("otherSize", i, 0) });
	}
	release.othersRead = message.GetBool("othersRead", false);
}


// What a package file names (see PackageNeeds); false when it can't be read.
static bool
ReadPackageNeeds(const std::string& file, PackageNeeds& needs)
{
	needs = PackageNeeds();
#ifdef APP_VOS
	std::string output;
	if (Run({ "dpkg-deb", "--show", "--showformat",
			"${Package}\n${Depends}, ${Pre-Depends}\n${Provides}\n${Version}\n", file }, output) != 0)
		return false;
	std::vector<std::string> lines;
	std::istringstream stream(output);
	for (std::string line; std::getline(stream, line);)
		lines.push_back(line);
	if (lines.empty() || lines[0].empty())
		return false;
	needs.name = lines[0];
	if (lines.size() > 1)
		needs.depends = SplitRelations(lines[1]);
	if (lines.size() > 2)
		needs.provides = SplitRelations(lines[2]);
	if (lines.size() > 3)
		needs.version = lines[3];
#else
	BPackageKit::BPackageInfo info;
	{
		std::lock_guard<std::mutex> reading(PackageReadLock());
		if (info.ReadFromPackageFile(file.c_str()) != B_OK)
			return false;
	}
	needs.name = info.Name().String();
	needs.version = info.Version().ToString().String();
	const auto& provides = info.ProvidesList();
	for (int32 i = 0; i < provides.CountItems(); i++)
		needs.provides.push_back(provides.ItemAt(i)->Name().String());
	const auto& requires_ = info.RequiresList();
	for (int32 i = 0; i < requires_.CountItems(); i++)
		needs.depends.push_back(requires_.ItemAt(i)->Name().String());
#endif
	return true;
}


// The names and provides of the installed packages, as ReadPackageNeeds reads them.
static std::vector<std::string>
InstalledProvides()
{
	std::vector<std::string> provides;
#ifdef APP_VOS
	std::string output;
	if (Run({ "dpkg-query", "-W", "-f", "${db:Status-Status}\t${Package}\t${Provides}\n" },
			output) != 0)
		return provides;
	std::istringstream stream(output);
	for (std::string line; std::getline(stream, line);) {
		size_t tab = line.find('\t'), tab2 = line.find('\t', tab + 1);
		// removed packages whose files are left are listed too
		if (tab == std::string::npos || tab2 == std::string::npos
			|| line.compare(0, tab, "installed") != 0)
			continue;
		provides.push_back(line.substr(tab + 1, tab2 - tab - 1));
		for (const std::string& p : SplitRelations(line.substr(tab2 + 1)))
			provides.push_back(p);
	}
#else
	std::lock_guard<std::mutex> reading(PackageReadLock());
	BPackageKit::BPackageRoster roster;
	for (BPackageKit::BPackageInstallationLocation location : {
			BPackageKit::B_PACKAGE_INSTALLATION_LOCATION_SYSTEM,
			BPackageKit::B_PACKAGE_INSTALLATION_LOCATION_HOME }) {
		BPackageKit::BPackageInfoSet packages;
		if (roster.GetActivePackages(location, packages) != B_OK)
			continue;
		BPackageKit::BPackageInfoSet::Iterator it = packages.GetIterator();
		while (const BPackageKit::BPackageInfo* info = it.Next()) {
			provides.push_back(info->Name().String());
			const auto& list = info->ProvidesList();
			for (int32 i = 0; i < list.CountItems(); i++)
				provides.push_back(list.ItemAt(i)->Name().String());
		}
	}
#endif
	return provides;
}


// Where forge installs download to: emptied at launch (EmptyInstallDirectory), so a
// download cut short by quitting doesn't stay.
static std::string
InstallDirectory()
{
	std::string dir = std::string(CacheDirectory().Path()) + "/install";
	mkdir(dir.c_str(), 0755);
	return dir;
}


void
EmptyInstallDirectory()
{
	// only what's an hour old: a pkgman left running by "Quit anyway" may still read the rest
	std::string dir = InstallDirectory();
	time_t old = time(NULL) - 3600;
	if (DIR* list = opendir(dir.c_str())) {
		while (dirent* entry = readdir(list)) {
			std::string file = dir + "/" + entry->d_name;
			struct stat st;
			if (lstat(file.c_str(), &st) == 0 && !S_ISDIR(st.st_mode) && st.st_mtime < old)
				unlink(file.c_str());
		}
		closedir(list);
	}
}


// Downloads release.others next to files[0] (the package, downloaded, which names
// package) and adds the ones it needs to files, deleting the rest. False when one
// couldn't be downloaded.
static bool
AddNeededPackages(BMessenger target, const Release& release, const PackageNeeds& package,
	std::vector<std::string>& files)
{
	// each other can be 1 GB: too many or too large aren't downloaded on a guess
	long long listed = 0;
	for (const ReleaseAsset& other : release.others)
		listed += other.size;
	if (release.others.size() > 8 || listed > 200LL * 1024 * 1024) {
		Log(target, "Not downloading the release's " + std::to_string(release.others.size())
			+ " other packages: too many/too large; pkgman will say if one is needed.\n");
		return true;
	}
	std::string dir = InstallDirectory();
	std::vector<PackageNeeds> others;
	std::vector<std::string> otherFiles;
	bool ok = true;
	for (const ReleaseAsset& other : release.others) {
		if (!SafeFileName(other.name))
			continue;
		std::string file = dir + "/" + other.name, output;
		Log(target, "Downloading " + other.url + "\n");
		if (Run(Curl(other.url, { "-fsSL", "--max-time", "600", "--max-filesize", "1G",
				"-A", kUserAgent, "-o", file }), output) != 0) {
			Log(target, "The download failed.\n");
			unlink(file.c_str());
			ok = false;
			break;
		}
		PackageNeeds needs;
		if (!ReadPackageNeeds(file, needs)) {
			unlink(file.c_str());
			continue;
		}
		others.push_back(needs);
		otherFiles.push_back(file);
	}
	// installed names and versions, read once (see PackageReadLock)
	std::vector<std::string> installedNames;
	std::map<std::string, std::string> installedVersions;
	{
		std::lock_guard<std::mutex> heavy(PackageReadLock());
		for (const auto& entry : InstalledPackages()) {
			installedNames.push_back(entry.first);
			installedVersions[entry.first] = entry.second.version;
		}
	}
	// what the system has already isn't installed again from the release …
	std::vector<size_t> needed = ok
		? NeededPackages(package, others, InstalledProvides(), installedNames)
		: std::vector<size_t>();
	// … nor older than the installed package by its name: no downgrade
	for (size_t i = 0; i < otherFiles.size(); i++) {
		bool isNeeded = std::find(needed.begin(), needed.end(), i) != needed.end();
		auto installed = installedVersions.find(others[i].name);
		if (isNeeded && installed != installedVersions.end() && !others[i].version.empty()
			&& CompareVersions(installed->second, others[i].version) > 0) {
			Log(target, "Keeping " + others[i].name + " " + installed->second
				+ ": the release's " + others[i].version + " is older.\n");
			unlink(otherFiles[i].c_str());
		} else if (isNeeded) {
			Log(target, package.name + " needs " + others[i].name + ", from the same release.\n");
			files.push_back(otherFiles[i]);
		} else
			unlink(otherFiles[i].c_str());
	}
	return ok;
}


void
ForgeInstallThread(BMessenger target, BMessage run, Release release)
{
	std::string key = run.GetString("key", "");

	// assetName passed SafeFileName in PickAsset
	std::string file = InstallDirectory() + "/" + release.assetName;

	// download in a second thread, reporting the file's size as it grows
	std::string output;
	std::atomic<int> status{0};
	std::atomic<bool> done{false};
	Log(target, "\nDownloading " + release.assetUrl + "\n");
	std::thread download([&] {
		// the package ForgeMediaThread read the icon from, if it kept it (a forge
		// app's key is its address)
		status = TakeForgePackage(key, release, file) ? 0
			: Run(Curl(release.assetUrl, { "-fsSL", "--max-time", "600",
				"--max-filesize", "1G", "-A", kUserAgent, "-o", file }), output);
		done = true;
	});
	while (!done) {
		struct stat st;
		BMessage progress(MSG_PROGRESS);
		progress.AddString("key", key.c_str());
		progress.AddInt64("bytes", stat(file.c_str(), &st) == 0 ? st.st_size : 0);
		target.SendMessage(&progress);
		usleep(250000);
	}
	download.join();
	{
		// the whole file (at once when ForgeMediaThread had it)
		struct stat st;
		BMessage progress(MSG_PROGRESS);
		progress.AddString("key", key.c_str());
		progress.AddInt64("bytes", stat(file.c_str(), &st) == 0 ? st.st_size : 0);
		target.SendMessage(&progress);
	}

	Log(target, status == 0 ? "Downloaded.\n" : "The download failed.\n");
	std::vector<std::string> files = { file };
	std::string error = "The download failed.";
	// the name comes from the file's name: a package that is really another one
	// (the system's, say) would replace it without a word
	PackageNeeds package;
	if (status == 0 && ReadPackageNeeds(file, package)) {
		if (package.name != release.package) {
			error = "The release's package is " + package.name + ", not "
				+ release.package + ": not installed.";
			Log(target, error + "\n");
			status = 1;
		} else if (!release.others.empty())
			status = AddNeededPackages(target, release, package, files) ? 0 : 1;
	}	// unreadable: pkgman says what's wrong with it when it plans
	if (status != 0) {
		for (const std::string& f : files)
			unlink(f.c_str());
		BMessage reply(MSG_INSTALLED);
		reply.AddString("key", key.c_str());
		reply.AddString("error", error.c_str());
		target.SendMessage(&reply);
		return;
	}
	run.AddString("argv", "install");
#ifndef APP_VOS
	// the installed copy is in ~/config/packages: update it there
	if (run.GetBool("home", false))
		run.AddString("argv", "-H");
#endif
	for (const std::string& f : files) {
		run.AddString("argv", f.c_str());
		run.AddString("file", f.c_str());
	}
	PlanThread(target, run);
}


void
PkgmanThread(BMessenger target, std::vector<std::string> argv, std::vector<std::string> keys,
	std::vector<std::string> removeFiles)
{
	std::string output;
	BMessage reply(MSG_PKGMAN_DONE);
	for (const std::string& key : keys)
		reply.AddString("key", key.c_str());
	{
		std::lock_guard<std::mutex> lock(sPkgmanLock);
#ifdef APP_VOS
		int status = RunLogged(target, AptCommand(argv, false), output);
		// 126 with pkexec's dismissal: the password window was closed, a cancel; a
		// helper's own 126 still shows its error
		bool dismissed = status == 126
			&& (output.find("Request dismissed") != std::string::npos
				|| output.find("Not authorized") != std::string::npos);
		if (status != 0 && !dismissed)
			reply.AddString("error", AptReason(output).c_str());
#else
		argv.insert(argv.begin(), "pkgman");
		if (RunLogged(target, argv, output) != 0)
			reply.AddString("error", PkgmanReason(output).c_str());
#endif
	}
	for (const std::string& file : removeFiles)
		unlink(file.c_str());
	target.SendMessage(&reply);
}
