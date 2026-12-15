// HaikuDepotServer (https://depot.haiku-os.org): the bulk data HaikuDepot downloads,
// read into plain structs. Portable: no Haiku headers, tested on the host.
//
//   /__repository/all-<lang>.json.gz            repositories and their sources
//   /__reference/all-<lang>.json.gz             category names (and more)
//   /__pkg/all-<sourceCode>-<lang>.json.gz      one repository source's packages
//   /__pkgicon/all.tar.gz                       every package's icon
//   /__pkgscreenshot/<code>.png?tw=W&th=H       a screenshot scaled to fit W x H
// Each of the .json.gz URLs answers with a 302 to the file: follow redirects.
#pragma once

#include <map>
#include <string>
#include <vector>

extern const char* const kHdsBaseUrl;	// "https://depot.haiku-os.org"

struct HdsScreenshot {
	std::string code;
	int width = 0, height = 0;
};

struct HdsPackage {
	std::string name;
	std::string title, summary, description;	// of the newest version listed
	std::string version;			// "major.minor.micro~pre-revision" as pkgman writes it
	std::vector<std::string> categories;		// codes, e.g. "development"
	std::vector<HdsScreenshot> screenshots;		// in their "ordering"
	double rating = -1;				// derivedRating 0…5, -1 when there is none
	int ratingCount = 0;			// derivedRatingSampleSize
	bool desktop = false;			// isDesktop: has an app in the Deskbar menu
	bool nativeDesktop = false;		// isNativeDesktop: a native Haiku app
	int prominence = 1000;			// prominenceOrdering: lower is more prominent
	long long size = 0;				// payloadLength of that version, bytes
	long long date = 0;				// that version's createTimestamp, in seconds
};

struct HdsCategory {
	std::string code, name;
};

struct HdsSource {
	std::string code;				// "haikuports_x86_64": for the /__pkg/ URL
	std::string identifier;			// matches a local repository's identifier
	std::vector<std::string> extraIdentifiers;
	std::string arch;				// architectureCode
};

// /__pkg/…: packages by name. Picks the version for arch when several are listed
// (else the newest). False with error set on malformed JSON.
bool ReadHdsPackages(const std::string& json, const std::string& arch,
	std::map<std::string, HdsPackage>& out, std::string& error);

// /__reference/…: the package categories, in the server's order.
bool ReadHdsCategories(const std::string& json, std::vector<HdsCategory>& out,
	std::string& error);

// /__repository/…: every repository source.
bool ReadHdsSources(const std::string& json, std::vector<HdsSource>& out,
	std::string& error);

// The source code for a local repository, matched by its identifier (the repo's
// "identifier" from its repo.info, e.g. "tag:haiku-os.org,2022:haikuports") against
// identifier and extraIdentifiers, and by arch. "" when the server doesn't know the
// repository: Renku's own repositories, for example.
std::string HdsSourceCode(const std::vector<HdsSource>& sources,
	const std::string& identifier, const std::string& arch);

std::string HdsPackagesUrl(const std::string& sourceCode, const std::string& language);
std::string HdsScreenshotUrl(const std::string& code, int width, int height);

// A screenshot's address: an HdsScreenshot::code that is an http(s) address (a
// screenshot from Spritz Depot or a forge) is used as it is; any other code is
// HaikuDepotServer's, scaled to fit width x height. "" for other schemes.
std::string ScreenshotUrl(const std::string& code, int width, int height);

// /__pkgicon/all.tar.gz holds hicn/<package>/icon.hvif, or 16.png, 32.png and 64.png.
struct HdsIcon {
	std::string hvif;				// the vector icon, preferred
	std::string png16, png32, png64;
};
// Reads the icon archive (already gunzipped) into icons by package name.
bool ReadHdsIcons(const std::string& tar, std::map<std::string, HdsIcon>& out,
	std::string& error);
