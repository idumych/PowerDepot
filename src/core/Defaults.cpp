#include "Defaults.h"

#include "Source.h"

#include <algorithm>
#include <cctype>
#include <set>


const std::vector<std::string>&
DefaultApps()
{
#ifdef APP_VOS
	// the ones whose releases have .debs for V\OS
	static const std::vector<std::string> apps = {
		"https://github.com/idumych/PowerDepot",
		"https://github.com/idumych/PowerDesk",
		"https://github.com/idumych/PowerPaint",
		"https://github.com/idumych/powerplay",
		"https://github.com/idumych/powertorrent",
		"https://github.com/idumych/powertube",
		"https://github.com/idumych/PowerSnip",
		"https://github.com/idumych/vlc-reborn",
		"https://github.com/idumych/gobe-productive",
		"https://github.com/idumych/folio",
		"https://github.com/idumych/sheath",
		"https://github.com/idumych/awase",
	};
#else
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
		"https://github.com/idumych/powernet",
		"https://github.com/idumych/powertorrent",
		"https://github.com/idumych/powertube",
		"https://github.com/idumych/PowerSnip",
		"https://github.com/idumych/envoi",
		"https://github.com/idumych/basilisk-haiku",
		"https://github.com/idumych/vlc-reborn",
		"https://github.com/idumych/xine-haiku",
		"https://github.com/idumych/gobe-productive",
		"https://github.com/idumych/folio",
		"https://github.com/idumych/sheath",
		"https://github.com/idumych/be-ivpn",
		"https://github.com/idumych/besame",
		"https://github.com/idumych/testomatic",
		"https://github.com/idumych/awase",
	};
#endif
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
	// parsed once: asked for every catalog entry
	static const std::set<std::string> keys = [] {
		std::set<std::string> k;
		for (const std::string& app : DefaultApps())
			k.insert(AddressKey(app));
		return k;
	}();
	std::string key = AddressKey(address);
	return !key.empty() && keys.count(key) > 0;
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
