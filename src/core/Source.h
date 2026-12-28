// Where a project's releases come from, and which package in a release to install.
// Portable: no Haiku headers, so it's tested on the host (tests/test_core.cpp).
#pragma once

#include <string>
#include <vector>

// The architecture in a release package's name: Haiku's in an .hpkg's, Debian's in
// a .deb's on V\OS
#if defined(APP_VOS) && defined(__x86_64__)
#	define POWERUP_ARCH "amd64"
#elif defined(APP_VOS) && defined(__aarch64__)
#	define POWERUP_ARCH "arm64"
#elif defined(__x86_64__)
#	define POWERUP_ARCH "x86_64"
#elif defined(__aarch64__)
#	define POWERUP_ARCH "arm64"
#elif defined(__riscv)
#	define POWERUP_ARCH "riscv64"
#else
#	define POWERUP_ARCH "x86"
#endif

struct Source {
	enum Kind { GitHub, GitLab, Forgejo } kind = GitHub;
	std::string base;	// scheme://host[:port]
	std::string path;	// owner/repo (GitLab: group/…/repo)

	std::string Name() const { return path.substr(path.rfind('/') + 1); }
	std::string WebUrl() const { return base + "/" + path; }
	std::string ApiUrl() const;		// the latest release, as JSON
};

// Accepts "owner/repo" (GitHub) or a project's web address on github.com,
// gitlab.com (or any host named gitlab.*), or a Forgejo/Gitea host such as
// codeberg.org. Returns false and sets error otherwise.
bool ParseSource(const std::string& address, Source& out, std::string& error);

// The project address in text copied to the clipboard, trimmed, or "" when the text
// isn't one: only a whole http(s) address on one line, so a copied sentence or a
// name like "owner/repo" from elsewhere doesn't end up in the Add window.
std::string ClipboardAddress(const std::string& text);

// A package file in a release other than the one picked to install.
struct ReleaseAsset {
	std::string name, url;
	long long size = 0;
};

struct Release {
	std::string tag, page;			// tag name, release web page
	std::string assetName, assetUrl;
	std::string package, version;	// from assetName: NAME-VERSION-ARCH.hpkg
	long long size = 0;				// bytes; 0 when the forge doesn't say (GitLab)
	long long date = 0;				// published, seconds since 1970 UTC; 0 when unknown
	// the release's other packages for the architecture (no _devel and the like):
	// the package can need one, as xine needs xine_lib (NeededPackages)
	std::vector<ReleaseAsset> others;
	bool othersRead = false;		// others came from the forge, not from settings an
									// older Power Depot wrote without them
};

// "2026-12-14T18:15:47Z" (or with an offset, "+01:00") -> seconds since 1970 UTC;
// 0 when it isn't such a time.
long long ParseIsoTime(const std::string& text);

// Reads a forge's "latest release" JSON and picks the package for arch (and,
// among several, the one named like project). The package's address must be https,
// or http when allowHttp (a forge that is itself served over http, as the test
// fixture is). A release page that isn't a web address is left empty.
bool ReadRelease(Source::Kind kind, const std::string& json, const std::string& arch,
	Release& out, std::string& error, const std::string& project = "",
	bool allowHttp = false);

// Index of the package to install for arch among a release's file names, or -1.
// Prefers NAME-…-ARCH.hpkg over NAME-…-any.hpkg (or, for a Debian arch such as
// amd64, NAME_…_ARCH.deb over NAME_…_all.deb), and a package named like project
// (case, '-' and '_' aside: "power-theme" is powertheme) over the others. Skips
// _devel, _debuginfo and _source packages (-dev, -dbg and -dbgsym .debs) and names
// that aren't safe as a file name.
int PickAsset(const std::vector<std::string>& names, const std::string& arch,
	const std::string& project = "");

// Indexes of the release's other packages for arch besides chosen (PickAsset's),
// skipping the same kinds of package PickAsset skips.
std::vector<int> OtherAssets(const std::vector<std::string>& names, const std::string& arch,
	int chosen);

// What a package file names: its own name, what it provides and what it requires.
// A requirement may list alternatives separated by '|' (Debian's "a | b").
struct PackageNeeds {
	std::string name;
	std::vector<std::string> provides, depends;
	std::string version;		// "" when unknown
};

// "lib:libxine>=2" -> "lib:libxine", "libfoo (>= 1.2)" -> "libfoo", "lib:libxine =
// 2.11.0 (compatible >= 2)" -> "lib:libxine": a resolvable's name, without a version.
std::string ResolvableName(const std::string& text);

// A Debian relationship field ("a (>= 1), b | c") as its entries ("a (>= 1)", "b | c").
std::vector<std::string> SplitRelations(const std::string& field);

// Indexes of the others that package needs: those providing (or named like) one of
// its requirements that neither it nor another chosen one provides, and what those
// need in turn. Versions aren't compared: pkgman and apt check them when they plan.
// installedProvides: what the installed system already provides (package names and
// provides, as resolvables), so a requirement it meets brings nothing along.
// installedNames: the installed package names alone; a release package named like one
// updates it, so what it provides replaces that package's provides.
std::vector<size_t> NeededPackages(const PackageNeeds& package,
	const std::vector<PackageNeeds>& others,
	const std::vector<std::string>& installedProvides = {},
	const std::vector<std::string>& installedNames = {});

// Only letters, digits and ._+~- with no leading dot: safe to use as a file name
// and to pass to pkgman, since asset names come from the network.
bool SafeFileName(const std::string& name);

// "hello-1.0.1-1-x86_64.hpkg" or "hello_1.0.1-1_amd64.deb" -> package "hello",
// version "1.0.1-1". False when the name doesn't follow either pattern.
bool SplitPackageFile(const std::string& file, std::string& package, std::string& version);

// The package name a project's release is expected to have before one was seen: the
// project's name in lower case without '-' ("power-theme" -> "powertheme").
std::string ProjectPackageName(const std::string& project);

// True when url (a package's homepage or source URL) is the project at address, or a page
// inside it (…/releases): the same host and path, with the scheme, "www.", case, a
// trailing '/' and ".git" aside. Tells a forge app from a repository package that only
// shares its package name.
bool SameProject(const std::string& url, const std::string& address);

// "https://www.GitHub.com/Owner/Repo.git/" -> "github.com/owner/repo": an address
// without the scheme, "www.", case, a trailing '/' and ".git".
std::string ProjectKey(const std::string& url);

// GitLab's project id for path in its API: "group/sub/proj" -> "group%2Fsub%2Fproj".
std::string GitLabId(const std::string& path);
