#include "Search.h"

#include "Json.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>


std::string
UrlEncode(const std::string& text)
{
	static const char hex[] = "0123456789ABCDEF";
	std::string out;
	for (unsigned char c : text) {
		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
			out += c;
		else {
			out += '%';
			out += hex[c >> 4];
			out += hex[c & 15];
		}
	}
	return out;
}


std::vector<SearchRequest>
SearchRequests(const std::string& query)
{
	std::string q = query;
	while (!q.empty() && isspace((unsigned char)q.back())) q.pop_back();
	while (!q.empty() && isspace((unsigned char)q.front())) q.erase(0, 1);
	std::string spaced = q.empty() ? "" : q + " ";

	std::vector<SearchRequest> requests;
	for (const char* keyword : { "haiku", "renku" }) {
		requests.push_back({ Source::GitHub, "GitHub",
			"https://api.github.com/search/repositories?per_page=50&q="
				+ UrlEncode(spaced + keyword + " in:name,description,topics") });
	}
	requests.push_back({ Source::GitLab, "GitLab",
		"https://gitlab.com/api/v4/projects?per_page=50&order_by=star_count&search="
			+ UrlEncode(spaced + "haiku") });
	// Forgejo matches q as one piece of text, so "player haiku" wouldn't find "Haiku
	// player": search for the query alone and filter
	requests.push_back({ Source::Forgejo, "Codeberg",
		"https://codeberg.org/api/v1/repos/search?includeDesc=true&limit=50&sort=stars"
			"&order=desc&q=" + UrlEncode(q.empty() ? "haiku" : q) });
	return requests;
}


bool
ReadSearch(Source::Kind kind, const std::string& text, std::vector<Project>& out,
	std::string& error)
{
	Json json;
	if (!ParseJson(text, json)) {
		error = "The server refused the search (it may be busy; try again later).";
		return false;
	}
	const std::vector<Json>* items = nullptr;
	std::string base, nameKey, starsKey;
	if (kind == Source::GitHub) {
		if (json.type != Json::Object || json["items"].type != Json::Array) {
			error = json["message"].str.empty() ? "The server's answer wasn't a search."
				: json["message"].str;
			return false;
		}
		items = &json["items"].items;
		base = "https://github.com";
		nameKey = "full_name";
		starsKey = "stargazers_count";
	} else if (kind == Source::GitLab) {
		if (json.type != Json::Array) {
			error = "The server's answer wasn't a search.";
			return false;
		}
		items = &json.items;
		base = "https://gitlab.com";
		nameKey = "path_with_namespace";
		starsKey = "star_count";
	} else {
		if (json.type != Json::Object || json["data"].type != Json::Array) {
			error = "The server's answer wasn't a search.";
			return false;
		}
		items = &json["data"].items;
		base = "https://codeberg.org";
		nameKey = "full_name";
		starsKey = "stars_count";
	}

	for (const Json& item : *items) {
		Project p;
		std::string parseError;
		// through ParseSource, which only accepts safe names: they come from the network
		if (!ParseSource(base + "/" + item[nameKey].str, p.source, parseError))
			continue;
		p.description = item["description"].str;
		for (const Json& topic : item["topics"].items)
			p.topics.push_back(topic.str);
		p.stars = std::max(0LL, std::atoll(item[starsKey].str.c_str()));
		out.push_back(p);
	}
	return true;
}


static std::string
Lower(std::string s)
{
	for (char& c : s)
		c = tolower((unsigned char)c);
	return s;
}


bool
ForHaikuOrRenku(const Project& project)
{
	static const std::regex made(
		"haiku[ -]?os|haiku operating system|be/haiku|haiku api|haikuports"
		"|\\b(for|on|to) haiku\\b|\\bhaiku (and|/|or) (renku|linux|beos)"
		"|\\bnative haiku\\b|\\bhaiku('s)? (app|port|package)"
		"|renku[ -]?os|\\bfor renku\\b|haiku/renku|\\bbeos\\b|\\bhpkg\\b",
		std::regex::icase);
	static const std::regex other(
		"poem|poetry|syllab|\\bjax\\b|deepmind|neural|\\bllm\\b|\\bgpt|claude"
		"|haiku \\d|haiku animator|wordpress|data science",
		std::regex::icase);
	// a bare "haiku" topic also tags poems: Haiku's own repos match by owner or text
	static const char* const madeTopics[] = { "haiku-os", "haikuos", "haiku-app",
		"haikuports", "beos", "renku-os", "renkuos", "renku-app" };
	static const char* const otherTopics[] = { "jax", "deep-learning", "machine-learning",
		"poetry", "poem", "poems", "claude", "llm" };
	static const char* const owners[] = { "haiku", "haikuarchives", "haikuports",
		"renkuos" };

	std::string text = project.source.Name() + " " + project.description;
	if (std::regex_search(text, other))
		return false;
	std::vector<std::string> topics;
	for (const std::string& t : project.topics)
		topics.push_back(Lower(t));
	for (const char* t : otherTopics)
		if (std::find(topics.begin(), topics.end(), t) != topics.end())
			return false;

	for (const char* t : madeTopics)
		if (std::find(topics.begin(), topics.end(), t) != topics.end())
			return true;
	std::string owner = Lower(project.source.path.substr(0, project.source.path.find('/')));
	for (const char* o : owners)
		if (owner == o)
			return true;
	return std::regex_search(text, made);
}


void
MergeProjects(std::vector<Project>& list, const std::vector<Project>& more)
{
	for (const Project& p : more) {
		if (!ForHaikuOrRenku(p))
			continue;
		bool known = false;
		for (const Project& q : list)
			known |= Lower(q.source.WebUrl()) == Lower(p.source.WebUrl());
		if (!known)
			list.push_back(p);
	}
	std::stable_sort(list.begin(), list.end(),
		[](const Project& a, const Project& b) { return a.stars > b.stars; });
}
