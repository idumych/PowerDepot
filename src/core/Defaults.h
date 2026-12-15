// The apps every PowerUp list starts with, and keeping out the ones the user removed.
// Portable: no Haiku headers, so it's tested on the host.
#pragma once

#include <string>
#include <vector>

// The PowerUp author's Renku apps (Show ▸ Power apps), added for every user (new and existing) unless
// they removed them. A new app added here reaches existing users at their next launch.
const std::vector<std::string>& DefaultApps();

// An address to compare by: the project's web address in lower case (GitHub and
// friends ignore case), or "" when it isn't a project address.
std::string AddressKey(const std::string& address);

// True for an app Power Depot replaces (PowerUp): dropped from the list it takes over.
bool IsReplacedApp(const std::string& address);

// True when address is one of DefaultApps().
bool IsDefaultApp(const std::string& address);

// The default apps that aren't listed and weren't removed (removed holds AddressKeys).
std::vector<std::string> DefaultsToAdd(const std::vector<std::string>& listed,
	const std::vector<std::string>& removed);
