// Host-side tests of the portable core: make test
#include "Defaults.h"
#include "Json.h"
#include "Run.h"
#include "Search.h"
#include "Source.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)


static void
TestJson()
{
	Json j;
	CHECK(ParseJson(R"({"a": [1, true, null, "xé\n"], "b": {"c": "d"}})", j));
	CHECK(j["a"].items.size() == 4);
	CHECK(j["a"].items[3].str == "x\xc3\xa9\n");
	CHECK(j["b"]["c"].str == "d");
	CHECK(j["missing"]["deeper"].str.empty());
	CHECK(!ParseJson("{\"a\": }", j));
	CHECK(!ParseJson("[1, 2", j));
	CHECK(!ParseJson("{} trailing", j));
	CHECK(ParseJson("\"\\ud83d\\ude00\"", j) && j.str == "\xf0\x9f\x98\x80");
	std::string deep(100, '[');
	CHECK(!ParseJson(deep, j));
}


static void
TestParseSource()
{
	Source s;
	std::string e;
	CHECK(ParseSource("idumych/powermix", s, e) && s.kind == Source::GitHub && s.path == "idumych/powermix");
	CHECK(s.ApiUrl() == "https://api.github.com/repos/idumych/powermix/releases/latest");
	CHECK(s.Name() == "powermix");
	CHECK(ParseSource(" https://github.com/idumych/PowerVM/releases/tag/v1 ", s, e) && s.path == "idumych/PowerVM");
	CHECK(ParseSource("github.com/a/b.git", s, e) && s.path == "a/b" && s.WebUrl() == "https://github.com/a/b");
	CHECK(ParseSource("https://codeberg.org/foo/bar", s, e) && s.kind == Source::Forgejo);
	CHECK(s.ApiUrl() == "https://codeberg.org/api/v1/repos/foo/bar/releases/latest");
	CHECK(ParseSource("http://192.168.1.5:8765/test/hello", s, e) && s.kind == Source::Forgejo);
	CHECK(s.ApiUrl() == "http://192.168.1.5:8765/api/v1/repos/test/hello/releases/latest");
	CHECK(ParseSource("https://gitlab.com/group/sub/proj/-/releases", s, e) && s.kind == Source::GitLab);
	CHECK(s.path == "group/sub/proj");
	CHECK(s.ApiUrl() == "https://gitlab.com/api/v4/projects/group%2Fsub%2Fproj/releases/permalink/latest");
	CHECK(!ParseSource("ftp://github.com/a/b", s, e));
	CHECK(!ParseSource("https://github.com/onlyowner", s, e));
	CHECK(!ParseSource("https://github.com/a/b;rm -rf", s, e));
	CHECK(!ParseSource("https://github.com/../etc", s, e));
	CHECK(!ParseSource("", s, e));

	CHECK(ClipboardAddress(" https://github.com/idumych/PowerVM\n")
		== "https://github.com/idumych/PowerVM");
	CHECK(ClipboardAddress("https://codeberg.org/foo/bar/releases") == "https://codeberg.org/foo/bar/releases");
	CHECK(ClipboardAddress("idumych/PowerVM").empty());		// could be anything
	CHECK(ClipboardAddress("see https://github.com/a/b").empty());
	CHECK(ClipboardAddress("https://github.com/a/b\nhttps://github.com/c/d").empty());
	CHECK(ClipboardAddress("https://github.com/onlyowner").empty());
	CHECK(ClipboardAddress("").empty());
}


static void
TestAssets()
{
	CHECK(SafeFileName("hello-1.0.1-1-x86_64.hpkg"));
	CHECK(!SafeFileName("../x.hpkg"));
	CHECK(!SafeFileName("a b.hpkg"));
	CHECK(!SafeFileName(".hidden.hpkg"));

	std::string p, v;
	CHECK(SplitPackageFile("hello-1.0.1-1-x86_64.hpkg", p, v) && p == "hello" && v == "1.0.1-1");
	CHECK(SplitPackageFile("my_app-2.0~beta1-3-arm64.hpkg", p, v) && p == "my_app" && v == "2.0~beta1-3");
	CHECK(!SplitPackageFile("hello.hpkg", p, v));
	CHECK(!SplitPackageFile("hello-x86_64.hpkg", p, v));

	std::vector<std::string> names = {
		"app-1.0-1-source.tar.gz", "app_devel-1.0-1-x86_64.hpkg", "app-1.0-1-any.hpkg",
		"app-1.0-1-arm64.hpkg", "app-1.0-1-x86_64.hpkg" };
	CHECK(PickAsset(names, "x86_64") == 4);
	CHECK(PickAsset(names, "arm64") == 3);
	CHECK(PickAsset(names, "riscv64") == 2);
	CHECK(PickAsset({"app-1.0-1-x86_64.deb", "x.AppImage"}, "x86_64") == -1);
	CHECK(PickAsset({"a b-1.0-1-x86_64.hpkg"}, "x86_64") == -1);
	// several packages: the one named like the project, else the first
	std::vector<std::string> two = { "libfoo-1.0-1-x86_64.hpkg", "foo-2.0-1-x86_64.hpkg" };
	CHECK(PickAsset(two, "x86_64", "foo") == 1);
	CHECK(PickAsset(two, "x86_64", "Foo") == 1);
	CHECK(PickAsset(two, "x86_64") == 0);
	CHECK(PickAsset(two, "x86_64", "bar") == 0);
	CHECK(PickAsset({"powertheme_extras-1-1-x86_64.hpkg", "powertheme-1.3.3-1-x86_64.hpkg"},
		"x86_64", "power-theme") == 1);
	// a package for the architecture still beats a matching -any one
	CHECK(PickAsset({"foo-1-1-any.hpkg", "libfoo-1-1-x86_64.hpkg"}, "x86_64", "foo") == 1);
}


static void
TestRelease()
{
	const char* github = R"({"tag_name": "v0.3.1", "html_url": "https://github.com/a/b/releases/tag/v0.3.1",
		"assets": [{"name": "b-0.3.1-1-x86_64.hpkg", "size": 1900000,
		"browser_download_url": "https://github.com/a/b/releases/download/v0.3.1/b-0.3.1-1-x86_64.hpkg"}]})";
	Release r;
	std::string e;
	CHECK(ReadRelease(Source::GitHub, github, "x86_64", r, e));
	CHECK(r.tag == "v0.3.1" && r.package == "b" && r.version == "0.3.1-1" && r.size == 1900000);
	CHECK(r.assetUrl.find("/download/v0.3.1/") != std::string::npos);
	CHECK(!ReadRelease(Source::GitHub, github, "arm64", r, e) && e.find("arm64") != std::string::npos);

	const char* gitlab = R"({"tag_name": "1.0", "_links": {"self": "https://gitlab.com/g/p/-/releases/1.0"},
		"assets": {"links": [{"name": "p-1.0-1-x86_64.hpkg", "url": "https://x/1",
		"direct_asset_url": "https://gitlab.com/g/p/-/releases/1.0/downloads/p.hpkg"}]}})";
	CHECK(ReadRelease(Source::GitLab, gitlab, "x86_64", r, e));
	CHECK(r.assetUrl == "https://gitlab.com/g/p/-/releases/1.0/downloads/p.hpkg");
	CHECK(r.page == "https://gitlab.com/g/p/-/releases/1.0" && r.size == 0);

	CHECK(!ReadRelease(Source::GitHub, R"({"message": "Not Found"})", "x86_64", r, e));
	CHECK(!ReadRelease(Source::GitHub, "<html>", "x86_64", r, e));
	CHECK(!ReadRelease(Source::Forgejo, R"({"tag_name": "1", "assets": [{"name": "p-1-1-x86_64.hpkg",
		"browser_download_url": "file:///etc/passwd"}]})", "x86_64", r, e));
}


static void
TestRun()
{
	std::string out;
	CHECK(Run({"sh", "-c", "echo hi; echo err >&2; exit 3"}, out) == 3);
	CHECK(out == "hi\nerr\n");
	CHECK(Run({"no-such-program-powerup"}, out) == -1);
	CHECK(Run({"echo", "a 'b' $HOME"}, out) == 0 && out == "a 'b' $HOME\n");

	// A program started while another Run() is under way doesn't inherit its
	// pipe (close-on-exec), or that Run() could wait for it to end too. Counted
	// through /proc, so on Linux hosts only.
	std::string before, during, slow;
	if (Run({"sh", "-c", "ls /proc/self/fd"}, before) == 0) {
		std::thread sleeper([&] { Run({"sleep", "1"}, slow); });
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
		Run({"sh", "-c", "ls /proc/self/fd"}, during);
		sleeper.join();
		CHECK(during == before);
	}

	std::string body = "{\"a\": 1}\n200";
	CHECK(TakeHttpCode(body) == 200 && body == "{\"a\": 1}");
	body = "404";
	CHECK(TakeHttpCode(body) == 404 && body.empty());
	body = "no code here";
	CHECK(TakeHttpCode(body) == 0 && body == "no code here");

	CHECK(PkgmanReason("Validating checksum for Haiku...done.\nEncountered problems:\n"
		"problem 1: nothing provides haiku>=r1~beta6_hrev60072_1284 needed by powerdesk-0.1.0-1\n"
		"  solution 1:\n    - do not install \"pkg:powerdesk-0.1.0-1-x86_64\"\n")
		== "nothing provides haiku>=r1~beta6_hrev60072_1284 needed by powerdesk-0.1.0-1");
	CHECK(PkgmanReason("first\nthe last line\n\n") == "the last line");
	CHECK(PkgmanReason("").empty());
}


static Project
P(const char* path, const char* description, std::vector<std::string> topics = {})
{
	Project p;
	std::string e;
	ParseSource(std::string("https://github.com/") + path, p.source, e);
	p.description = description;
	p.topics = topics;
	return p;
}


static void
TestSearch()
{
	CHECK(UrlEncode("a b/c+ü") == "a%20b%2Fc%2B%C3%BC");
	std::vector<SearchRequest> r = SearchRequests("  paint ");
	CHECK(r.size() == 4);
	CHECK(r[0].url == "https://api.github.com/search/repositories?per_page=50&q="
		"paint%20haiku%20in%3Aname%2Cdescription%2Ctopics");
	CHECK(r[1].url.find("q=paint%20renku%20in") != std::string::npos);
	CHECK(r[2].url.find("search=paint%20haiku") != std::string::npos);
	CHECK(r[3].forge == "Codeberg" && r[3].url.find("&q=paint") != std::string::npos);
	CHECK(SearchRequests("")[0].url.find("q=haiku%20in") != std::string::npos);
	CHECK(SearchRequests("")[3].url.find("&q=haiku") != std::string::npos);

	// made for Haiku or Renku (descriptions from real search results)
	CHECK(ForHaikuOrRenku(P("HaikuArchives/BeShare", "Easy filesharing for Haiku")));
	CHECK(ForHaikuOrRenku(P("idumych/PowerPaint", "A native Haiku port of JS Paint")));
	CHECK(ForHaikuOrRenku(P("idumych/powersnitch", "Application firewall for Renku OS")));
	CHECK(ForHaikuOrRenku(P("idumych/powerup", "Install and update Haiku/Renku apps")));
	CHECK(ForHaikuOrRenku(P("idumych/powermix", "A 3D sound mixer for Haiku and Linux")));
	CHECK(ForHaikuOrRenku(P("sikosis/sakura",
		"Sakura is a native media player for the Haiku Operating System.")));
	CHECK(ForHaikuOrRenku(P("parnikkapore/hk-SimplePlayer", "Playback via the Be/Haiku API")));
	CHECK(ForHaikuOrRenku(P("RenkuOS/RenkuOSPorts", "RenkuOS package builds")));
	CHECK(ForHaikuOrRenku(P("a/b", "", {"Haiku-OS"})));
	CHECK(ForHaikuOrRenku(P("haiku/haiku", "The Haiku operating system.")));
	// not: the other haikus and Renkus
	CHECK(!ForHaikuOrRenku(P("SwissDataScienceCenter/renku", "Renku provides a platform")));
	CHECK(!ForHaikuOrRenku(P("a/two-player-auctions", "JAX/Haiku implementation", {"haiku"})));
	CHECK(!ForHaikuOrRenku(P("a/writer", "Prompts for haiku poems")));
	CHECK(!ForHaikuOrRenku(P("a/video-vibes", "Vibe coded video player with Haiku 4.5")));
	CHECK(!ForHaikuOrRenku(P("a/clone", "Haiku's Media Player in WinUI 3")));
	CHECK(!ForHaikuOrRenku(P("DavidHDev/haiku", "A collection of React Hooks")));
	CHECK(!ForHaikuOrRenku(P("HaikuTeam/core",
		"Interactive UI animation engine for the Web. Core renderer for Haiku Animator.")));
	CHECK(!ForHaikuOrRenku(P("a/haiku-readme", "Generate tech-themed haiku SVGs", {"haiku"})));
	CHECK(ForHaikuOrRenku(P("HaikuArchives/BePDF", "BePDF is a PDF viewer.", {"haiku"})));
	CHECK(ForHaikuOrRenku(P("a/Weather", "A weather app for Haiku", {"haiku"})));

	std::vector<Project> found;
	std::string e;
	CHECK(ReadSearch(Source::GitHub, R"({"total_count": 3, "items": [
		{"full_name": "a/low", "description": "for Haiku", "topics": [], "stargazers_count": 2},
		{"full_name": "b/high", "description": "Renku OS app", "topics": ["x"], "stargazers_count": 40},
		{"full_name": "../bad", "description": "for Haiku", "stargazers_count": 99}]})", found, e));
	CHECK(found.size() == 2 && found[1].stars == 40 && found[1].topics[0] == "x");
	CHECK(found[0].source.WebUrl() == "https://github.com/a/low");
	std::vector<Project> list;
	MergeProjects(list, found);
	MergeProjects(list, found);
	CHECK(list.size() == 2 && list[0].source.path == "b/high");
	found.clear();
	CHECK(ReadSearch(Source::GitLab, R"([{"path_with_namespace": "g/sub/p",
		"description": "Barrier client for the Haiku operating system", "star_count": 5}])",
		found, e));
	CHECK(found.size() == 1 && found[0].source.kind == Source::GitLab
		&& found[0].source.WebUrl() == "https://gitlab.com/g/sub/p");
	found.clear();
	CHECK(ReadSearch(Source::Forgejo, R"({"ok": true, "data": [{"full_name": "o/r",
		"description": "", "stars_count": 1}]})", found, e));
	CHECK(found.size() == 1 && found[0].source.WebUrl() == "https://codeberg.org/o/r");
	CHECK(!ReadSearch(Source::GitHub, R"({"message": "API rate limit exceeded"})", found, e)
		&& e == "API rate limit exceeded");
	CHECK(!ReadSearch(Source::Forgejo, "Search and filtering is seeing a high influx", found, e));
}


static void
TestDefaults()
{
	CHECK(DefaultApps().size() == 9);
	CHECK(AddressKey("github.com/idumych/PowerVM/releases") == "https://github.com/idumych/powervm");
	CHECK(AddressKey("not an address").empty());
	CHECK(IsDefaultApp("https://github.com/IDUMYCH/powersnitch"));
	CHECK(!IsDefaultApp("https://github.com/someone/powersnitch"));

	// a new user gets all of them
	CHECK(DefaultsToAdd({}, {}).size() == 9);
	// listed ones (any spelling) aren't added twice
	std::vector<std::string> add = DefaultsToAdd(
		{"https://github.com/idumych/POWERSNITCH", "https://github.com/x/y"}, {});
	CHECK(add.size() == 8);
	CHECK(std::find(add.begin(), add.end(), "https://github.com/idumych/powersnitch") == add.end());
	// removed ones stay removed
	add = DefaultsToAdd({}, {AddressKey("https://github.com/idumych/powermix")});
	CHECK(add.size() == 8);
	CHECK(std::find(add.begin(), add.end(), "https://github.com/idumych/powermix") == add.end());
	// all listed: nothing to add
	CHECK(DefaultsToAdd(DefaultApps(), {}).empty());
}


int
main()
{
	TestJson();
	TestParseSource();
	TestAssets();
	TestRelease();
	TestRun();
	TestSearch();
	TestDefaults();
	printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
	return failures != 0;
}
