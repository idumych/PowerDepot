#include "Source.h"

#include "Json.h"
#include "Text.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>


static bool
SafePart(const std::string& s)
{
	if (s.empty() || s[0] == '.')
		return false;
	for (unsigned char c : s)
		if (!isalnum(c) && c != '.' && c != '_' && c != '-')
			return false;
	return true;
}


std::string
GitLabId(const std::string& path)
{
	std::string id;
	for (char c : path)
		id += c == '/' ? std::string("%2F") : std::string(1, c);
	return id;
}


std::string
Source::ApiUrl() const
{
	switch (kind) {
		case GitHub:
			return "https://api.github.com/repos/" + path + "/releases/latest";
		case GitLab:
			return base + "/api/v4/projects/" + GitLabId(path) + "/releases/permalink/latest";
		case Forgejo:
			return base + "/api/v1/repos/" + path + "/releases/latest";
	}
	return "";
}


bool
ParseSource(const std::string& address, Source& out, std::string& error)
{
	std::string a = address;
	while (!a.empty() && isspace((unsigned char)a.back())) a.pop_back();
	while (!a.empty() && isspace((unsigned char)a.front())) a.erase(0, 1);

	std::string scheme = "https://";
	size_t pos = a.find("://");
	if (pos != std::string::npos) {
		scheme = Lower(a.substr(0, pos + 3));
		if (scheme != "https://" && scheme != "http://") {
			error = "Only http and https addresses are supported.";
			return false;
		}
		a.erase(0, pos + 3);
	}

	// Split into segments, dropping empty ones and anything after a "-" (GitLab's
	// /-/releases), "releases", "tree" and so on.
	std::vector<std::string> parts;
	size_t start = 0;
	while (start <= a.size()) {
		size_t end = a.find_first_of("/?#", start);
		if (end == std::string::npos) end = a.size();
		std::string part = a.substr(start, end - start);
		if (!part.empty()) parts.push_back(part);
		if (end == a.size() || a[end] != '/') break;
		start = end + 1;
	}

	Source s;
	std::string host;
	if (parts.size() == 2 && parts[0].find('.') == std::string::npos) {
		host = "github.com";	// owner/repo
	} else if (!parts.empty()) {
		host = parts[0];
		parts.erase(parts.begin());
	}
	for (char c : host)
		if (!isalnum((unsigned char)c) && c != '.' && c != '-' && c != ':') {
			error = "That address has an invalid host name.";
			return false;
		}
	host = Lower(host);	// host names aren't case-sensitive; owner/repo keep theirs
	if (host.compare(0, 4, "www.") == 0) host.erase(0, 4);

	if (host == "github.com") s.kind = Source::GitHub;
	else if (host.compare(0, 7, "gitlab.") == 0) s.kind = Source::GitLab;
	else s.kind = Source::Forgejo;

	size_t keep = 2;
	if (s.kind == Source::GitLab) {
		keep = 0;
		// "-" (/-/releases) or, after group/repo, a page inside the project (/tree/main);
		// releases, tags and issues live under /-/, so they can be project names
		static const std::set<std::string> pages = { "tree", "blob" };
		while (keep < parts.size() && parts[keep] != "-"
			&& (keep < 2 || pages.count(parts[keep]) == 0))
			keep++;
	}
	if (parts.size() < 2 || keep < 2) {
		error = "Enter a project address such as https://github.com/owner/project.";
		return false;
	}
	parts.resize(keep);
	if (EndsWith(parts.back(), ".git")) parts.back().resize(parts.back().size() - 4);
	for (const std::string& part : parts) {
		if (!SafePart(part)) {
			error = "That project address has characters a project name can't have.";
			return false;
		}
		s.path += (s.path.empty() ? "" : "/") + part;
	}
	s.base = (s.kind == Source::GitHub ? std::string("https://") : scheme) + host;
	out = s;
	return true;
}


std::string
ClipboardAddress(const std::string& text)
{
	size_t start = text.find_first_not_of(" \t\r\n");
	if (start == std::string::npos)
		return "";
	size_t end = text.find_last_not_of(" \t\r\n");
	std::string a = text.substr(start, end - start + 1);
	if (a.compare(0, 8, "https://") != 0 && a.compare(0, 7, "http://") != 0)
		return "";
	for (unsigned char c : a)
		if (isspace(c) || c < 32)
			return "";
	Source source;
	std::string error;
	return ParseSource(a, source, error) ? a : "";
}


bool
SafeFileName(const std::string& name)
{
	if (name.empty() || name.size() > 200 || name[0] == '.')
		return false;
	for (unsigned char c : name)
		if (!isalnum(c) && c != '.' && c != '_' && c != '+' && c != '~' && c != '-')
			return false;
	return true;
}


bool
SplitPackageFile(const std::string& file, std::string& package, std::string& version)
{
	// Debian's names and versions have no '_', Haiku's no '-'
	char separator = EndsWith(file, ".deb") ? '_' : '-';
	if (!EndsWith(file, ".hpkg") && separator != '_')
		return false;
	size_t first = file.find(separator);
	size_t last = file.rfind(separator);
	if (first == std::string::npos || first == 0 || last <= first + 1)
		return false;
	package = file.substr(0, first);
	version = file.substr(first + 1, last - first - 1);
	return true;
}


static std::string
Simple(const std::string& name)
{
	std::string out;
	for (unsigned char c : name)
		if (isalnum(c))
			out += tolower(c);
	return out;
}


// 1 when name is a package to install for arch, 2 when it's one for any architecture,
// 0 when it's neither (or a _devel, _debuginfo… package); package gets its name.
static int
InstallableKind(const std::string& n, const std::string& arch, std::string& package)
{
	std::string version;
	if (!SafeFileName(n) || !SplitPackageFile(n, package, version))
		return 0;
	if (EndsWith(package, "_devel") || EndsWith(package, "_debuginfo")
		|| EndsWith(package, "_source") || EndsWith(package, "-dev")
		|| EndsWith(package, "-dbg") || EndsWith(package, "-dbgsym"))
		return 0;
	if (EndsWith(n, "-" + arch + ".hpkg") || EndsWith(n, "_" + arch + ".deb"))
		return 1;
	if (EndsWith(n, "-any.hpkg") || EndsWith(n, "_all.deb"))
		return 2;
	return 0;
}


int
PickAsset(const std::vector<std::string>& names, const std::string& arch,
	const std::string& project)
{
	const std::string wanted = Simple(project);
	int forArch = -1, namedForArch = -1, any = -1, namedAny = -1;
	for (size_t i = 0; i < names.size(); i++) {
		std::string package;
		int kind = InstallableKind(names[i], arch, package);
		const bool named = !wanted.empty() && Simple(package) == wanted;
		if (kind == 1) {
			if (forArch < 0) forArch = i;
			if (named && namedForArch < 0) namedForArch = i;
		} else if (kind == 2) {
			if (any < 0) any = i;
			if (named && namedAny < 0) namedAny = i;
		}
	}
	if (namedForArch >= 0) return namedForArch;
	if (forArch >= 0) return forArch;
	return namedAny >= 0 ? namedAny : any;
}


std::vector<int>
OtherAssets(const std::vector<std::string>& names, const std::string& arch, int chosen)
{
	std::vector<int> others;
	std::string chosenPackage, package;
	if (chosen >= 0 && chosen < (int)names.size())
		InstallableKind(names[chosen], arch, chosenPackage);
	for (size_t i = 0; i < names.size(); i++) {
		// the chosen package's other copy (its -any build beside the arch's) isn't one
		if ((int)i != chosen && InstallableKind(names[i], arch, package) != 0
			&& package != chosenPackage)
			others.push_back(i);
	}
	return others;
}


std::string
ResolvableName(const std::string& text)
{
	std::string name = Trimmed(text);
	return Trimmed(name.substr(0, name.find_first_of(" \t<>=(")));
}


std::vector<std::string>
SplitRelations(const std::string& field)
{
	std::vector<std::string> entries;
	size_t start = 0;
	while (start <= field.size()) {
		size_t comma = field.find(',', start);
		std::string entry = Trimmed(field.substr(start,
			comma == std::string::npos ? std::string::npos : comma - start));
		if (!entry.empty())
			entries.push_back(entry);
		if (comma == std::string::npos)
			break;
		start = comma + 1;
	}
	return entries;
}


std::vector<size_t>
NeededPackages(const PackageNeeds& package, const std::vector<PackageNeeds>& others,
	const std::vector<std::string>& installedProvides,
	const std::vector<std::string>& installedNames)
{
	// names only: a release "foo" doesn't update foo-ng just because foo-ng provides foo
	std::set<std::string> installed;
	for (const std::string& name : installedNames)
		installed.insert(ResolvableName(name));
	// only a release package that updates an installed one replaces what that one provides
	std::set<std::string> offered;
	for (const PackageNeeds& other : others) {
		if (installed.count(ResolvableName(other.name)) == 0)
			continue;
		offered.insert(ResolvableName(other.name));
		for (const std::string& provide : other.provides)
			offered.insert(ResolvableName(provide));
	}
	std::set<std::string> provided;
	// what the system has already, unless the release updates it (its update's own companion)
	for (const std::string& provide : installedProvides)
		if (offered.count(ResolvableName(provide)) == 0)
			provided.insert(ResolvableName(provide));
	std::vector<std::string> pending;
	std::vector<size_t> chosen;
	auto add = [&](const PackageNeeds& p) {
		provided.insert(ResolvableName(p.name));
		for (const std::string& provide : p.provides)
			provided.insert(ResolvableName(provide));
		pending.insert(pending.end(), p.depends.begin(), p.depends.end());
	};
	add(package);
	// a requirement left unmet can be met by a package chosen later: look again
	// until a pass chooses nothing
	for (bool changed = true; changed;) {
		changed = false;
		std::vector<std::string> requirements;
		requirements.swap(pending);
		for (const std::string& requirement : requirements) {
			std::vector<std::string> alternatives;
			size_t start = 0;
			for (size_t bar; (bar = requirement.find('|', start)) != std::string::npos;
					start = bar + 1)
				alternatives.push_back(ResolvableName(requirement.substr(start, bar - start)));
			alternatives.push_back(ResolvableName(requirement.substr(start)));
			bool met = false;
			for (const std::string& name : alternatives)
				met = met || (!name.empty() && provided.count(name) > 0);
			if (met)
				continue;
			for (size_t i = 0; i < others.size() && !met; i++) {
				if (std::find(chosen.begin(), chosen.end(), i) != chosen.end())
					continue;
				std::set<std::string> offers = { ResolvableName(others[i].name) };
				for (const std::string& provide : others[i].provides)
					offers.insert(ResolvableName(provide));
				for (const std::string& name : alternatives)
					met = met || (!name.empty() && offers.count(name) > 0);
				if (met) {
					chosen.push_back(i);
					add(others[i]);
					changed = true;
				}
			}
			if (!met)
				pending.push_back(requirement);
		}
		if (!changed)
			pending.clear();
	}
	return chosen;
}


bool
ReadRelease(Source::Kind kind, const std::string& text, const std::string& arch,
	Release& out, std::string& error, const std::string& project, bool allowHttp)
{
	Json json;
	if (!ParseJson(text, json) || json.type != Json::Object) {
		error = "The server's answer wasn't a release.";
		return false;
	}
	Release r;
	r.tag = json["tag_name"].str;
	if (r.tag.empty()) {
		error = "The project has no releases.";
		return false;
	}
	if (r.tag.size() > 200) {	// kept in settings and shown
		error = "The latest release's name is too long.";
		return false;
	}

	std::vector<std::string> names, urls;
	std::vector<long long> sizes;
	if (kind == Source::GitLab) {
		r.page = json["_links"]["self"].str;
		for (const Json& link : json["assets"]["links"].items) {
			names.push_back(link["name"].str);
			urls.push_back(!link["direct_asset_url"].str.empty()
				? link["direct_asset_url"].str : link["url"].str);
			sizes.push_back(0);
		}
	} else {
		r.page = json["html_url"].str;
		for (const Json& asset : json["assets"].items) {
			names.push_back(asset["name"].str);
			urls.push_back(asset["browser_download_url"].str);
			sizes.push_back(std::max(0LL, std::atoll(asset["size"].str.c_str())));
		}
	}

	int i = PickAsset(names, arch, project);
	if (i < 0) {
		error = "The latest release (" + r.tag + ") has no package for " + arch + ".";
		return false;
	}
	const std::string& url = urls[i];
	if (StartsWith(url, "http://") && !allowHttp) {
		error = "The package's download address isn't secure (http).";
		return false;
	}
	if (!SafeWebUrl(url)) {
		error = "The package's download address isn't a web address.";
		return false;
	}
	// opened in the browser and kept in settings: only a web address
	if (!SafeWebUrl(r.page))
		r.page.clear();
	r.assetName = names[i];
	r.assetUrl = url;
	r.size = sizes[i];
	r.date = ParseIsoTime(json[kind == Source::GitLab ? "released_at" : "published_at"].str);
	// the same rules for their addresses, but one that breaks them is just left out
	for (int other : OtherAssets(names, arch, i)) {
		const std::string& address = urls[other];
		// a bounded few: they're saved in settings with the app
		if (r.others.size() < 20 && SafeWebUrl(address)
				&& (StartsWith(address, "https://") || allowHttp))
			r.others.push_back({ names[other], address, sizes[other] });
	}
	r.othersRead = true;
	SplitPackageFile(r.assetName, r.package, r.version);
	out = r;
	return true;
}


long long
ParseIsoTime(const std::string& text)
{
	int y, mo, d, h, mi, s, n = 0;
	if (sscanf(text.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d%n", &y, &mo, &d, &h, &mi, &s, &n) != 6
		|| mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 60)
		return 0;
	// skip fractions of a second, then the zone: Z, +hh:mm or -hh:mm
	const char* zone = text.c_str() + n;
	if (*zone == '.')
		while (isdigit((unsigned char)*++zone)) {}
	long long offset = 0;
	int oh, om;
	if ((*zone == '+' || *zone == '-') && sscanf(zone + 1, "%2d:%2d", &oh, &om) == 2)
		offset = (*zone == '+' ? 1 : -1) * (oh * 3600LL + om * 60);
	else if (*zone != 'Z')
		return 0;
	// days since 1970-01-01 (Howard Hinnant's days_from_civil)
	y -= mo <= 2;
	long long era = (y >= 0 ? y : y - 399) / 400;
	long long yoe = y - era * 400;
	long long doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	long long days = era * 146097 + doe - 719468;
	return days * 86400 + h * 3600 + mi * 60 + s - offset;
}


std::string
ProjectPackageName(const std::string& project)
{
	std::string name;
	for (char c : project)
		if (c != '-')
			name += tolower((unsigned char)c);
	return name;
}


std::string
ProjectKey(const std::string& url)
{
	std::string key = url;
	size_t scheme = key.find("://");
	if (scheme != std::string::npos)
		key.erase(0, scheme + 3);
	for (char& c : key)
		c = tolower((unsigned char)c);
	if (key.compare(0, 4, "www.") == 0)
		key.erase(0, 4);
	while (!key.empty() && key.back() == '/')
		key.pop_back();
	if (key.size() > 4 && key.compare(key.size() - 4, 4, ".git") == 0)
		key.resize(key.size() - 4);
	return key;
}


bool
SameProject(const std::string& url, const std::string& address)
{
	std::string u = ProjectKey(url), a = ProjectKey(address);
	// a project is at least host/owner/name: a bare host must not match every project on it
	if (a.empty() || std::count(a.begin(), a.end(), '/') < 2)
		return false;
	return u == a || (u.size() > a.size() && u.compare(0, a.size(), a) == 0
		&& (u[a.size()] == '/' || u[a.size()] == '#' || u[a.size()] == '?'));
}
