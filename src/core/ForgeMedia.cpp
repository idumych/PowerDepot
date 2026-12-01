// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "ForgeMedia.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <strings.h>


static std::string
Lower(std::string s)
{
	for (char& c : s)
		c = tolower((unsigned char)c);
	return s;
}


static bool
StartsWith(const std::string& s, const char* start)
{
	return s.compare(0, strlen(start), start) == 0;
}


static std::string
GitLabId(const std::string& path)
{
	std::string id;
	for (char c : path)
		id += c == '/' ? std::string("%2F") : std::string(1, c);
	return id;
}


std::string
ReadmeUrl(const Source& source)
{
	switch (source.kind) {
		case Source::GitHub:
			return "https://api.github.com/repos/" + source.path + "/readme";
		case Source::GitLab:
			return source.base + "/api/v4/projects/" + GitLabId(source.path)
				+ "/repository/files/README.md/raw?ref=HEAD";
		case Source::Forgejo:
			return source.base + "/api/v1/repos/" + source.path + "/raw/README.md";
	}
	return "";
}


std::string
RawBaseUrl(const Source& source)
{
	switch (source.kind) {
		case Source::GitHub:
			return "https://raw.githubusercontent.com/" + source.path + "/HEAD/";
		case Source::GitLab:
			return source.base + "/" + source.path + "/-/raw/HEAD/";
		case Source::Forgejo:
			return source.base + "/api/v1/repos/" + source.path + "/raw/";
	}
	return "";
}


// A path inside the repository, from the root, without "." and ".." (which stop at
// the root).
static std::string
Normalize(const std::string& path)
{
	std::vector<std::string> parts;
	size_t start = 0;
	while (start <= path.size()) {
		size_t end = path.find('/', start);
		if (end == std::string::npos)
			end = path.size();
		std::string part = path.substr(start, end - start);
		if (part == "..") {
			if (!parts.empty())
				parts.pop_back();
		} else if (!part.empty() && part != ".")
			parts.push_back(part);
		start = end + 1;
	}
	std::string out;
	for (const std::string& part : parts)
		out += (out.empty() ? "" : "/") + part;
	return out;
}


static std::string
DecodeEntities(std::string s)
{
	static const std::pair<const char*, const char*> kEntities[] = {
		{ "&amp;", "&" }, { "&quot;", "\"" }, { "&#39;", "'" }, { "&lt;", "<" },
		{ "&gt;", ">" } };
	for (const auto& entity : kEntities) {
		size_t at;
		while ((at = s.find(entity.first)) != std::string::npos)
			s.replace(at, strlen(entity.first), entity.second);
	}
	return s;
}


// link as an absolute address, "" when it isn't one Power Depot would fetch.
static std::string
Resolve(std::string link, const Source& source)
{
	while (!link.empty() && isspace((unsigned char)link.front()))
		link.erase(0, 1);
	while (!link.empty() && isspace((unsigned char)link.back()))
		link.pop_back();
	if (link.size() >= 2 && link.front() == '<' && link.back() == '>')
		link = link.substr(1, link.size() - 2);
	if (link.empty() || link[0] == '#')
		return "";
	for (char c : link)
		if (isspace((unsigned char)c) || (unsigned char)c < 0x20)
			return "";
	if (StartsWith(link, "//"))
		link = "https:" + link;

	size_t colon = link.find(':');
	size_t slash = link.find('/');
	bool hasScheme = colon != std::string::npos
		&& (slash == std::string::npos || colon < slash);
	if (!hasScheme) {
		// relative to the README, which is at the repository's root
		return RawBaseUrl(source) + Normalize(link);
	}

	std::string lower = Lower(link);
	if (!StartsWith(lower, "https://") && !StartsWith(lower, "http://"))
		return "";
	// a file's page on GitHub, github.com/OWNER/REPO/blob/REF/PATH (or /raw/): its
	// raw file
	if (StartsWith(lower, "https://github.com/")) {
		std::string rest = link.substr(19);
		std::vector<std::string> parts;
		size_t start = 0;
		for (int i = 0; i < 3; i++) {
			size_t end = rest.find('/', start);
			if (end == std::string::npos)
				break;
			parts.push_back(rest.substr(start, end - start));
			start = end + 1;
		}
		if (parts.size() == 3 && (parts[2] == "blob" || parts[2] == "raw")) {
			std::string path = rest.substr(start);
			path = path.substr(0, path.find_first_of("?#"));
			return "https://raw.githubusercontent.com/" + parts[0] + "/" + parts[1] + "/"
				+ path;
		}
	}
	return link;
}


static bool
Wanted(const std::string& url, bool allowHttp)
{
	std::string lower = Lower(url);
	if (!StartsWith(lower, "https://") && !(allowHttp && StartsWith(lower, "http://")))
		return false;
	static const char* const kBadges[] = { "shields.io", "badge", "badgen.net",
		"travis-ci.", "codecov.io", "circleci.com", "coveralls.io", "ko-fi.com",
		"buymeacoffee.com", "liberapay.com", "opencollective.com", "repology.org" };
	for (const char* badge : kBadges)
		if (lower.find(badge) != std::string::npos)
			return false;
	std::string path = lower.substr(0, lower.find_first_of("?#"));
	// GitHub's uploaded pictures have no extension
	if (StartsWith(path, "https://github.com/user-attachments/assets/"))
		return true;
	size_t dot = path.rfind('.');
	if (dot == std::string::npos || path.find('/', dot) != std::string::npos)
		return false;
	std::string extension = path.substr(dot + 1);
	return extension == "png" || extension == "jpg" || extension == "jpeg"
		|| extension == "gif";
}


// readme without its fenced code blocks (``` or ~~~), where an image is an example
// rather than a picture.
static std::string
WithoutCode(const std::string& readme)
{
	std::string out;
	bool code = false;
	size_t start = 0;
	while (start < readme.size()) {
		size_t end = readme.find('\n', start);
		if (end == std::string::npos)
			end = readme.size();
		std::string line = readme.substr(start, end - start);
		size_t indent = line.find_first_not_of(" \t");
		bool fence = indent != std::string::npos && indent < 4
			&& (line.compare(indent, 3, "```") == 0 || line.compare(indent, 3, "~~~") == 0);
		if (fence)
			code = !code;
		else if (!code)
			out += line;
		out += '\n';
		start = end + 1;
	}
	return out;
}


// Reference definitions, "[label]: address", by label in lower case.
static std::map<std::string, std::string>
References(const std::string& text)
{
	std::map<std::string, std::string> refs;
	size_t start = 0;
	while (start < text.size()) {
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		size_t open = line.find_first_not_of(" ");
		if (open != std::string::npos && open < 4 && line[open] == '[') {
			size_t close = line.find("]:", open);
			if (close != std::string::npos) {
				std::string target = line.substr(close + 2);
				size_t first = target.find_first_not_of(" \t");
				if (first != std::string::npos) {
					target = target.substr(first);
					target = target.substr(0, target.find_first_of(" \t"));
					refs.emplace(Lower(line.substr(open + 1, close - open - 1)), target);
				}
			}
		}
		start = end + 1;
	}
	return refs;
}


// The index of the bracket that closes the one at open ('[' or '('), or npos.
static size_t
Closing(const std::string& text, size_t open)
{
	char opening = text[open], closing = opening == '[' ? ']' : ')';
	int depth = 0;
	for (size_t i = open; i < text.size(); i++) {
		if (text[i] == '\\') {
			i++;
			continue;
		}
		if (text[i] == '\n' && i + 1 < text.size() && text[i + 1] == '\n')
			return std::string::npos;	// not across paragraphs
		if (text[i] == opening)
			depth++;
		else if (text[i] == closing && --depth == 0)
			return i;
	}
	return std::string::npos;
}


// <img …>'s src, or "".
static std::string
ImgSource(const std::string& tag)
{
	std::string lower = Lower(tag);
	for (size_t at = lower.find("src"); at != std::string::npos;
			at = lower.find("src", at + 3)) {
		// a whole attribute name: "data-src" and "srcset" don't count
		if (at > 0 && !isspace((unsigned char)lower[at - 1]))
			continue;
		size_t i = at + 3;
		while (i < tag.size() && isspace((unsigned char)tag[i]))
			i++;
		if (i >= tag.size() || tag[i] != '=')
			continue;
		i++;
		while (i < tag.size() && isspace((unsigned char)tag[i]))
			i++;
		if (i >= tag.size())
			return "";
		if (tag[i] == '"' || tag[i] == '\'') {
			size_t end = tag.find(tag[i], i + 1);
			return end == std::string::npos ? "" : DecodeEntities(tag.substr(i + 1, end - i - 1));
		}
		size_t end = tag.find_first_of(" \t\n>", i);
		return DecodeEntities(tag.substr(i, end == std::string::npos ? end : end - i));
	}
	return "";
}


std::vector<std::string>
ReadmeImages(const std::string& readme, const Source& source, bool allowHttp, size_t max)
{
	std::vector<std::string> images;
	std::string text = WithoutCode(readme);
	std::map<std::string, std::string> refs = References(text);
	auto add = [&](const std::string& link) {
		std::string url = Resolve(link, source);
		if (images.size() < max && !url.empty() && Wanted(url, allowHttp)
			&& std::find(images.begin(), images.end(), url) == images.end())
			images.push_back(url);
	};
	for (size_t i = 0; i < text.size() && images.size() < max; i++) {
		if (text[i] == '!' && i + 1 < text.size() && text[i + 1] == '[') {
			size_t close = Closing(text, i + 1);
			if (close == std::string::npos || close + 1 >= text.size())
				continue;
			if (text[close + 1] == '(') {
				size_t end = Closing(text, close + 1);
				if (end == std::string::npos)
					continue;
				// the address, without a "title"
				std::string inside = text.substr(close + 2, end - close - 2);
				size_t first = inside.find_first_not_of(" \t\n");
				if (first == std::string::npos)
					continue;
				inside = inside.substr(first);
				if (inside[0] == '<')
					inside = inside.substr(0, inside.find('>') + 1);
				else
					inside = inside.substr(0, inside.find_first_of(" \t\n"));
				add(inside);
				i = close;	// on after the alt text
			} else if (text[close + 1] == '[') {
				size_t end = text.find(']', close + 2);
				if (end == std::string::npos)
					continue;
				std::string label = text.substr(close + 2, end - close - 2);
				if (label.empty())
					label = text.substr(i + 2, close - i - 2);
				auto ref = refs.find(Lower(label));
				if (ref != refs.end())
					add(ref->second);
			}
		} else if (text[i] == '<' && strncasecmp(text.c_str() + i, "<img", 4) == 0
			&& i + 4 < text.size() && isspace((unsigned char)text[i + 4])) {
			size_t end = text.find('>', i);
			if (end == std::string::npos)
				break;
			add(ImgSource(text.substr(i + 4, end - i - 4)));
			i = end;
		}
	}
	return images;
}


std::string
ForgeCacheName(const std::string& address)
{
	std::string a = Lower(address);
	size_t scheme = a.find("://");
	if (scheme != std::string::npos)
		a = a.substr(scheme + 3);
	while (!a.empty() && a.back() == '/')
		a.pop_back();
	if (a.size() > 4 && a.compare(a.size() - 4, 4, ".git") == 0)
		a.resize(a.size() - 4);
	std::string name;
	for (char c : a)
		name += isalnum((unsigned char)c) || c == '.' || c == '-' ? c : '_';
	if (!name.empty() && name[0] == '.')
		name[0] = '_';
	return name;
}


std::vector<std::string>
ReadUrlList(const std::string& text)
{
	std::vector<std::string> urls;
	size_t start = 0;
	while (start < text.size()) {
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		std::string lower = Lower(line);
		bool ok = StartsWith(lower, "https://") || StartsWith(lower, "http://");
		for (char c : line)
			if (isspace((unsigned char)c) || (unsigned char)c < 0x20)
				ok = false;
		if (ok)
			urls.push_back(line);
		start = end + 1;
	}
	return urls;
}


std::string
WriteUrlList(const std::vector<std::string>& urls)
{
	std::string text;
	for (const std::string& url : urls)
		text += url + "\n";
	return text;
}
