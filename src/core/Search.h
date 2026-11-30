// Finding apps: searches on each forge, and a filter that keeps projects made for
// Haiku or Renku OS. Portable: no Haiku headers, so it's tested on the host.
#pragma once

#include <string>
#include <vector>

#include "Source.h"

struct Project {
	Source source;
	std::string description;
	std::vector<std::string> topics;
	long long stars = 0;
};

struct SearchRequest {
	Source::Kind kind;
	std::string forge;	// "GitHub", for messages
	std::string url;	// the search, as JSON
};

// The searches to run for a query (empty: popular Haiku projects). GitHub can't
// OR keywords, so it's searched for the query with "haiku" and with "renku";
// GitLab and Codeberg return few results and are filtered afterwards.
std::vector<SearchRequest> SearchRequests(const std::string& query);

// Reads a forge's search results. Projects whose address isn't valid are skipped.
bool ReadSearch(Source::Kind kind, const std::string& json, std::vector<Project>& out,
	std::string& error);

// True for a project made for Haiku or Renku OS, judged by its topics, owner, name
// and description: "Haiku" alone is also a poem, a JAX library and a Claude model,
// and "Renku" a data science platform.
bool ForHaikuOrRenku(const Project& project);

// Adds the projects for Haiku or Renku from more that aren't in list yet, then sorts
// list by stars, most first.
void MergeProjects(std::vector<Project>& list, const std::vector<Project>& more);

std::string UrlEncode(const std::string& text);
