#include "Defaults.h"

#include "Source.h"

#include <algorithm>
#include <cctype>


const std::vector<std::string>&
DefaultApps()
{
	static const std::vector<std::string> apps = {
		"https://github.com/idumych/PowerDepot",
		"https://github.com/idumych/Powergram",
		"https://github.com/idumych/PowerDesk",
		"https://github.com/idumych/power-theme",
		"https://github.com/idumych/PowerVM",
		"https://github.com/idumych/powersnitch",
		"https://github.com/idumych/powermix",
		"https://github.com/idumych/PowerPaint",
		"https://github.com/idumych/powerplay",
	};
	return apps;
}


std::string
AddressKey(const std::string& address)
{
	Source source;
	std::string error;
	if (!ParseSource(address, source, error))
		return "";
	std::string key = source.WebUrl();
	for (char& c : key)
		c = tolower((unsigned char)c);
	return key;
}


bool
IsDefaultApp(const std::string& address)
{
	std::string key = AddressKey(address);
	for (const std::string& app : DefaultApps())
		if (!key.empty() && AddressKey(app) == key)
			return true;
	return false;
}


std::vector<std::string>
DefaultsToAdd(const std::vector<std::string>& listed, const std::vector<std::string>& removed)
{
	std::vector<std::string> keys;
	for (const std::string& address : listed)
		keys.push_back(AddressKey(address));
	std::vector<std::string> add;
	for (const std::string& app : DefaultApps()) {
		std::string key = AddressKey(app);
		if (std::find(keys.begin(), keys.end(), key) == keys.end()
			&& std::find(removed.begin(), removed.end(), key) == removed.end())
			add.push_back(app);
	}
	return add;
}


bool
IsReplacedApp(const std::string& address)
{
	std::string key = AddressKey(address);
	return !key.empty() && key == AddressKey("https://github.com/idumych/powerup");
}
