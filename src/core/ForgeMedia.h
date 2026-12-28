// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// Screenshots of a forge app, found in its project's README, and the names of the
// files that keep them and its icon in the cache. Portable: no Haiku headers, tested
// on the host (tests/test_forge_media.cpp).
#pragma once

#include <string>
#include <vector>

#include "Source.h"

// The project's README as plain text: GitHub's readme API (to be asked with
// "Accept: application/vnd.github.raw"), GitLab's raw file and Forgejo's raw API on
// the default branch.
std::string ReadmeUrl(const Source& source);

// Where a path in the README relative to the repository's root is served raw:
// "https://raw.githubusercontent.com/OWNER/REPO/HEAD/", ending in '/'.
std::string RawBaseUrl(const Source& source);

// The README's pictures that look like screenshots, in order, at most max: markdown
// images ![…](…) and <img src="…">, relative paths resolved to the raw files in the
// repository (GitHub's /blob/ addresses too), kept only when they are http(s)
// (https only unless allowHttp) .png, .jpg, .jpeg or .gif files, or GitHub's
// user-attachments; badges (shields.io and the like, "badge" in the address) and
// SVGs are skipped, and each address is listed once.
std::vector<std::string> ReadmeImages(const std::string& readme, const Source& source,
	bool allowHttp = false, size_t max = 6);

// A file name for a project's cached data: its ProjectKey with '_' as "__" and
// everything else but letters, digits, '.' and '-' as '_' and its hex code
// ("https://github.com/idumych/PowerVM" -> "github.com_2Fidumych_2Fpowervm"; case
// aside, like the forges). Two projects never get the same name.
std::string ForgeCacheName(const std::string& address);

// The cached list of screenshot addresses (one per line) back as a list: lines that
// aren't an http(s) address without spaces are skipped.
std::vector<std::string> ReadUrlList(const std::string& text);
std::string WriteUrlList(const std::vector<std::string>& urls);
