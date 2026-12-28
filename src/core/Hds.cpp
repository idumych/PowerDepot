#include "Hds.h"

#include "Archive.h"
#include "Catalog.h"
#include "Json.h"
#include "Search.h"

#include <algorithm>
#include <cstdlib>


const char* const kHdsBaseUrl = "https://depot.haiku-os.org";


static bool
Parse(const std::string& text, Json& json, std::string& error)
{
	if (ParseJson(text, json) && json.type == Json::Object)
		return true;
	error = "HaikuDepotServer sent malformed data.";
	return false;
}


// As BPackageVersion::ToString() writes it.
static std::string
VersionString(const Json& v)
{
	std::string s = v["major"].str;
	if (!v["minor"].str.empty()) {
		s += "." + v["minor"].str;
		if (!v["micro"].str.empty())
			s += "." + v["micro"].str;
	}
	if (!v["preRelease"].str.empty())
		s += "~" + v["preRelease"].str;
	if (atoi(v["revision"].str.c_str()) > 0)
		s += "-" + v["revision"].str;
	return s;
}


bool
ReadHdsPackages(const std::string& json, const std::string& arch,
	std::map<std::string, HdsPackage>& out, std::string& error)
{
	Json root;
	if (!Parse(json, root, error))
		return false;

	for (const Json& item : root["items"].items) {
		const Json* best = nullptr;
		std::string bestVersion;
		bool bestForArch = false;
		for (const Json& v : item["pkgVersions"].items) {
			const std::string& code = v["architectureCode"].str;
			if (code == "source")
				continue;	// a recipe's source package, not the app any system installs
			bool forArch = code == arch || code == "any";
			std::string version = VersionString(v);
			if (best == nullptr || (forArch && !bestForArch)
				|| (forArch == bestForArch && CompareVersions(version, bestVersion) > 0)) {
				best = &v;
				bestVersion = version;
				bestForArch = forArch;
			}
		}

		HdsPackage p;
		p.name = item["name"].str;
		if (p.name.empty())
			continue;
		if (best != nullptr) {
			p.title = (*best)["title"].str;
			p.summary = (*best)["summary"].str;
			p.description = (*best)["description"].str;
			p.version = bestVersion;
			p.size = atoll((*best)["payloadLength"].str.c_str());
			p.date = atoll((*best)["createTimestamp"].str.c_str()) / 1000;
		}
		for (const Json& c : item["pkgCategories"].items)
			p.categories.push_back(c["code"].str);

		std::vector<std::pair<int, HdsScreenshot>> shots;
		for (const Json& s : item["pkgScreenshots"].items) {
			HdsScreenshot shot;
			shot.code = s["code"].str;
			shot.width = atoi(s["width"].str.c_str());
			shot.height = atoi(s["height"].str.c_str());
			shots.emplace_back(atoi(s["ordering"].str.c_str()), shot);
		}
		std::stable_sort(shots.begin(), shots.end(),
			[](const auto& a, const auto& b) { return a.first < b.first; });
		for (auto& s : shots)
			p.screenshots.push_back(s.second);

		if (item["derivedRating"].type == Json::Number)
			p.rating = atof(item["derivedRating"].str.c_str());
		p.ratingCount = atoi(item["derivedRatingSampleSize"].str.c_str());
		p.desktop = item["isDesktop"].str == "true";
		p.nativeDesktop = item["isNativeDesktop"].str == "true";
		if (item["prominenceOrdering"].type == Json::Number)
			p.prominence = atoi(item["prominenceOrdering"].str.c_str());
		out[p.name] = std::move(p);
	}
	return true;
}


bool
ReadHdsCategories(const std::string& json, std::vector<HdsCategory>& out,
	std::string& error)
{
	Json root;
	if (!Parse(json, root, error))
		return false;
	for (const Json& c : root["pkgCategories"].items)
		out.push_back({c["code"].str, c["name"].str});
	return true;
}


bool
ReadHdsSources(const std::string& json, std::vector<HdsSource>& out,
	std::string& error)
{
	Json root;
	if (!Parse(json, root, error))
		return false;
	for (const Json& repository : root["items"].items) {
		for (const Json& s : repository["repositorySources"].items) {
			HdsSource source;
			source.code = s["code"].str;
			source.identifier = s["identifier"].str;
			for (const Json& extra : s["extraIdentifiers"].items)
				source.extraIdentifiers.push_back(extra.str);
			source.arch = s["architectureCode"].str;
			out.push_back(std::move(source));
		}
	}
	return true;
}


std::string
HdsSourceCode(const std::vector<HdsSource>& sources, const std::string& identifier,
	const std::string& arch)
{
	if (identifier.empty())
		return "";
	for (const HdsSource& s : sources) {
		if (s.arch != arch)
			continue;
		if (s.identifier == identifier
			|| std::find(s.extraIdentifiers.begin(), s.extraIdentifiers.end(), identifier)
				!= s.extraIdentifiers.end())
			return s.code;
	}
	return "";
}


std::string
HdsPackagesUrl(const std::string& sourceCode, const std::string& language)
{
	return std::string(kHdsBaseUrl) + "/__pkg/all-" + sourceCode + "-" + language + ".json.gz";
}


std::string
HdsScreenshotUrl(const std::string& code, int width, int height)
{
	return std::string(kHdsBaseUrl) + "/__pkgscreenshot/" + UrlEncode(code) + ".png?tw="
		+ std::to_string(width) + "&th=" + std::to_string(height);
}


bool
ReadHdsIcons(const std::string& tar, std::map<std::string, HdsIcon>& out,
	std::string& error)
{
	bool ok = ForEachTarFile(tar, [&](const std::string& path, const char* data, size_t size) {
		if (path.compare(0, 5, "hicn/") != 0)
			return true;
		size_t slash = path.find('/', 5);
		if (slash == std::string::npos || slash == 5)
			return true;
		std::string file = path.substr(slash + 1);
		std::string HdsIcon::* slot = nullptr;
		if (file == "icon.hvif")
			slot = &HdsIcon::hvif;
		else if (file == "16.png")
			slot = &HdsIcon::png16;
		else if (file == "32.png")
			slot = &HdsIcon::png32;
		else if (file == "64.png")
			slot = &HdsIcon::png64;
		if (slot != nullptr)
			(out[path.substr(5, slash - 5)].*slot).assign(data, size);
		return true;
	});
	if (!ok)
		error = "The icon archive is damaged.";
	return ok;
}


std::string
ScreenshotUrl(const std::string& code, int width, int height)
{
	if (code.compare(0, 8, "https://") == 0 || code.compare(0, 7, "http://") == 0)
		return code;
	if (code.find("://") != std::string::npos)
		return "";
	return HdsScreenshotUrl(code, width, height);
}
