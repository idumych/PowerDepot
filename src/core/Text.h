// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// Small string helpers the core shares. Portable: tested on the host.
#pragma once

#include <string>

// s in lower case (ASCII)
std::string Lower(std::string s);

bool StartsWith(const std::string& s, const std::string& start);
bool EndsWith(const std::string& s, const std::string& end);

// text without spaces, tabs and line ends around it
std::string Trimmed(const std::string& text);

// An http or https address without spaces, control characters, quotes or
// backslashes, at most 2000 characters: safe to keep, and to hand to curl.
bool SafeWebUrl(const std::string& url);
