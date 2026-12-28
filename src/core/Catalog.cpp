#include "Catalog.h"
#include "Defaults.h"
#include "Json.h"
#include "Source.h"
#include "Text.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <sstream>


// Digits as numbers, the rest as text, case aside: like BPrivate::NaturalCompare().
// '~' sorts before everything, even the end, as in dpkg ("1~bpo12" < "1").
static int
NaturalCompare(const std::string& a, const std::string& b)
{
	size_t i = 0, j = 0;
	while (i < a.size() || j < b.size()) {
		bool tildeA = i < a.size() && a[i] == '~', tildeB = j < b.size() && b[j] == '~';
		if (tildeA != tildeB)
			return tildeA ? -1 : 1;
		if (i == a.size() || j == b.size())
			break;
		if (isdigit((unsigned char)a[i]) && isdigit((unsigned char)b[j])) {
			while (i < a.size() && a[i] == '0') i++;
			while (j < b.size() && b[j] == '0') j++;
			size_t si = i, sj = j;
			while (i < a.size() && isdigit((unsigned char)a[i])) i++;
			while (j < b.size() && isdigit((unsigned char)b[j])) j++;
			if (i - si != j - sj)
				return i - si < j - sj ? -1 : 1;
			int diff = a.compare(si, i - si, b, sj, j - sj);
			if (diff != 0)
				return diff;
			continue;
		}
		int ca = tolower((unsigned char)a[i++]), cb = tolower((unsigned char)b[j++]);
		if (ca != cb)
			return ca - cb;
	}
	return (i < a.size()) - (j < b.size());
}


struct Version {
	std::string epoch = "0";	// Debian's "1:" before the rest outranks all of it
	std::string major, minor, micro, preRelease;
	std::string revision;	// text: Debian's "1+deb12u1" isn't just a number
};


// "[epoch:]major[.minor[.micro]][~preRelease][-revision]"; micro keeps any further dots.
static Version
SplitVersion(std::string s)
{
	Version v;
	size_t colon = s.find(':');
	if (colon != std::string::npos && colon > 0
			&& s.find_first_not_of("0123456789") == colon) {
		v.epoch = s.substr(0, colon);
		s.erase(0, colon + 1);
	}
	// "2.0.0-beta": a letter after the only '-' starts a pre-release, like '~'; with
	// another '-' ("1.0-beta1-1") the last one starts a Debian revision, as in dpkg
	size_t dash = s.find('-');
	if (dash != std::string::npos && isalpha((unsigned char)s[dash + 1])
			&& s.find('-', dash + 1) == std::string::npos) {
		v.preRelease = s.substr(dash + 1);
		s.erase(dash);
		dash = std::string::npos;
	} else {
		dash = s.rfind('-');
	}
	if (dash != std::string::npos) {
		v.revision = s.substr(dash + 1);
		s.erase(dash);
	}
	size_t tilde = s.find('~');
	if (tilde != std::string::npos) {
		v.preRelease = s.substr(tilde + 1) + (v.preRelease.empty() ? "" : "-" + v.preRelease);
		s.erase(tilde);
	}
	size_t dot = s.find('.');
	v.major = s.substr(0, dot);
	if (dot != std::string::npos) {
		size_t dot2 = s.find('.', dot + 1);
		v.minor = s.substr(dot + 1, dot2 == std::string::npos ? std::string::npos : dot2 - dot - 1);
		if (dot2 != std::string::npos)
			v.micro = s.substr(dot2 + 1);
	}
	return v;
}


int
CompareVersions(const std::string& a, const std::string& b)
{
	Version va = SplitVersion(a), vb = SplitVersion(b);
	int diff = NaturalCompare(va.epoch, vb.epoch);
	if (diff == 0)
		diff = NaturalCompare(va.major, vb.major);
	if (diff == 0)
		diff = NaturalCompare(va.minor, vb.minor);
	if (diff == 0)
		diff = NaturalCompare(va.micro, vb.micro);
	if (diff != 0)
		return diff;
	if (va.preRelease.empty() != vb.preRelease.empty())
		return va.preRelease.empty() ? 1 : -1;
	diff = NaturalCompare(va.preRelease, vb.preRelease);
	if (diff != 0)
		return diff;
	const std::string &ra = va.revision, &rb = vb.revision;
	// "1.0.0-beta": a pre-release, before "1.0.0" and every "1.0.0-N" (else order is circular)
	bool letterA = !ra.empty() && !isdigit((unsigned char)ra[0]);
	bool letterB = !rb.empty() && !isdigit((unsigned char)rb[0]);
	if (letterA != letterB)
		return letterA ? -1 : 1;
	// none is 0 ("1.0" == "1.0-0"); digits compare as numbers of any length
	return NaturalCompare(ra.empty() ? "0" : ra, rb.empty() ? "0" : rb);
}


bool
LooksLikeApp(const std::string& name)
{
	for (const char* end : {"_devel", "_debuginfo", "_source", "_doc", "_docs", "font", "fonts"})
		if (EndsWith(name, end))
			return false;
	return name.compare(0, 3, "lib") != 0 && name.find("_font") == std::string::npos
		&& name != "haiku" && name.compare(0, 6, "haiku_") != 0;
}


int
CompareReleaseVersion(const std::string& installed, const std::string& release)
{
	size_t colon = installed.find(':');
	bool epoch = colon != std::string::npos && colon > 0
		&& installed.find_first_not_of("0123456789") == colon;
	if (!epoch || release.find(':') != std::string::npos)
		return CompareVersions(installed, release);
	return CompareVersions(installed, installed.substr(0, colon + 1) + release);
}


bool
Entry::UpdateAvailable() const
{
	// a forge release's version is from its file name (no epoch); a repository's isn't
	return !held && !installed.empty() && !available.empty()
		&& (kind == ForgeApp ? CompareReleaseVersion(installed, available)
			: CompareVersions(installed, available)) < 0;
}


static void
SortByTitle(std::vector<Entry>& entries)
{
	std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
		std::string ta = Lower(a.title), tb = Lower(b.title);
		return ta != tb ? ta < tb : a.name < b.name;
	});
}


static Entry
FromRecord(const PackageRecord& r)
{
	Entry e;
	e.name = e.title = r.name;
	e.summary = r.summary;
	e.description = r.description;
	e.source = r.repository;
	e.size = r.size;
	e.urls = r.urls;
	if (!r.copyrights.empty())
		e.author = CopyrightHolder(r.copyrights[0]);
	return e;
}


std::vector<Entry>
MergeCatalog(const std::vector<PackageRecord>& repository,
	const std::vector<PackageRecord>& installed,
	const std::map<std::string, HdsPackage>& hds)
{
	std::map<std::string, Entry> byName;
	std::map<std::string, const PackageRecord*> chosen;		// the record each entry is from
	// the newest version each vendor offers of each name: a vendor change only when
	// another vendor's is strictly newer than the installed one's vendor's
	std::map<std::pair<std::string, std::string>, std::string> newestByVendor;
	for (const PackageRecord& r : repository) {
		std::string& newest = newestByVendor[{ r.name, r.vendor }];
		if (newest.empty() || CompareVersions(r.version, newest) > 0)
			newest = r.version;
	}
	for (const PackageRecord& r : repository) {
		auto it = byName.find(r.name);
		if (it != byName.end()) {
			int order = CompareVersions(r.version, it->second.available);
			if (order < 0 || (order == 0 && r.priority >= chosen[r.name]->priority))
				continue;
		}
		Entry e = FromRecord(r);
		e.available = r.version;
		byName[r.name] = std::move(e);
		chosen[r.name] = &r;
	}
	std::map<std::string, const PackageRecord*> newestOffered = chosen;
	for (const PackageRecord& r : installed) {
		auto it = byName.find(r.name);
		if (it == byName.end()) {
			it = byName.emplace(r.name, FromRecord(r)).first;
			chosen[r.name] = &r;
		} else if (chosen[r.name]->providesApp < 0)
			chosen[r.name] = &r;	// it knows the provides, the repository's doesn't
		it->second.installed = r.version;
		it->second.installedUrls = r.urls;
		// the newest is another vendor's: pkgman installs it only as a file
		auto offered = newestOffered.find(r.name);
		const PackageRecord* newest = offered != newestOffered.end() ? offered->second : nullptr;
		if (newest != nullptr && !r.vendor.empty() && !newest->vendor.empty()
			&& newest->vendor != r.vendor && !newest->repository.empty()) {
			auto same = newestByVendor.find({ r.name, r.vendor });
			if (same == newestByVendor.end()
				|| CompareVersions(newest->version, same->second) > 0) {
				it->second.otherVendor = true;
				it->second.vendorChangeUrl = newest->fileUrl;	// "" when it can't be fetched
			}
		}
	}

	std::vector<Entry> entries;
	entries.reserve(byName.size());
	for (auto& [name, e] : byName) {
		auto it = hds.find(name);
		if (it == hds.end()) {
			int providesApp = chosen[name]->providesApp;
			e.desktop = providesApp < 0 ? LooksLikeApp(name) : providesApp > 0;
		} else {
			// HDS's texts are in the user's language
			const HdsPackage& p = it->second;
			e.hdsKnown = true;
			if (!p.title.empty())
				e.title = p.title;
			if (!p.summary.empty())
				e.summary = p.summary;
			if (!p.description.empty())
				e.description = p.description;
			if (e.size == 0)
				e.size = p.size;
			e.categories = p.categories;
			e.screenshots = p.screenshots;
			e.rating = p.rating;
			e.ratingCount = p.ratingCount;
			e.desktop = p.desktop;
			e.prominence = p.prominence;
			// HDS's version is the newest it knows; another version's date would mislead
			if (p.version == e.available)
				e.date = p.date;
		}
		entries.push_back(std::move(e));
	}
	SortByTitle(entries);
	return entries;
}


static bool
AnySameProject(const std::vector<std::string>& urls, const std::string& address)
{
	for (const std::string& url : urls)
		if (SameProject(url, address))
			return true;
	return false;
}


static bool
ShareUrl(const std::vector<std::string>& a, const std::vector<std::string>& b)
{
	for (const std::string& url : a)
		if (std::find(b.begin(), b.end(), url) != b.end())
			return true;
	return false;
}


void
MergeForgeApps(std::vector<Entry>& catalog, const std::vector<Entry>& forgeApps)
{
	for (const Entry& app : forgeApps) {
		Entry entry = app;
		entry.kind = Entry::ForgeApp;
		auto it = std::find_if(catalog.begin(), catalog.end(), [&](const Entry& e) {
			return e.kind == Entry::ForgeApp && e.address == app.address;
		});
		if (it != catalog.end()) {
			*it = std::move(entry);
			continue;
		}
		auto named = app.name.empty() ? catalog.end()
			: std::find_if(catalog.begin(), catalog.end(), [&](const Entry& e) {
				return e.kind == Entry::RepositoryPackage && e.name == app.name;
			});
		if (named == catalog.end()) {
			catalog.push_back(std::move(entry));
			continue;
		}
		Entry& other = *named;
		// installed but in no repository: that's the forge app's package
		bool same = other.available.empty() || AnySameProject(other.urls, app.address);
		if (same) {
			// the package's own words (or HaikuDepotServer's) beat "owner/repo on GitHub"
			if (!other.summary.empty())
				entry.summary = other.summary;
			if (entry.description.empty())
				entry.description = other.description;
			if (entry.date == 0 && entry.available == other.available)
				entry.date = other.date;
			if (other.hdsKnown) {
				if (!other.title.empty())
					entry.title = other.title;
				entry.categories = other.categories;
				entry.screenshots = other.screenshots;
				entry.rating = other.rating;
				entry.ratingCount = other.ratingCount;
				entry.prominence = std::min(entry.prominence, other.prominence);
				entry.hdsKnown = true;
			}
			other = std::move(entry);
			continue;
		}
		// two projects, one package name: the installed package is one of them
		if (!other.installed.empty()) {
			bool repositorys = !AnySameProject(other.installedUrls, app.address)
				&& ShareUrl(other.installedUrls, other.urls);
			if (repositorys)
				entry.installed.clear();
			else
				other.installed.clear();
		}
		catalog.push_back(std::move(entry));
	}
	SortByTitle(catalog);
}


std::vector<PackageRecord>
ReadDpkgPackages(const std::string& output)
{
	std::vector<PackageRecord> records;
	std::istringstream lines(output);
	std::string line;
	while (std::getline(lines, line)) {
		std::vector<std::string> fields;
		std::istringstream parts(line);
		std::string field;
		while (std::getline(parts, field, '\t'))
			fields.push_back(field);
		if (fields.size() < 3 || fields[0] != "installed" || fields[1].empty())
			continue;
		fields.resize(6);
		PackageRecord r;
		r.name = fields[1];
		r.version = fields[2];
		std::string maintainer = fields[3].substr(0, fields[3].find('<'));
		while (!maintainer.empty() && maintainer.back() == ' ')
			maintainer.pop_back();
		if (!maintainer.empty())
			r.copyrights.push_back(maintainer);
		if (!fields[4].empty())
			r.urls.push_back(fields[4]);
		r.summary = fields[5];
		records.push_back(r);
	}
	return records;
}


// "Key: value" fields of one control-file stanza; continuation lines (starting with a
// space) are added to the last field, a line each.
static std::map<std::string, std::string>
Stanza(std::istream& in)
{
	std::map<std::string, std::string> fields;
	std::string line, key;
	while (std::getline(in, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.empty()) {
			if (fields.empty())
				continue;	// blank lines between stanzas
			break;
		}
		if (line[0] == ' ' || line[0] == '\t') {
			if (!key.empty())
				fields[key] += "\n" + line.substr(1);
			continue;
		}
		size_t colon = line.find(':');
		if (colon == std::string::npos)
			continue;
		key = line.substr(0, colon);
		size_t start = line.find_first_not_of(" \t", colon + 1);
		fields[key] = start == std::string::npos ? "" : line.substr(start);
	}
	return fields;
}


// Debian's rule for a package name: [a-z0-9][a-z0-9+.-]+
static bool
DebianPackageName(const std::string& name)
{
	if (name.size() < 2 || !(islower((unsigned char)name[0]) || isdigit((unsigned char)name[0])))
		return false;
	for (unsigned char c : name)
		if (!(islower(c) || isdigit(c) || c == '+' || c == '.' || c == '-'))
			return false;
	return true;
}


std::vector<PackageRecord>
ReadAptPackages(const std::string& text, const std::string& repository)
{
	static const std::vector<std::string> kNoApp = { "libs", "libdevel", "oldlibs", "debug",
		"doc", "devel", "fonts", "kernel", "x11" };
	std::vector<PackageRecord> records;
	std::istringstream in(text);
	while (in) {
		std::map<std::string, std::string> f = Stanza(in);
		if (f["Package"].empty() || f["Version"].empty())
			continue;
		PackageRecord r;
		r.name = f["Package"];
		// passed to the root helper later: Debian's own name rule, so never an option
		if (!DebianPackageName(r.name))
			continue;
		r.version = f["Version"];
		r.repository = r.repositoryIdentifier = repository;
		std::string description = f["Description"];
		size_t nl = description.find('\n');
		r.summary = description.substr(0, nl);
		if (nl != std::string::npos) {
			// Debian's description: " ." is an empty line
			std::istringstream lines(description.substr(nl + 1));
			std::string line;
			while (std::getline(lines, line)) {
				if (!r.description.empty())
					r.description += "\n";
				if (line != ".")
					r.description += line;
			}
		}
		r.size = atoll(f["Size"].c_str());
		if (!f["Homepage"].empty())
			r.urls.push_back(f["Homepage"]);
		std::string maintainer = f["Maintainer"].substr(0, f["Maintainer"].find('<'));
		while (!maintainer.empty() && maintainer.back() == ' ')
			maintainer.pop_back();
		if (!maintainer.empty())
			r.copyrights.push_back(maintainer);
		std::string section = f["Section"].substr(f["Section"].rfind('/') + 1);
		if (std::find(kNoApp.begin(), kNoApp.end(), section) != kNoApp.end()
				|| EndsWith(r.name, "-dbgsym"))
			r.providesApp = 0;
		records.push_back(std::move(r));
	}
	return records;
}


void
ReadAptRelease(const std::string& text, std::string& origin, std::string& suite)
{
	std::istringstream in(text);
	std::map<std::string, std::string> f = Stanza(in);
	if (f.count("Origin") == 0 && in)
		f = Stanza(in);		// InRelease: the signature's header, a blank line, the fields
	origin = f["Origin"];
	suite = f["Suite"];
}


bool
ReadStoreCatalog(const std::string& json, std::map<std::string, HdsPackage>& packages,
	std::vector<HdsCategory>& categories, std::map<std::string, std::string>& icons,
	std::string& error)
{
	Json root;
	if (!ParseJson(json, root) || root["entries"].type != Json::Array) {
		error = "The Store's catalog can't be read.";
		return false;
	}
	for (const Json& entry : root["entries"].items) {
		if (entry["origin"].str != "native" || entry["kind"].str != "app")
			continue;
		std::string category = entry["category"].str;
		std::string code = Lower(category);
		if (!code.empty() && std::none_of(categories.begin(), categories.end(),
				[&](const HdsCategory& c) { return c.code == code; }))
			categories.push_back({ code, category });
		for (const Json& name : entry["packages"].items) {
			if (name.str.empty())
				continue;
			HdsPackage& p = packages[name.str];
			p.name = name.str;
			p.title = entry["name"].str;
			p.summary = entry["summary"].str;
			if (!code.empty())
				p.categories = { code };
			p.desktop = p.nativeDesktop = true;
			if (!entry["icon"].str.empty())
				icons[name.str] = entry["icon"].str;
		}
	}
	return true;
}


void
FindDpkgApp(const std::string& list, std::string& app, std::string& link)
{
	app.clear();
	link.clear();
	static const std::string kApps = "/system/apps/", kMenu = "/system/data/deskbar/menu/";
	std::istringstream lines(list);
	std::string line;
	while (std::getline(lines, line)) {
		if (app.empty() && line.compare(0, kApps.size(), kApps) == 0
				&& line.size() > kApps.size() && line.find('/', kApps.size()) == std::string::npos)
			app = line;
		else if (link.empty() && line.compare(0, kMenu.size(), kMenu) == 0
				&& line.find('/', kMenu.size()) != std::string::npos
				&& line.back() != '/')
			link = line;
	}
}


std::string
CopyrightHolder(const std::string& copyright)
{
	std::string s = copyright;
	// the words and signs before the name, then the years ("2015-2021, ")
	for (bool more = true; more; ) {
		more = false;
		size_t start = s.find_first_not_of(" \t,;-");
		s.erase(0, start == std::string::npos ? s.size() : start);
		for (const char* prefix : { "copyright", "(c)", "\xc2\xa9" }) {
			size_t n = strlen(prefix);
			if (s.size() >= n && strncasecmp(s.c_str(), prefix, n) == 0) {
				s.erase(0, n);
				more = true;
			}
		}
		size_t digits = 0;
		while (digits < s.size() && isdigit((unsigned char)s[digits]))
			digits++;
		if (digits == 4 && (s.size() == 4 || !isalpha((unsigned char)s[4]))) {
			s.erase(0, 4);
			more = true;
		}
	}
	while (!s.empty() && isspace((unsigned char)s.back()))
		s.pop_back();
	return s;
}


bool
Matches(const Entry& entry, Show show, const std::string& category,
	const std::string& query)
{
	switch (show) {
		case Show::Featured:
			// HaikuDepot's "prominent" cut-off
			if (entry.prominence > 200)
				return false;
			break;
		case Show::Apps:
			if (!entry.desktop && entry.kind != Entry::ForgeApp)
				return false;
			break;
		case Show::AllPackages:
			break;
		case Show::Installed:
			if (entry.installed.empty())
				return false;
			break;
		case Show::Updates:
			if (!entry.UpdateAvailable())
				return false;
			break;
		case Show::PowerApps:
			// a forge app's address, or a repository package's homepage (Spritz Depot's)
			if (!IsDefaultApp(entry.address)
				&& std::none_of(entry.urls.begin(), entry.urls.end(), IsDefaultApp))
				return false;
			break;
	}
	if (!category.empty()
		&& std::find(entry.categories.begin(), entry.categories.end(), category)
			== entry.categories.end())
		return false;

	std::istringstream words(Lower(query));
	std::string word, text, description;
	bool haveText = false;
	while (words >> word) {
		if (!haveText) {
			text = Lower(entry.name + "\n" + entry.title + "\n" + entry.summary);
			description = Lower(entry.description);
			haveText = true;
		}
		if (text.find(word) == std::string::npos
			&& (word.size() < 3 || description.find(word) == std::string::npos))
			return false;
	}
	return true;
}


int
SearchRank(const Entry& entry, const std::string& query)
{
	std::istringstream split(Lower(query));
	std::vector<std::string> words;
	std::string word;
	while (split >> word)
		words.push_back(word);
	if (words.empty())
		return 0;
	std::string text;
	for (size_t i = 0; i < words.size(); i++)
		text += (i > 0 ? " " : "") + words[i];
	std::string name = Lower(entry.name), title = Lower(entry.title);
	if (name == text || title == text)
		return 0;
	if (name.compare(0, text.size(), text) == 0 || title.compare(0, text.size(), text) == 0)
		return 1;
	if (name.find(text) != std::string::npos || title.find(text) != std::string::npos)
		return 2;
	for (const std::string& w : words) {
		if (name.find(w) == std::string::npos && title.find(w) == std::string::npos)
			return 4;
	}
	return 3;
}
