// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "Text.h"

#include <cctype>


std::string
Lower(std::string s)
{
	for (char& c : s)
		c = tolower((unsigned char)c);
	return s;
}


bool
StartsWith(const std::string& s, const std::string& start)
{
	return s.compare(0, start.size(), start) == 0;
}


bool
EndsWith(const std::string& s, const std::string& end)
{
	return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}


std::string
Trimmed(const std::string& text)
{
	size_t start = text.find_first_not_of(" \t\r\n");
	if (start == std::string::npos)
		return "";
	return text.substr(start, text.find_last_not_of(" \t\r\n") + 1 - start);
}


bool
SafeWebUrl(const std::string& url)
{
	if (url.size() > 2000)
		return false;
	size_t scheme = url.compare(0, 8, "https://") == 0 ? 8
		: url.compare(0, 7, "http://") == 0 ? 7 : 0;
	if (scheme == 0 || url.size() == scheme)
		return false;
	for (unsigned char c : url)
		if (c <= ' ' || c == 0x7f || c == '"' || c == '\\')
			return false;
	return true;
}
