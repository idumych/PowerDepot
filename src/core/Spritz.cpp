// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "Spritz.h"
#include "Text.h"

#include "Json.h"
#include "Source.h"

#include <ctype.h>


const char* const kSpritzBaseUrl = "https://spritzdepot.desktoponfire.com";


std::string
SpritzListingUrl(const std::string& arch)
{
	return std::string(kSpritzBaseUrl) + "/repo/" + arch + "/current";
}


std::string
SpritzCichetoUrl(const std::string& id)
{
	return std::string(kSpritzBaseUrl) + "/cicheto/" + id;
}


std::string
SpritzIconUrl(const std::string& id)
{
	return std::string(kSpritzBaseUrl) + "/icon/" + id;
}


bool
SafeSpritzId(const std::string& id)
{
	if (id.empty() || id.size() > 128 || id[0] == '.' || id.find("..") != std::string::npos)
		return false;
	for (unsigned char c : id)
		if (!isalnum(c) && c != '.' && c != '_' && c != '-')
			return false;
	return true;
}


bool
ReadSpritzListing(const std::string& html, std::map<std::string, std::string>& packageById)
{
	static const std::string kApp = "href=\"/app/", kFile = "class=\"repo-file\"",
		kHref = "href=\"";
	size_t pos = html.find(kApp);
	while (pos != std::string::npos) {
		size_t idStart = pos + kApp.size();
		size_t idEnd = html.find('"', idStart);
		if (idEnd == std::string::npos)
			break;
		std::string id = html.substr(idStart, idEnd - idStart);
		size_t next = html.find(kApp, idEnd);
		// the app's package file, before the next app
		size_t file = html.find(kFile, idEnd);
		if (file != std::string::npos && file < next) {
			size_t href = html.find(kHref, file);
			size_t hrefEnd = href == std::string::npos ? href
				: html.find('"', href + kHref.size());
			if (hrefEnd != std::string::npos && hrefEnd < next) {
				std::string url = html.substr(href + kHref.size(),
					hrefEnd - href - kHref.size());
				std::string name = url.substr(url.rfind('/') + 1), package, version;
				if (SafeSpritzId(id) && SafeFileName(name)
					&& SplitPackageFile(name, package, version))
					packageById.emplace(id, package);
			}
		}
		pos = next;
	}
	return !packageById.empty();
}


// text cut to at most max bytes, not inside a UTF-8 sequence
static std::string
Cut(const std::string& text, size_t max)
{
	if (text.size() <= max)
		return text;
	size_t end = max;
	while (end > 0 && ((unsigned char)text[end] & 0xc0) == 0x80)
		end--;
	return text.substr(0, end);
}


// "owner/name" with safe characters only
static bool
SafeProjectPath(const std::string& path)
{
	size_t slash = path.find('/');
	if (slash == std::string::npos || slash == 0 || slash + 1 == path.size()
		|| path.find('/', slash + 1) != std::string::npos || path.size() > 200)
		return false;
	for (unsigned char c : path)
		if (!isalnum(c) && c != '/' && c != '.' && c != '_' && c != '-')
			return false;
	return path[0] != '.' && path[slash + 1] != '.';
}


bool
ReadSpritzCicheto(const std::string& json, SpritzApp& out, std::string& error)
{
	Json j;
	if (!ParseJson(json, j) || j.type != Json::Object) {
		error = "not a cichéto";
		return false;
	}
	out = SpritzApp();
	out.id = j["id"].str;
	out.name = Trimmed(Cut(j["name"].str, 100));
	if (!SafeSpritzId(out.id) || out.name.empty()) {
		error = "a cichéto without an id or a name";
		return false;
	}
	out.summary = Trimmed(Cut(j["summary"].str, 400));
	out.description = Trimmed(Cut(j["description"].str, 20000));
	out.author = Trimmed(Cut(j["author"]["name"].str, 100));
	if (SafeWebUrl(j["homepage"].str))
		out.homepage = j["homepage"].str;
	if (SafeWebUrl(j["icon"].str))
		out.icon = j["icon"].str;
	for (const Json& c : j["categories"].items) {
		bool code = !c.str.empty() && c.str.size() <= 40;
		for (unsigned char ch : c.str)
			code = code && islower(ch);
		if (code && out.categories.size() < 8)
			out.categories.push_back(c.str);
	}
	for (const Json& s : j["screenshots"].items)
		if (SafeWebUrl(s.str) && out.screenshots.size() < 12)
			out.screenshots.push_back(s.str);
	// the stable channel's forge, for telling the project from another of the same name
	const Json& channel = j["channels"]["stable"];
	std::string source = channel["source"].str, path = channel["repo"].str;
	if (SafeProjectPath(path)) {
		if (source == "github-latest")
			out.project = "https://github.com/" + path;
		else if (source == "codeberg-latest")
			out.project = "https://codeberg.org/" + path;
		if (!out.project.empty()) {
			out.latestSource = source;
			out.latestRepo = path;
			const std::string& match = channel["match"].str;
			if (match.size() <= 200 && match.find('/') == std::string::npos)
				out.latestMatch = match;
			out.latestPrerelease = channel["prerelease"].type == Json::Bool
				&& channel["prerelease"].str == "true";
		}
	}
	return true;
}


bool
LooksLikeBitmapImage(const std::string& data)
{
	return data.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0
		|| data.compare(0, 3, "\xff\xd8\xff") == 0;
}


// the characters other than white space: a package's description is often the same
// text hard-wrapped and indented
static size_t
Letters(const std::string& text)
{
	size_t n = 0;
	for (unsigned char c : text)
		n += !isspace(c);
	return n;
}


// By its name only: repo.info's name and identifier come from Spritz Depot's server,
// which must not be able to claim another repository ("HaikuPorts") as its own
static bool
IsSpritzRepository(const PackageRecord& r)
{
	return StartsWith(r.repository, "spritz-depot");
}


static bool
SameProjectAs(const Entry& entry, const SpritzApp& app)
{
	for (const auto* urls : { &entry.urls, &entry.installedUrls })
		for (const std::string& url : *urls)
			if ((!app.homepage.empty() && SameProject(url, app.homepage))
				|| (!app.project.empty() && SameProject(url, app.project)))
				return true;
	return false;
}


std::set<std::string>
ApplySpritz(std::vector<Entry>& catalog, const SpritzCatalog& spritz,
	const std::vector<PackageRecord>& repository)
{
	std::set<std::string> applied;
	if (spritz.apps.empty())
		return applied;
	std::set<std::string> spritzRepositories;
	for (const PackageRecord& r : repository)
		if (!r.repository.empty() && IsSpritzRepository(r))
			spritzRepositories.insert(r.repository);

	for (Entry& entry : catalog) {
		if (entry.kind != Entry::RepositoryPackage)
			continue;
		auto it = spritz.apps.find(entry.name);
		if (it == spritz.apps.end())
			continue;
		const SpritzApp& app = it->second;
		bool ours = !entry.source.empty() && spritzRepositories.count(entry.source) > 0;
		if (!ours && (entry.hdsKnown || !SameProjectAs(entry, app)))
			continue;
		if (entry.hdsKnown) {
			// HaikuDepotServer's data is by name: another repository's package
			entry.rating = -1;
			entry.ratingCount = 0;
			entry.date = 0;
			entry.screenshots.clear();
			entry.categories.clear();
		}
		entry.title = app.name;
		if (ours)
			entry.source = "Spritz Depot";	// not the repository's "spritz-depot-x86_64"
		if (!app.summary.empty())
			entry.summary = app.summary;
		if (!app.description.empty() && (entry.hdsKnown
				|| Letters(app.description) >= Letters(entry.description)))
			entry.description = app.description;
		if (!app.categories.empty())
			entry.categories = app.categories;
		if (!app.author.empty())
			entry.author = app.author;
		if (!app.screenshots.empty()) {
			entry.screenshots.clear();
			for (const std::string& url : app.screenshots) {
				HdsScreenshot shot;
				shot.code = url;
				entry.screenshots.push_back(shot);
			}
		}
		applied.insert(entry.name);
	}
	return applied;
}
