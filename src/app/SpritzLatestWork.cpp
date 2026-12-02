// Copyright 2026, Ian Dumych.
// SPDX-License-Identifier: MIT

#include "SpritzLatestWork.h"

#include <deque>
#include <fstream>
#include <mutex>
#include <thread>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "Catalog.h"
#include "Common.h"
#include "Run.h"
#include "SpritzLatest.h"
#include "Work.h"

static const time_t kCacheTime = 6 * 60 * 60;
static const char* kMaxFeed = "2000000";


bool
SpritzLatestForge(const SpritzApp& app, Source& out)
{
	if (!SpritzLatestSource(app, out))
		return false;
	const char* test = getenv("POWERDEPOT_TEST_FORGE");
	if (test != nullptr && SafeWebUrl(test)) {
		std::string base = test;
		while (!base.empty() && base.back() == '/')
			base.pop_back();
		out.kind = Source::Forgejo;
		out.base = base;
	}
	return true;
}


// ── The latest tag ──

struct LatestJob {
	BMessenger target;
	std::string package, id;
	Source source;
	bool prerelease = false;
};

static std::mutex sLock;
static std::deque<LatestJob> sJobs;
static bool sRunning = false;


static std::vector<std::string>
CurlArgs(const std::string& url, std::vector<std::string> options)
{
	std::vector<std::string> argv = { "curl", "-g", "-A", kUserAgent };
	argv.insert(argv.end(), options.begin(), options.end());
	if (url.compare(0, 8, "https://") == 0)
		argv.insert(argv.end(), { "--proto", "=https", "--proto-redir", "=https" });
	argv.push_back(url);
	return argv;
}


// The cached tag for url, when the cache is fresh and about the same address.
static bool
CachedTag(const std::string& file, const std::string& url, std::string& tag)
{
	struct stat st;
	if (stat(file.c_str(), &st) != 0 || st.st_mtime <= time(nullptr) - kCacheTime)
		return false;
	std::ifstream in(file);
	std::string cachedUrl;
	if (!std::getline(in, cachedUrl) || cachedUrl != url)
		return false;
	if (!std::getline(in, tag))
		tag.clear();
	return true;
}


static void
CacheTag(const std::string& file, const std::string& url, const std::string& tag)
{
	std::string temp = file + ".tmp";
	{
		std::ofstream out(temp, std::ios::trunc);
		if (!out || !(out << url << "\n" << tag << "\n"))
			return;
	}
	if (rename(temp.c_str(), file.c_str()) != 0)
		unlink(temp.c_str());
}


// Asks the forge for the latest tag. False when it couldn't be asked (not cached).
static bool
FetchTag(const LatestJob& job, const std::string& url, std::string& tag)
{
	std::string output;
	tag.clear();
	if (job.prerelease) {
		// the feed: newest first, prereleases included
		if (Run(CurlArgs(url, { "-sSfL", "--max-time", "30", "--max-filesize", kMaxFeed }),
				output) != 0)
			return false;
		tag = TagFromFeed(output);
		return true;
	}
	// the redirect to the latest release's page, not followed
	if (Run(CurlArgs(url, { "-sS", "-o", "/dev/null", "--max-time", "20",
			"-w", "%{http_code} %{redirect_url}" }), output) != 0)
		return false;
	int code = atoi(output.c_str());
	if (code >= 300 && code < 400) {
		size_t space = output.find(' ');
		if (space != std::string::npos)
			tag = TagFromReleaseUrl(output.substr(space + 1));
		return true;
	}
	return code == 404;		// no such project: nothing to ask again soon
}


static void
LatestWorker()
{
	std::string dir = std::string(CacheDirectory().Path()) + "/spritz";
	mkdir(dir.c_str(), 0755);
	while (true) {
		LatestJob job;
		{
			std::lock_guard<std::mutex> lock(sLock);
			if (sJobs.empty()) {
				sRunning = false;
				return;
			}
			job = sJobs.front();
			sJobs.pop_front();
		}
		std::string url = job.prerelease ? ReleaseFeedUrl(job.source)
			: LatestReleasePageUrl(job.source);
		// the id passed SafeSpritzId (ReadSpritzCicheto)
		std::string file = dir + "/" + job.id + ".latest", tag;
		if (!CachedTag(file, url, tag) && FetchTag(job, url, tag))
			CacheTag(file, url, tag);
		BMessage message(MSG_SPRITZ_LATEST);
		message.AddString("package", job.package.c_str());
		message.AddString("tag", tag.c_str());
		job.target.SendMessage(&message);
	}
}


void
CheckSpritzLatest(BMessenger target, const std::string& package, const SpritzApp& app)
{
	LatestJob job;
	if (!SpritzLatestForge(app, job.source) || !SafeSpritzId(app.id))
		return;
	job.target = target;
	job.package = package;
	job.id = app.id;
	job.prerelease = app.latestPrerelease;
	std::lock_guard<std::mutex> lock(sLock);
	for (const LatestJob& queued : sJobs)
		if (queued.package == package)
			return;
	sJobs.push_back(job);
	if (!sRunning) {
		sRunning = true;
		std::thread(LatestWorker).detach();
	}
}


// ── Installing from the release ──

static bool
ReadReleaseFor(const SpritzReleaseInstall& request, Release& release, std::string& error)
{
	std::string url = ReleaseByTagApiUrl(request.source, request.tag), body;
	if (url.empty()) {
		error = "its tag isn't one Power Depot can ask for";
		return false;
	}
	int code = Fetch(url, "60", body, error);
	if (!error.empty())
		return false;
	if (code == 403 || code == 429) {
		error = ForgeName(request.source) + " refused (try again later)";
		return false;
	}
	if (code != 200) {
		error = ForgeName(request.source) + " didn't list its files";
		return false;
	}
	std::string arch = POWERUP_ARCH;
	if (!ReadRelease(request.source.kind, body, arch, release, error, request.package,
			request.source.base.compare(0, 7, "http://") == 0))
		return false;
	std::string pattern = MatchPattern(request.match, arch);
	if (!request.match.empty() && !MatchesPattern(release.assetName, pattern)) {
		error = "its package " + release.assetName + " isn't the one Spritz Depot names ("
			+ pattern + ")";
		return false;
	}
	if (release.package != request.package) {
		error = "its package is " + release.package + ", not " + request.package;
		return false;
	}
	if (CompareVersions(release.version, request.repositoryVersion) <= 0) {
		error = "its package (" + release.version + ") isn't newer";
		return false;
	}
	return true;
}


void
SpritzReleaseInstallThread(BMessenger target, BMessage run, SpritzReleaseInstall request)
{
	Release release;
	std::string error;
	if (ReadReleaseFor(request, release, error)) {
		BMessage total(MSG_PROGRESS);
		total.AddString("key", run.GetString("key", ""));
		total.AddInt64("bytes", 0);
		total.AddInt64("total", release.size);
		target.SendMessage(&total);
		ForgeInstallThread(target, run, release);
		return;
	}
	// Spritz Depot's own copy, the version before
	if (error.empty())
		error = "it couldn't be read";
	if (error.back() != '.')
		error += ".";
	BMessage fallback(MSG_SPRITZ_FALLBACK);
	fallback.AddString("key", run.GetString("key", ""));
	fallback.AddString("notice", ("Spritz Depot's " + request.repositoryVersion
		+ " instead of the " + TagVersion(request.tag) + " release: " + error).c_str());
	target.SendMessage(&fallback);
	std::string verb = run.GetString("verb", "install");
	run.AddString("argv", verb == "update" ? "update" : "install");
	run.AddString("argv", request.package.c_str());
	PlanThread(target, run);
}
