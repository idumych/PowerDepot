// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "SpritzLatest.h"

#include "Spritz.h"

#include <ctype.h>


bool
SpritzLatestSource(const SpritzApp& app, Source& out)
{
	if (app.latestRepo.empty())
		return false;
	Source source;
	if (app.latestSource == "github-latest") {
		source.kind = Source::GitHub;
		source.base = "https://github.com";
	} else if (app.latestSource == "codeberg-latest") {
		source.kind = Source::Forgejo;
		source.base = "https://codeberg.org";
	} else
		return false;
	source.path = app.latestRepo;
	out = source;
	return true;
}


std::string
LatestReleasePageUrl(const Source& source)
{
	return source.WebUrl() + "/releases/latest";
}


std::string
ReleaseFeedUrl(const Source& source)
{
	return source.WebUrl() + (source.kind == Source::GitHub ? "/releases.atom" : "/releases.rss");
}


static bool
SafeTag(const std::string& tag)
{
	if (tag.empty() || tag.size() > 100 || tag[0] == '.' || tag[0] == '-')
		return false;
	for (unsigned char c : tag)
		if (!isalnum(c) && c != '.' && c != '_' && c != '+' && c != '~' && c != '-')
			return false;
	return true;
}


std::string
ReleaseByTagApiUrl(const Source& source, const std::string& tag)
{
	if (!SafeTag(tag))
		return "";
	std::string escaped;
	for (char c : tag)
		escaped += c == '+' ? std::string("%2B") : std::string(1, c);
	switch (source.kind) {
		case Source::GitHub:
			return "https://api.github.com/repos/" + source.path + "/releases/tags/" + escaped;
		case Source::Forgejo:
			return source.base + "/api/v1/repos/" + source.path + "/releases/tags/" + escaped;
		case Source::GitLab:
			break;
	}
	return "";
}


static int
HexDigit(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	c = tolower((unsigned char)c);
	return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}


std::string
TagFromReleaseUrl(const std::string& url)
{
	static const std::string kTag = "/releases/tag/";
	size_t pos = url.find(kTag);
	if (pos == std::string::npos)
		return "";
	std::string raw = url.substr(pos + kTag.size());
	size_t end = raw.find_first_of("?#");
	if (end != std::string::npos)
		raw.erase(end);
	std::string tag;
	for (size_t i = 0; i < raw.size(); i++) {
		if (raw[i] == '%') {
			if (i + 2 >= raw.size())
				return "";
			int high = HexDigit(raw[i + 1]), low = HexDigit(raw[i + 2]);
			if (high < 0 || low < 0)
				return "";
			tag += (char)(high * 16 + low);
			i += 2;
		} else
			tag += raw[i];
	}
	return SafeTag(tag) ? tag : "";
}


std::string
TagFromFeed(const std::string& xml)
{
	size_t entry = xml.find("<entry"), item = xml.find("<item");
	bool atom = entry != std::string::npos && (item == std::string::npos || entry < item);
	size_t start = atom ? entry : item;
	if (start == std::string::npos)
		return "";
	size_t end = xml.find(atom ? "</entry>" : "</item>", start);
	size_t tag = xml.find("/releases/tag/", start);
	if (end == std::string::npos || tag == std::string::npos || tag > end)
		return "";
	// the address ends at the attribute's quote, the element's '<' or an entity
	size_t urlEnd = xml.find_first_of("\"'<& \t\r\n", tag);
	if (urlEnd == std::string::npos || urlEnd > end)
		return "";
	return TagFromReleaseUrl(xml.substr(tag, urlEnd - tag));
}


std::string
TagVersion(const std::string& tag)
{
	std::string v = tag;
	if (!v.empty() && (v[0] == 'v' || v[0] == 'V'))
		v.erase(0, 1);
	size_t tilde = v.find('~');
	std::string main = v.substr(0, tilde);
	// 1, 1.2, 1.2.3, …: numbers and single dots
	if (main.empty() || !isdigit((unsigned char)main.front())
		|| !isdigit((unsigned char)main.back()) || main.find("..") != std::string::npos)
		return "";
	for (unsigned char c : main)
		if (!isdigit(c) && c != '.')
			return "";
	if (tilde != std::string::npos) {
		std::string pre = v.substr(tilde + 1);
		if (pre.empty())
			return "";
		for (unsigned char c : pre)
			if (!isalnum(c) && c != '.' && c != '_')
				return "";
	}
	return v;
}


bool
NewerThanRepository(const std::string& tagVersion, const std::string& repositoryVersion)
{
	if (tagVersion.empty() || repositoryVersion.empty())
		return false;
	std::string base = repositoryVersion;
	size_t dash = base.rfind('-');
	if (dash != std::string::npos)
		base.erase(dash);
	size_t tilde = base.find('~');
	if (tilde != std::string::npos)
		base.erase(tilde);
	return !base.empty() && CompareVersions(tagVersion, base) > 0;
}


std::string
MatchPattern(const std::string& match, const std::string& arch)
{
	std::string pattern = match;
	static const std::string kArch = "{arch}";
	for (size_t pos = pattern.find(kArch); pos != std::string::npos;
			pos = pattern.find(kArch, pos + arch.size()))
		pattern.replace(pos, kArch.size(), arch);
	return pattern;
}


bool
MatchesPattern(const std::string& name, const std::string& pattern)
{
	// glob with '*' only, by backtracking to the last star
	size_t n = 0, p = 0, star = std::string::npos, mark = 0;
	while (n < name.size()) {
		if (p < pattern.size() && pattern[p] == '*') {
			star = p++;
			mark = n;
		} else if (p < pattern.size() && pattern[p] == name[n]) {
			p++;
			n++;
		} else if (star != std::string::npos) {
			p = star + 1;
			n = ++mark;
		} else
			return false;
	}
	while (p < pattern.size() && pattern[p] == '*')
		p++;
	return p == pattern.size();
}


std::map<std::string, std::string>
ApplySpritzLatest(std::vector<Entry>& catalog,
	const std::map<std::string, std::string>& tagVersionByPackage)
{
	std::map<std::string, std::string> repositoryVersions;
	for (Entry& entry : catalog) {
		if (entry.kind != Entry::RepositoryPackage || entry.source != "Spritz Depot")
			continue;
		auto tag = tagVersionByPackage.find(entry.name);
		if (tag == tagVersionByPackage.end()
			|| !NewerThanRepository(tag->second, entry.available))
			continue;
		repositoryVersions[entry.name] = entry.available;
		entry.available = tag->second;
	}
	return repositoryVersions;
}
