// Host-side tests of the portable core: make test
#include "Archive.h"
#include "Catalog.h"
#include "Defaults.h"
#include "Hds.h"
#include "Json.h"
#include "Run.h"
#include "Search.h"
#include "Source.h"
#include "Spritz.h"
#include "SpritzLatest.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <zlib.h>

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
	// \u takes exactly four hex digits
	CHECK(ParseJson("\"\\u0041\"", j) && j.str == "A");
	CHECK(!ParseJson("\"\\u+041\"", j) && !ParseJson("\"\\u0x41\"", j));
	CHECK(!ParseJson("\"\\u-001\"", j) && !ParseJson("\"\\u 041\"", j));
	// a lone surrogate half is U+FFFD, and what follows it is read as usual
	CHECK(ParseJson("\"\\ud83dx\"", j) && j.str == "\xef\xbf\xbdx");
	CHECK(ParseJson("\"\\ud83d\\u0041\"", j) && j.str == "\xef\xbf\xbd" "A");
	CHECK(ParseJson("\"\\ude00y\"", j) && j.str == "\xef\xbf\xbdy");
	// a repeated key: the last value, not both merged
	CHECK(ParseJson(R"({"a": [1], "a": [2]})", j) && j["a"].items.size() == 1
		&& j["a"].items[0].str == "2");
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
	// scheme and host case aside; owner and repo as typed
	CHECK(ParseSource("https://GitHub.com/Owner/Repo", s, e) && s.kind == Source::GitHub
		&& s.path == "Owner/Repo" && s.WebUrl() == "https://github.com/Owner/Repo");
	CHECK(ParseSource("HTTPS://github.com/o/r", s, e) && s.path == "o/r");
	CHECK(ParseSource("HTTP://GitLab.example.org/g/r", s, e) && s.kind == Source::GitLab
		&& s.base == "http://gitlab.example.org");
	// a page inside a GitLab project isn't part of its path
	CHECK(ParseSource("https://gitlab.com/g/r/tree/main", s, e) && s.path == "g/r");
	CHECK(ParseSource("https://gitlab.com/g/sub/r/blob/main/README.md", s, e) && s.path == "g/sub/r");
	CHECK(ParseSource("https://gitlab.com/g/tags", s, e) && s.path == "g/tags");
	// releases, tags, issues and merge_requests are under /-/ now, so they can be names
	CHECK(ParseSource("https://gitlab.com/g/releases", s, e) && s.path == "g/releases");
	CHECK(ParseSource("https://gitlab.com/g/sub/issues", s, e) && s.path == "g/sub/issues");
	CHECK(ParseSource("https://gitlab.com/g/tags/merge_requests", s, e)
		&& s.path == "g/tags/merge_requests");
	CHECK(ParseSource("https://gitlab.com/g/r/-/tags", s, e) && s.path == "g/r");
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
	CHECK(SplitPackageFile("powerdesk_0.2.0-1_amd64.deb", p, v) && p == "powerdesk" && v == "0.2.0-1");
	CHECK(SplitPackageFile("vlc_3.0.23~rc1-6_arm64.deb", p, v) && p == "vlc" && v == "3.0.23~rc1-6");
	CHECK(!SplitPackageFile("hello_amd64.deb", p, v));
	CHECK(!SplitPackageFile("hello.deb", p, v));

	// on V\OS: the .deb for the Debian arch; an .hpkg never matches it, nor a .deb x86_64
	std::vector<std::string> release = {"folio-0.1.5-1-x86_64.hpkg", "folio_0.1.5-1_arm64.deb",
		"folio-dbgsym_0.1.5-1_amd64.deb", "folio_0.1.5-1_amd64.deb"};
	CHECK(PickAsset(release, "amd64", "folio") == 3);
	CHECK(PickAsset(release, "arm64", "folio") == 1);
	CHECK(PickAsset(release, "x86_64", "folio") == 0);
	CHECK(PickAsset({"data_1.0-1_all.deb", "app_1.0-1_amd64.deb"}, "amd64", "x") == 1);
	CHECK(PickAsset({"data_1.0-1_all.deb"}, "amd64") == 0);
	CHECK(PickAsset({"foo-dev_1-1_amd64.deb"}, "amd64") == -1);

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
		"published_at": "2026-12-14T18:15:47Z",
		"assets": [{"name": "b-0.3.1-1-x86_64.hpkg", "size": 1900000,
		"browser_download_url": "https://github.com/a/b/releases/download/v0.3.1/b-0.3.1-1-x86_64.hpkg"}]})";
	Release r;
	std::string e;
	CHECK(ReadRelease(Source::GitHub, github, "x86_64", r, e));
	CHECK(r.tag == "v0.3.1" && r.package == "b" && r.version == "0.3.1-1" && r.size == 1900000);
	CHECK(r.date == 1797272147);
	CHECK(r.assetUrl.find("/download/v0.3.1/") != std::string::npos);
	CHECK(!ReadRelease(Source::GitHub, github, "arm64", r, e) && e.find("arm64") != std::string::npos);
	// tags and pages are kept in settings: bounded
	std::string longTag = std::string(github).replace(std::string(github).find("v0.3.1"), 6,
		std::string(300, 'v'));
	CHECK(!ReadRelease(Source::GitHub, longTag, "x86_64", r, e));
	std::string longPage = std::string(github).replace(std::string(github).find("https://github.com/a/b/releases/tag"),
		35, "https://github.com/" + std::string(2100, 'a'));
	CHECK(ReadRelease(Source::GitHub, longPage, "x86_64", r, e) && r.page.empty());

	const char* gitlab = R"({"tag_name": "1.0", "_links": {"self": "https://gitlab.com/g/p/-/releases/1.0"},
		"assets": {"links": [{"name": "p-1.0-1-x86_64.hpkg", "url": "https://x/1",
		"direct_asset_url": "https://gitlab.com/g/p/-/releases/1.0/downloads/p.hpkg"}]}})";
	CHECK(ReadRelease(Source::GitLab, gitlab, "x86_64", r, e));
	CHECK(r.assetUrl == "https://gitlab.com/g/p/-/releases/1.0/downloads/p.hpkg");
	CHECK(r.page == "https://gitlab.com/g/p/-/releases/1.0" && r.size == 0 && r.date == 0);

	CHECK(ParseIsoTime("1970-01-01T00:00:00Z") == 0);
	CHECK(ParseIsoTime("2000-03-01T00:00:00Z") == 951868800);		// after a leap day
	CHECK(ParseIsoTime("2026-12-14T19:15:47.123+01:00") == 1797272147);
	CHECK(ParseIsoTime("2026-12-14") == 0);
	CHECK(ParseIsoTime("2026-12-14T18:15:47") == 0);				// no zone
	CHECK(ParseIsoTime("") == 0);

	CHECK(!ReadRelease(Source::GitHub, R"({"message": "Not Found"})", "x86_64", r, e));
	CHECK(!ReadRelease(Source::GitHub, "<html>", "x86_64", r, e));
	CHECK(!ReadRelease(Source::Forgejo, R"({"tag_name": "1", "assets": [{"name": "p-1-1-x86_64.hpkg",
		"browser_download_url": "file:///etc/passwd"}]})", "x86_64", r, e));

	// http only from a forge that is itself on http (the test fixture)
	const char* plain = R"({"tag_name": "1", "html_url": "http://10.0.0.2:8765/t/p/releases/tag/1",
		"assets": [{"name": "p-1-1-x86_64.hpkg",
		"browser_download_url": "http://10.0.0.2:8765/t/p/releases/download/1/p-1-1-x86_64.hpkg"}]})";
	CHECK(!ReadRelease(Source::Forgejo, plain, "x86_64", r, e) && e.find("http") != std::string::npos);
	CHECK(ReadRelease(Source::Forgejo, plain, "x86_64", r, e, "", true));
	CHECK(r.page == "http://10.0.0.2:8765/t/p/releases/tag/1");

	// a release page that isn't a web address isn't kept
	const char* odd = R"j({"tag_name": "1", "html_url": "javascript:alert(1)",
		"assets": [{"name": "p-1-1-x86_64.hpkg",
		"browser_download_url": "https://example.org/p-1-1-x86_64.hpkg"}]})j";
	CHECK(ReadRelease(Source::GitHub, odd, "x86_64", r, e) && r.page.empty());
	const char* file = R"({"tag_name": "1", "html_url": "file:///boot/home/x",
		"assets": [{"name": "p-1-1-x86_64.hpkg",
		"browser_download_url": "https://example.org/p-1-1-x86_64.hpkg"}]})";
	CHECK(ReadRelease(Source::GitHub, file, "x86_64", r, e) && r.page.empty());

	// the release's other packages, for a package that needs one (xine needs xine_lib)
	const char* xine = R"({"tag_name": "v0.1.0", "assets": [
		{"name": "SHA256SUMS", "browser_download_url": "https://x/SHA256SUMS", "size": 289},
		{"name": "xine-0.1.0-1-x86_64.hpkg", "browser_download_url": "https://x/xine", "size": 364991},
		{"name": "xine_lib-1.2.13-1-x86_64.hpkg", "browser_download_url": "https://x/lib", "size": 2636843},
		{"name": "xine_lib_devel-1.2.13-1-x86_64.hpkg", "browser_download_url": "https://x/devel"},
		{"name": "xine_skins-1-1-any.hpkg", "browser_download_url": "http://x/skins"},
		{"name": "other-1-1-arm64.hpkg", "browser_download_url": "https://x/arm"}]})";
	CHECK(ReadRelease(Source::GitHub, xine, "x86_64", r, e, "xine-haiku"));
	CHECK(r.package == "xine" && r.othersRead);
	CHECK(r.others.size() == 1 && r.others[0].name == "xine_lib-1.2.13-1-x86_64.hpkg"
		&& r.others[0].url == "https://x/lib" && r.others[0].size == 2636843);
	CHECK(ReadRelease(Source::GitHub, xine, "x86_64", r, e, "xine-haiku", true));
	CHECK(r.others.size() == 2 && r.others[1].name == "xine_skins-1-1-any.hpkg");
	// addresses are kept in settings: plain and bounded, and at most 20 others
	std::string longUrl = "https://x/" + std::string(2000, 'a');
	std::string bad = R"({"tag_name": "1", "assets": [
		{"name": "p-1-1-x86_64.hpkg", "browser_download_url": "https://x/p"},
		{"name": "q-1-1-any.hpkg", "browser_download_url": "https://x/q r"},
		{"name": "s-1-1-any.hpkg", "browser_download_url": ")" + longUrl + R"("})";
	for (int n = 0; n < 25; n++)
		bad += R"(, {"name": "o)" + std::to_string(n) + R"(-1-1-any.hpkg", "browser_download_url": "https://x/o"})";
	bad += "]}";
	CHECK(ReadRelease(Source::GitHub, bad, "x86_64", r, e));
	CHECK(r.others.size() == 20 && r.others[0].name == "o0-1-1-any.hpkg");
	CHECK(!ReadRelease(Source::GitHub, R"({"tag_name": "1", "assets": [{"name": "p-1-1-x86_64.hpkg",
		"browser_download_url": "https://x/a"b"}]})", "x86_64", r, e));
	CHECK(!ReadRelease(Source::GitHub, R"({"tag_name": "1", "assets": [{"name": "p-1-1-x86_64.hpkg",
		"browser_download_url": ")" + longUrl + R"("}]})", "x86_64", r, e));
	CHECK(OtherAssets({"a-1-1-x86_64.hpkg", "a-1-1-any.hpkg", "b-1-1-any.hpkg"}, "x86_64", 0)
		== std::vector<int>{2});
	CHECK(OtherAssets({"a_1-1_amd64.deb", "a-dev_1-1_amd64.deb", "liba1_1-1_amd64.deb"},
		"amd64", 0) == std::vector<int>{2});

	CHECK(ProjectPackageName("power-theme") == "powertheme");
	CHECK(ProjectPackageName("PowerVM") == "powervm");
	CHECK(ProjectPackageName("hello_world") == "hello_world");
}


static void
TestNeededPackages()
{
	CHECK(ResolvableName("lib:libxine>=2") == "lib:libxine");
	CHECK(ResolvableName(" libfoo (>= 1.2) ") == "libfoo");
	CHECK(ResolvableName("lib:libxine = 2.11.0 (compatible >= 2)") == "lib:libxine");
	CHECK(ResolvableName("haiku") == "haiku");
	CHECK(SplitRelations("a (>= 1), b | c ,, ") == (std::vector<std::string>{"a (>= 1)", "b | c"}));
	CHECK(SplitRelations("").empty());

	// xine's release: the app, its library, and a plugin pack nothing needs
	PackageNeeds app = { "xine", {"xine = 0.1.0", "app:xine = 0.1.0", "cmd:xine"},
		{"haiku>=r1~beta6", "lib:libxine>=2"} };
	PackageNeeds lib = { "xine_lib", {"xine_lib = 1.2.13", "lib:libxine = 2.11.0 (compatible >= 2)"},
		{"haiku>=r1~beta6", "lib:libavcodec>=60"} };
	PackageNeeds plugins = { "xine_plugins", {"xine_plugins = 1"}, {"lib:libxine>=2"} };
	CHECK(NeededPackages(app, {plugins, lib}) == std::vector<size_t>{1});
	CHECK(NeededPackages(app, {plugins}).empty());
	CHECK(NeededPackages(lib, {app, plugins}).empty());
	// what a chosen one needs in turn, whatever the order
	PackageNeeds data = { "xine_data", {}, {} };
	PackageNeeds lib2 = lib;
	lib2.depends.push_back("xine_data");
	CHECK(NeededPackages(app, {data, lib2}) == (std::vector<size_t>{1, 0}));
	// Debian: by package name or Provides, with alternatives
	PackageNeeds deb = { "xine", {}, {"libc6 (>= 2.36)", "libxine2 (>= 1.2) | libxine-any"} };
	PackageNeeds debLib = { "libxine2", {}, {"libc6"} };
	PackageNeeds debAlt = { "xine-lib-haiku", {"libxine-any"}, {} };
	CHECK(NeededPackages(deb, {debLib}) == std::vector<size_t>{0});
	CHECK(NeededPackages(deb, {debAlt, debLib}) == std::vector<size_t>{0});
	// a package that provides what it needs itself needs nothing
	PackageNeeds self = { "a", {"lib:liba"}, {"lib:liba>=1"} };
	CHECK(NeededPackages(self, {lib}).empty());
	// an installed name the release also ships doesn't count: the update's own companion
	// is taken (xine 0.2 needs xine_lib 2 while xine_lib 1 is installed)
	PackageNeeds ssl = { "app", {}, {"lib:libssl>=3"} };
	PackageNeeds sslLib = { "openssl_old", {"lib:libssl = 1.1"}, {} };
	CHECK(NeededPackages(ssl, {sslLib}) == std::vector<size_t>{0});
	// the system's own provide wins over an unrelated release package that bundles it:
	// app_tools isn't an installed package's update, so zlib's lib:libz stands
	CHECK(NeededPackages(ssl, {sslLib}, {"openssl3", "lib:libssl = 3.0.13"}, {"openssl3"}).empty());
	PackageNeeds viewer = { "viewer", {}, {"lib:libz"} };
	PackageNeeds tools = { "app_tools", {"app_tools = 1", "lib:libz = 1.3"}, {} };
	CHECK(NeededPackages(viewer, {tools}, {"zlib", "lib:libz = 1.3.1"}, {"zlib"}).empty());
	CHECK(NeededPackages(viewer, {tools}) == std::vector<size_t>{0});
	CHECK(NeededPackages(ssl, {sslLib}, {"openssl3"}, {"openssl3"}) == std::vector<size_t>{0});
	CHECK(NeededPackages(app, {plugins, lib}, {"xine_lib", "lib:libxine = 1.0"}, {"xine_lib"})
		== std::vector<size_t>{1});
	// what the system has that the release doesn't ship still meets a need: an installed
	// alternative isn't replaced by the release's copy
	CHECK(NeededPackages(deb, {debLib}, {"libc6", "libxine-any"}, {"libc6"}).empty());
	// foo-ng provides foo: a release "foo" isn't its update, so the system's foo stands
	PackageNeeds needsFoo = { "app", {}, {"foo"} };
	PackageNeeds foo = { "foo", {}, {} };
	CHECK(NeededPackages(needsFoo, {foo}, {"foo-ng", "foo"}, {"foo-ng"}).empty());
}


static void
TestRun()
{
	std::string out;
	CHECK(Run({"sh", "-c", "echo hi; echo err >&2; exit 3"}, out) == 3);
	CHECK(out == "hi\nerr\n");
	CHECK(Run({"no-such-program-powerup"}, out) == -1);
	CHECK(Run({"echo", "a 'b' $HOME"}, out) == 0 && out == "a 'b' $HOME\n");
	std::string streamed;
	CHECK(Run({"sh", "-c", "echo one; echo two >&2; exit 1"}, out,
		[&](const std::string& piece) { streamed += piece; }) == 1);
	CHECK(out == "one\ntwo\n" && streamed == out);
	// no terminal and nothing to read, even when the app has both
	CHECK(Run({"sh", "-c", "cat; tty || true"}, out) == 0 && out == "not a tty\n");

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
	// Renku: stderr's "***" line arrived before the buffered prompt on stdout
	CHECK(PkgmanReason("The following changes will be made:\n  in system:\n"
		"    install package commandscheduler-1.0-1 from repository HaikuPorts\n"
		"*** Failed to download package commandscheduler: Interrupted system call\n"
		"Continue? [yes/no] (yes) : yes\n")
		== "Failed to download package commandscheduler: Interrupted system call");
	CHECK(PkgmanReason("  100% repochecksum-1 [65 bytes]\n"
		"*** Failed to find a match for \"nosuchpkgxyz\": Name not found\n"
		"Validating checksum for HaikuPorts...done.\n")
		== "Failed to find a match for \"nosuchpkgxyz\": Name not found");
	CHECK(PkgmanReason("a\nerror: disk full\nlast\n") == "error: disk full");

	// Run() with standard input, as pkgman's prompt is answered
	CHECK(Run({"sh", "-c", "read a; echo got $a"}, out, "n\n") == 0 && out == "got n\n");
}


static void
TestPlanConfirmation()
{
	std::vector<PkgmanChange> plan(1);
	plan[0].package = "folio";
	CHECK(PlanNeedsConfirmation("uninstall", plan, {"folio"}));
	CHECK(!PlanNeedsConfirmation("install", plan, {"folio"}));
	// an update whose plan uninstalls a package
	std::vector<PkgmanChange> update = plan;
	update[0].kind = PkgmanChange::Upgrade;
	update.push_back(PkgmanChange());
	update.back().kind = PkgmanChange::Uninstall;
	update.back().package = "old_lib";
	CHECK(PlanNeedsConfirmation("update", update, {"folio"}));
	// a forge release's other package replacing an installed one
	std::vector<PkgmanChange> forge = plan;
	forge[0].from = "local file";
	forge.push_back(PkgmanChange());
	forge.back().kind = PkgmanChange::Upgrade;
	forge.back().package = "openssl3";
	forge.back().from = "repository HaikuPorts";
	CHECK(PlanNeedsConfirmation("install", forge, {"folio"}));
	forge.back().from = "local file";
	CHECK(PlanNeedsConfirmation("install", forge, {"folio"}));
	// a package the user chose, upgraded alone: no question
	std::vector<PkgmanChange> chosen = forge;
	chosen.pop_back();
	chosen[0].kind = PkgmanChange::Upgrade;
	CHECK(!PlanNeedsConfirmation("update", chosen, {"folio"}));
	// up to kQuietExtras other packages go ahead without asking
	for (int i = 0; i < 10; i++) {
		plan.push_back(PkgmanChange());
		plan.back().package = "lib" + std::to_string(i);
	}
	CHECK(!PlanNeedsConfirmation("install", plan, {"folio"}));
	plan.push_back(PkgmanChange());
	plan.back().package = "lib10";
	CHECK(PlanNeedsConfirmation("install", plan, {"folio"}));
}


static void
TestAptPlan()
{
	// captured from apt-get -s on VitruvianOS 0.7.0
	const char* note = "NOTE: This is only a simulation!\n"
		"      apt-get needs root privileges for real execution.\n"
		"Reading package lists...\nBuilding dependency tree...\nReading state information...\n";
	std::vector<PkgmanChange> c;
	CHECK(ReadAptPlan(std::string(note) + "The following NEW packages will be installed:\n"
		"  powerdesk\n0 upgraded, 1 newly installed, 0 to remove and 2 not upgraded.\n"
		"Inst powerdesk (0.2.0-1 local-deb [amd64])\n"
		"Conf powerdesk (0.2.0-1 local-deb [amd64])\n", c));
	CHECK(c.size() == 1 && c[0].kind == PkgmanChange::Install && c[0].package == "powerdesk"
		&& c[0].version == "0.2.0-1" && c[0].newVersion.empty() && c[0].from == "local file");

	CHECK(ReadAptPlan(std::string(note) + "Remv dh-vos [0.7.0+git250.5902691-1]\n"
		"Remv vos-buildtools [0.7.0+git250.5902691-1]\n", c));
	CHECK(c.size() == 2 && c[1].kind == PkgmanChange::Uninstall
		&& c[1].package == "vos-buildtools" && c[1].version == "0.7.0+git250.5902691-1");

	CHECK(ReadAptPlan(std::string(note) + "Inst folio [0.1.4-1] (0.1.5-1 local-deb [amd64])\n"
		"Inst libfoo1 (2.0-1 Debian:13.2/stable [amd64])\n", c));
	CHECK(c.size() == 2 && c[0].kind == PkgmanChange::Upgrade && c[0].version == "0.1.4-1"
		&& c[0].newVersion == "0.1.5-1" && c[1].kind == PkgmanChange::Install
		&& c[1].from == "Debian:13.2/stable");

	// nothing to do
	CHECK(ReadAptPlan(std::string(note) + "Package 'nano' is not installed, so not removed\n", c)
		&& c.empty());

	const char* bad = "NOTE: This is only a simulation!\nReading package lists...\n"
		"E: Unsupported file /tmp/nonexistent.deb given on commandline\n";
	CHECK(!ReadAptPlan(bad, c));
	CHECK(AptReason(bad) == "Unsupported file /tmp/nonexistent.deb given on commandline");
	CHECK(!ReadAptPlan("", c));
	// captured from apt-get -s on VitruvianOS 0.7.0: a .deb built for 0.6
	CHECK(AptReason(std::string(note) + "Some packages could not be installed.\n"
		"The following packages have unmet dependencies:\n"
		" folio : Depends: vos (< 0.7~) but 0.7.0+git250.5902691-1 is to be installed\n"
		"E: Unable to correct problems, you have held broken packages.\n")
		== "folio : Depends: vos (< 0.7~) but 0.7.0+git250.5902691-1 is to be installed");
	CHECK(AptReason("Error executing command as another user: Request dismissed\n")
		== "Error executing command as another user: Request dismissed");
	CHECK(AptReason("Error executing command as another user: Not authorized\n\n"
		"This incident has been reported.\n")
		== "Error executing command as another user: Not authorized");
}


static void
TestPkgmanPlan()
{
	// captured from pkgman on Haiku R1/beta6 (answered "n")
	std::vector<PkgmanChange> c;
	CHECK(ReadPkgmanPlan("  100% repochecksum-1 [65 bytes]\n"
		"Validating checksum for Haiku...done.\n"
		"  100% repochecksum-1 [64 bytes]\n"
		"Validating checksum for HaikuPorts...done.\n"
		"The following changes will be made:\n"
		"  in system:\n"
		"    install package 2048-1.1.1-1 from repository HaikuPorts\n"
		"Continue? [yes/no] (yes) : ", c));
	CHECK(c.size() == 1 && c[0].kind == PkgmanChange::Install && c[0].package == "2048"
		&& c[0].version == "1.1.1-1" && c[0].from == "repository HaikuPorts"
		&& c[0].location == "system");

	CHECK(ReadPkgmanPlan("The following changes will be made:\n"
		"  in system:\n"
		"    uninstall package git-2.54.0-1\n"
		"    uninstall package webpositive-r1~beta6_hrev59866_79-1\n"
		"    uninstall package mesa_swpipe-22.0.5-3\n"
		"    uninstall package zstd-1.5.6-2\n"
		"Continue? [yes/no] (yes) : ", c));
	CHECK(c.size() == 4 && c[1].kind == PkgmanChange::Uninstall
		&& c[1].package == "webpositive" && c[1].version == "r1~beta6_hrev59866_79-1"
		&& c[3].package == "zstd" && c[3].from.empty());

	CHECK(ReadPkgmanPlan("The following changes will be made:\n"
		"  in system:\n"
		"    install package mypaint_brushes-2.0.2-1 from repository HaikuPorts\n"
		"    upgrade package xz_utils-5.8.3-1 to 5.8.4-1 from repository HaikuPorts\n"
		"  in home:\n"
		"    upgrade package hello-1.0.1-1 to 1.0.0-1 from local file\n"
		"Continue? [yes/no] (yes) : ", c));
	CHECK(c.size() == 3 && c[1].kind == PkgmanChange::Upgrade && c[1].package == "xz_utils"
		&& c[1].version == "5.8.3-1" && c[1].newVersion == "5.8.4-1"
		&& c[2].from == "local file" && c[2].location == "home");

	CHECK(ReadPkgmanPlan("  100% repochecksum-1 [64 bytes]\n"
		"bash-5.3.015-1 from repository system is already installed.\n"
		"Nothing to do.\n"
		"Validating checksum for HaikuPorts...done.\n", c) && c.empty());
	CHECK(!ReadPkgmanPlan("*** Failed to find a match for \"yatzy\": Name not found\n", c));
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
	// a Haiku topic or owner wins over a word poems and LLMs use
	CHECK(ForHaikuOrRenku(P("a/chat", "A native Haiku app to chat with an LLM", {"haiku-os"})));
	CHECK(ForHaikuOrRenku(P("HaikuArchives/gptpart", "GPT partition editor")));
	CHECK(!ForHaikuOrRenku(P("a/commit-haiku", "Turn your git commit messages to haiku")));
	CHECK(!ForHaikuOrRenku(P("a/commit-poet", "Haikus for your git commit messages")));
	CHECK(ForHaikuOrRenku(P("a/git", "A git client for Haiku: stage files, write commit messages, push")));
	CHECK(!ForHaikuOrRenku(P("a/senryu", "A random generator for haiku and senryu")));
	CHECK(!ForHaikuOrRenku(P("a/haiku-gen", "Generates a haiku for the day")));
	CHECK(ForHaikuOrRenku(P("a/gen", "A code generator for Haiku")));
	// packaging tools that generate things for Haiku aren't poem generators
	CHECK(ForHaikuOrRenku(P("a/appimage2hpkg", "Generates Haiku packages (hpkg) from AppImages")));
	CHECK(ForHaikuOrRenku(P("a/recipes", "Tool to generate haiku recipes for HaikuPorts")));
	CHECK(ForHaikuOrRenku(P("a/skel", "Haiku generator for BeOS-style app skeletons")));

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
	CHECK(DefaultApps().size() == 24);
	CHECK(IsDefaultApp("https://github.com/idumych/powerdepot"));
	CHECK(!IsDefaultApp("https://github.com/idumych/powerup"));
	CHECK(IsReplacedApp("https://github.com/IDUMYCH/PowerUp"));
	CHECK(!IsReplacedApp("https://github.com/idumych/PowerDepot"));
	CHECK(AddressKey("github.com/idumych/PowerVM/releases") == "https://github.com/idumych/powervm");
	CHECK(AddressKey("not an address").empty());
	CHECK(IsDefaultApp("https://github.com/IDUMYCH/powersnitch"));
	CHECK(!IsDefaultApp("https://github.com/someone/powersnitch"));

	// a new user gets all of them
	CHECK(DefaultsToAdd({}, {}).size() == DefaultApps().size());
	// listed ones (any spelling) aren't added twice
	std::vector<std::string> add = DefaultsToAdd(
		{"https://github.com/idumych/POWERSNITCH", "https://github.com/x/y"}, {});
	CHECK(add.size() == DefaultApps().size() - 1);
	CHECK(std::find(add.begin(), add.end(), "https://github.com/idumych/powersnitch") == add.end());
	// removed ones stay removed
	add = DefaultsToAdd({}, {AddressKey("https://github.com/idumych/powermix")});
	CHECK(add.size() == DefaultApps().size() - 1);
	CHECK(std::find(add.begin(), add.end(), "https://github.com/idumych/powermix") == add.end());
	// all listed: nothing to add
	CHECK(DefaultsToAdd(DefaultApps(), {}).empty());
}


static std::string
Gzip(const std::string& data)
{
	z_stream z = {};
	deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
	std::string out(deflateBound(&z, data.size()), '\0');
	z.next_in = (Bytef*)data.data();
	z.avail_in = data.size();
	z.next_out = (Bytef*)&out[0];
	z.avail_out = out.size();
	deflate(&z, Z_FINISH);
	out.resize(z.total_out);
	deflateEnd(&z);
	return out;
}


// One tar entry: a ustar header (with a checksum) and the data, padded to 512 bytes.
static std::string
TarEntry(const std::string& name, const std::string& data, char type = '0',
	const std::string& prefix = "", bool oldGnu = false)
{
	char h[512] = {};
	memcpy(h, name.data(), std::min<size_t>(name.size(), 100));
	snprintf(h + 100, 8, "%07o", 0644);
	snprintf(h + 124, 12, "%011o", (unsigned)data.size());
	h[156] = type;
	if (oldGnu)
		memcpy(h + 257, "ustar  ", 8);
	else {
		memcpy(h + 257, "ustar", 6);
		memcpy(h + 263, "00", 2);
	}
	memcpy(h + 345, prefix.data(), prefix.size());
	memset(h + 148, ' ', 8);
	unsigned sum = 0;
	for (unsigned char c : h)
		sum += c;
	snprintf(h + 148, 8, "%06o", sum);
	std::string entry(h, 512);
	entry += data;
	entry.append((512 - data.size() % 512) % 512, '\0');
	return entry;
}


static void
TestArchive()
{
	std::string text, out, e;
	for (int i = 0; i < 5000; i++)
		text += "line " + std::to_string(i) + "\n";
	CHECK(Gunzip(Gzip(text), out, e) && out == text);
	// two gzip members, as a concatenation of .gz files
	CHECK(Gunzip(Gzip("ab") + Gzip("cd"), out, e) && out == "abcd");
	std::string gz = Gzip(text);
	CHECK(!Gunzip(gz.substr(0, gz.size() / 2), out, e) && !e.empty() && out.empty());
	CHECK(!Gunzip(gz.substr(0, gz.size() - 4), out, e));	// no length in the trailer
	CHECK(!Gunzip("not gzip at all", out, e));
	CHECK(!Gunzip("", out, e));
	CHECK(!Gunzip(gz, out, e, 1000) && e == "The file is too large." && out.empty());
	CHECK(Gunzip(gz, out, e, text.size()) && out == text);

	std::string longName = "hicn/" + std::string(120, 'x') + "/icon.hvif";
	std::string tar = TarEntry("hicn/", "", '5')
		+ TarEntry("hicn/info.json", "{}")
		+ TarEntry("././@LongLink", longName + '\0', 'L')
		+ TarEntry(longName.substr(0, 100), "HVIF")
		+ TarEntry("link", "", '2')
		+ TarEntry("16.png", std::string(600, 'p'), '0', "hicn/pkg")
		+ std::string(1024, '\0')
		+ TarEntry("after-the-end", "x");
	std::vector<std::string> paths;
	std::vector<size_t> sizes;
	CHECK(ForEachTarFile(tar, [&](const std::string& path, const char* data, size_t size) {
		paths.push_back(path);
		sizes.push_back(size);
		return true;
	}));
	CHECK(paths.size() == 3 && paths[0] == "hicn/info.json" && paths[1] == longName
		&& paths[2] == "hicn/pkg/16.png");
	CHECK(sizes.size() == 3 && sizes[1] == 4 && sizes[2] == 600);
	// visit can stop early
	int count = 0;
	CHECK(ForEachTarFile(tar, [&](const std::string&, const char*, size_t) {
		return ++count < 2;
	}) && count == 2);
	// a bad checksum, data past the end
	std::string bad = tar;
	bad[512 + 10] ^= 1;
	CHECK(!ForEachTarFile(bad, [](const std::string&, const char*, size_t) { return true; }));
	CHECK(!ForEachTarFile(tar.substr(0, 512 * 2 + 100),
		[](const std::string&, const char*, size_t) { return true; }));
	// a pax header's path; an old GNU header's prefix field isn't a prefix
	std::string paxPath = "hicn/" + std::string(150, 'y') + "/64.png";
	std::string record = " path=" + paxPath + "\n";
	record = std::to_string(record.size() + 3) + record;
	paths.clear();
	CHECK(ForEachTarFile(TarEntry("PaxHeaders/x", "9 a=bcde\n" + record, 'x')
		+ TarEntry(paxPath.substr(0, 100), "P") + TarEntry("gnu.png", "G", '0', "junk", true)
		+ std::string(1024, '\0'),
		[&](const std::string& path, const char*, size_t) {
			paths.push_back(path);
			return true;
		}));
	CHECK(paths == (std::vector<std::string>{paxPath, "gnu.png"}));

	std::map<std::string, HdsIcon> icons;
	CHECK(ReadHdsIcons(TarEntry("hicn/info.json", "{}") + TarEntry("hicn/a/icon.hvif", "V")
		+ TarEntry("hicn/b/16.png", "1") + TarEntry("hicn/b/64.png", "6")
		+ TarEntry("hicn/c/readme", "?"), icons, e));
	CHECK(icons.size() == 2 && icons["a"].hvif == "V" && icons["b"].png16 == "1"
		&& icons["b"].png64 == "6" && icons["b"].hvif.empty());
}


static const char* kHdsPackages = R"({"info": {"agent": "hds"}, "items": [
	{"name": "medo", "isDesktop": true, "isNativeDesktop": true, "prominenceOrdering": 100,
		"derivedRating": 4.33, "derivedRatingSampleSize": 3,
		"pkgScreenshots": [{"code": "s2", "width": 800, "height": 600, "ordering": 2},
			{"code": "s1", "width": 1039, "height": 786, "ordering": 1}],
		"pkgCategories": [{"code": "audio"}, {"code": "video"}],
		"pkgVersions": [
			{"major": "1", "minor": "0", "micro": "0", "preRelease": "beta1", "revision": 1,
				"architectureCode": "x86_gcc2", "title": "Old Medo", "summary": "s",
				"description": "d", "payloadLength": 10},
			{"major": "1", "minor": "0", "micro": "0", "preRelease": "beta1.5", "revision": 2,
				"architectureCode": "x86_64", "title": "Medo", "summary": "A media editor",
				"description": "Edits video.", "payloadLength": 1377869,
				"createTimestamp": 1715700429086},
			{"major": "2", "revision": 1, "architectureCode": "source", "title": "Src",
				"summary": "", "description": "", "payloadLength": 5}]},
	{"name": "scons", "isDesktop": false, "isNativeDesktop": false, "prominenceOrdering": 1000,
		"derivedRatingSampleSize": 0, "pkgScreenshots": [], "pkgCategories": [],
		"pkgVersions": [
			{"major": "4", "minor": "6", "revision": 2, "architectureCode": "x86_64",
				"title": "SCons", "summary": "", "description": "", "payloadLength": 1},
			{"major": "4", "minor": "11", "micro": "1", "revision": 0, "architectureCode": "any",
				"title": "SCons", "summary": "", "description": "", "payloadLength": 2}]}
]})";


static void
TestHds()
{
	std::map<std::string, HdsPackage> packages;
	std::string e;
	CHECK(ReadHdsPackages(kHdsPackages, "x86_64", packages, e));
	CHECK(packages.size() == 2);
	const HdsPackage& medo = packages["medo"];
	CHECK(medo.version == "1.0.0~beta1.5-2" && medo.title == "Medo");
	CHECK(medo.summary == "A media editor" && medo.size == 1377869);
	CHECK(medo.date == 1715700429);
	CHECK(medo.rating > 4.32 && medo.rating < 4.34 && medo.ratingCount == 3);
	CHECK(medo.desktop && medo.nativeDesktop && medo.prominence == 100);
	CHECK(medo.categories == std::vector<std::string>({"audio", "video"}));
	CHECK(medo.screenshots.size() == 2 && medo.screenshots[0].code == "s1"
		&& medo.screenshots[0].width == 1039 && medo.screenshots[0].height == 786);
	const HdsPackage& scons = packages["scons"];
	CHECK(scons.rating == -1 && scons.ratingCount == 0 && !scons.desktop);
	CHECK(scons.version == "4.11.1" && scons.size == 2);	// "any" counts as the arch
	packages.clear();
	CHECK(ReadHdsPackages(kHdsPackages, "riscv64", packages, e));
	// none for the arch: the newest, but never a source package
	CHECK(packages["medo"].version == "1.0.0~beta1.5-2" && packages["medo"].title == "Medo");
	CHECK(!ReadHdsPackages("{\"items\": [", "x86_64", packages, e) && !e.empty());

	std::vector<HdsCategory> categories;
	CHECK(ReadHdsCategories(R"({"countries": [{"code": "AF", "name": "Afghanistan"}],
		"pkgCategories": [{"code": "audio", "name": "Audio"}, {"code": "games", "name": "Games"}]})",
		categories, e));
	CHECK(categories.size() == 2 && categories[1].code == "games" && categories[1].name == "Games");

	std::vector<HdsSource> sources;
	CHECK(ReadHdsSources(R"({"items": [
		{"code": "haikuports", "name": "HaikuPorts", "repositorySources": [
			{"code": "haikuports_x86_64", "identifier": "tag:haikuports.org,2013:hp/x86_64",
				"architectureCode": "x86_64", "extraIdentifiers": ["tag:old:hp"]},
			{"code": "haikuports_x86_gcc2", "identifier": "tag:haikuports.org,2013:hp/x86_gcc2",
				"architectureCode": "x86_gcc2", "extraIdentifiers": ["tag:old:hp"]}]},
		{"code": "besly", "repositorySources": [
			{"code": "besly_x86_64", "identifier": "tag:besly.de,2020:hap",
				"architectureCode": "x86_64", "extraIdentifiers": []}]}]})", sources, e));
	CHECK(sources.size() == 3 && sources[0].extraIdentifiers.size() == 1);
	CHECK(HdsSourceCode(sources, "tag:haikuports.org,2013:hp/x86_64", "x86_64") == "haikuports_x86_64");
	CHECK(HdsSourceCode(sources, "tag:old:hp", "x86_gcc2") == "haikuports_x86_gcc2");
	CHECK(HdsSourceCode(sources, "tag:besly.de,2020:hap", "x86_64") == "besly_x86_64");
	CHECK(HdsSourceCode(sources, "tag:besly.de,2020:hap", "arm64").empty());
	CHECK(HdsSourceCode(sources, "tag:renku-os.org,2026:renku", "x86_64").empty());
	CHECK(HdsSourceCode(sources, "", "x86_64").empty());

	CHECK(HdsPackagesUrl("haikuports_x86_64", "en")
		== "https://depot.haiku-os.org/__pkg/all-haikuports_x86_64-en.json.gz");
	CHECK(ScreenshotUrl("https://example.org/a.png", 320, 240) == "https://example.org/a.png");
	CHECK(ScreenshotUrl("file:///etc/passwd", 320, 240).empty());
	CHECK(ScreenshotUrl("abc", 320, 240) == HdsScreenshotUrl("abc", 320, 240));
	CHECK(HdsScreenshotUrl("abc", 320, 240)
		== "https://depot.haiku-os.org/__pkgscreenshot/abc.png?tw=320&th=240");
	// the code comes from the server: encoded, so it can't add to the query or path
	CHECK(HdsScreenshotUrl("a/b?c&d", 320, 240)
		== "https://depot.haiku-os.org/__pkgscreenshot/a%2Fb%3Fc%26d.png?tw=320&th=240");
}


static void
TestVersions()
{
	CHECK(CompareVersions("1.10", "1.9") > 0);
	CHECK(CompareVersions("1.9", "1.10") < 0);
	CHECK(CompareVersions("1.0", "1.0") == 0);
	CHECK(CompareVersions("1.0~beta1", "1.0") < 0);
	CHECK(CompareVersions("1.0", "1.0~beta1") > 0);
	CHECK(CompareVersions("1.0~beta2", "1.0~beta10") < 0);
	CHECK(CompareVersions("1.2.3-1", "1.2.3-2") < 0);
	CHECK(CompareVersions("1.2.3-10", "1.2.3-9") > 0);
	CHECK(CompareVersions("1.2.3", "1.2.3-1") < 0);
	CHECK(CompareVersions("r1~beta6_hrev59866_53-1", "r1~beta6_hrev59866_60-1") < 0);
	CHECK(CompareVersions("r1~beta6_hrev59866_60", "r1~beta6_hrev59866_53") > 0);
	CHECK(CompareVersions("1.2", "1.2.0") < 0);
	CHECK(CompareVersions("2", "10") < 0);
	CHECK(CompareVersions("1.2.3.10", "1.2.3.9") > 0);		// micro keeps the dots
	CHECK(CompareVersions("1.0a", "1.0b") < 0);
	CHECK(CompareVersions("1.01", "1.1") == 0);
	// a revision that isn't a number: compared as text, numbers in it as numbers
	CHECK(CompareVersions("1.0-1+deb12u1", "1.0-1+deb12u2") < 0);
	CHECK(CompareVersions("1.0-1+deb12u10", "1.0-1+deb12u9") > 0);
	CHECK(CompareVersions("1.0-1+deb12u1", "1.0-1") > 0);
	// Debian epochs outrank the rest; a missing one is 0
	CHECK(CompareVersions("1:1.0-1", "9.0-1") > 0 && CompareVersions("0:1.0-1", "1.0-1") == 0);
	CHECK(CompareVersions("2:0.1", "10:0.1") < 0);
	// a .deb's file name leaves the epoch out: the installed one's is taken
	CHECK(CompareReleaseVersion("1:2.0", "2.1") < 0 && CompareReleaseVersion("1:2.0", "2.0") == 0);
	CHECK(CompareReleaseVersion("1:2.0", "2:1.0") < 0 && CompareReleaseVersion("2.0", "2.1") < 0);
	CHECK(CompareVersions("1.0.0-beta", "1.0.0") < 0);
	CHECK(CompareVersions("1.0.0", "1.0.0-beta") > 0);
	CHECK(CompareVersions("1.0.0-beta", "1.0.0-rc") < 0);
	CHECK(CompareVersions("1.0", "1.0-0") == 0);
	// dpkg: '~' sorts before everything, even the end ("1.0-1~bpo12+1" is a backport of 1.0-1)
	CHECK(CompareVersions("1.0-1~bpo12+1", "1.0-1") < 0);
	CHECK(CompareVersions("1.0-1", "1.0-1~bpo12+1") > 0);
	CHECK(CompareVersions("1.0-1~bpo11+1", "1.0-1~bpo12+1") < 0);
	// digit revisions past int compare as numbers, not overflowed
	CHECK(CompareVersions("1.0-3000000000", "1.0-1") > 0);
	CHECK(CompareVersions("1.0-1", "1.0-3000000000") < 0);
	CHECK(CompareVersions("1.0-0001", "1.0-1") == 0);
	// with two '-' the last one starts a Debian revision, as in dpkg: "1.0-beta1-1" is
	// upstream 1.0-beta1, after 1.0 (so a forge's "2.0.0-beta-1" is after 2.0.0 too)
	CHECK(CompareVersions("1.0-beta1-1", "1.0-1") > 0);
	CHECK(CompareVersions("1.0-1", "1.0-beta1-1") < 0);
	CHECK(CompareVersions("1.0-beta1-1", "1.0-beta1-2") < 0);
	CHECK(CompareVersions("2.0.0-beta-1", "2.0.0") > 0);
	CHECK(CompareVersions("2.0.0-beta-1", "2.0.0-rc-1") < 0);
	CHECK(CompareVersions("2.0.0-rc-1", "2.0.0-rc-2") < 0);
	CHECK(CompareVersions("2.0.0-rc-2", "2.0.0-1") > 0);
	CHECK(CompareVersions("r1~beta5_hrev57937-1", "r1~beta5_hrev57937-2") < 0);
	CHECK(CompareVersions("r1~beta5_hrev57937-1", "r1") < 0);
	// a letter revision ranks below every empty or numbered one, so order isn't circular
	CHECK(CompareVersions("1.0.0-rc1", "1.0.0-1") < 0);
	CHECK(CompareVersions("1.0.0-1", "1.0.0-rc1") > 0);
	{
		std::vector<std::string> v = { "1.0.0-2", "1.0.0-rc1", "1.0.0", "1.0.0-beta", "1.0.0-1",
			"1.0.0-rc2", "1.0.0-1+deb12u1" };
		for (const std::string& a : v)
			for (const std::string& b : v)
				CHECK((CompareVersions(a, b) < 0) == (CompareVersions(b, a) > 0));
		std::sort(v.begin(), v.end(), [](const std::string& a, const std::string& b) {
			return CompareVersions(a, b) < 0; });
		CHECK(v == (std::vector<std::string>{ "1.0.0-beta", "1.0.0-rc1", "1.0.0-rc2", "1.0.0",
			"1.0.0-1", "1.0.0-1+deb12u1", "1.0.0-2" }));
	}

	Entry e;
	CHECK(!e.UpdateAvailable());
	e.installed = "1.0-1";
	CHECK(!e.UpdateAvailable());	// nothing offered
	e.available = "1.0-2";
	CHECK(e.UpdateAvailable());
	e.held = true;
	CHECK(!e.UpdateAvailable());	// pkgman's plan leaves it out
	e.held = false;
	e.available = "1.0-1";
	CHECK(!e.UpdateAvailable());
	e.installed = "1.1-1";
	CHECK(!e.UpdateAvailable());	// newer than offered
}


static void
TestLooksLikeApp()
{
	CHECK(LooksLikeApp("webpositive"));
	CHECK(LooksLikeApp("fontforge"));
	CHECK(LooksLikeApp("haikudepot"));
	CHECK(!LooksLikeApp("ffmpeg_devel"));
	CHECK(!LooksLikeApp("gcc_debuginfo"));
	CHECK(!LooksLikeApp("medo_source"));
	CHECK(!LooksLikeApp("python3_doc"));
	CHECK(!LooksLikeApp("libpng16"));
	CHECK(!LooksLikeApp("noto_sans_font"));
	CHECK(!LooksLikeApp("dejavu_fonts"));
	CHECK(!LooksLikeApp("18thcenturykurrentfont"));
	CHECK(!LooksLikeApp("haiku"));
	CHECK(!LooksLikeApp("haiku_loader"));
}


static PackageRecord
Record(const std::string& name, const std::string& version, const std::string& repository)
{
	PackageRecord r;
	r.name = name;
	r.version = version;
	r.summary = name + " summary";
	r.repository = repository;
	return r;
}


static const Entry*
Find(const std::vector<Entry>& entries, const std::string& name)
{
	for (const Entry& e : entries)
		if (e.name == name)
			return &e;
	return nullptr;
}


static void
TestCatalog()
{
	std::map<std::string, HdsPackage> hds;
	std::string e;
	CHECK(ReadHdsPackages(kHdsPackages, "x86_64", hds, e));

	std::vector<Entry> catalog = MergeCatalog(
		{Record("medo", "1.0.0~beta1.5-2", "HaikuPorts"), Record("zlib", "1.3-1", "HaikuPorts"),
			Record("zlib", "1.3.1-1", "Renku"), Record("zlib", "1.2-1", "Other"),
			Record("apple", "1.0-1", "HaikuPorts"), Record("libfoo", "2-1", "HaikuPorts")},
		{Record("zlib", "1.3-1", ""), Record("mytool", "0.1-1", "")}, hds);
	CHECK(catalog.size() == 5);

	const Entry* zlib = Find(catalog, "zlib");
	CHECK(zlib != nullptr && zlib->available == "1.3.1-1" && zlib->source == "Renku");
	CHECK(zlib != nullptr && zlib->installed == "1.3-1" && zlib->UpdateAvailable());
	CHECK(zlib != nullptr && !zlib->hdsKnown && zlib->desktop && zlib->title == "zlib");

	const Entry* mytool = Find(catalog, "mytool");
	CHECK(mytool != nullptr && mytool->installed == "0.1-1" && mytool->available.empty());
	CHECK(mytool != nullptr && mytool->summary == "mytool summary" && !mytool->UpdateAvailable());

	const Entry* medo = Find(catalog, "medo");
	CHECK(medo != nullptr && medo->hdsKnown && medo->title == "Medo" && medo->desktop);
	CHECK(medo != nullptr && medo->summary == "A media editor" && medo->rating > 4);
	CHECK(medo != nullptr && medo->prominence == 100 && medo->screenshots.size() == 2);
	CHECK(medo != nullptr && medo->size == 1377869 && medo->installed.empty());
	CHECK(!Find(catalog, "libfoo")->desktop);

	// sorted by title, case aside
	std::vector<std::string> titles;
	for (const Entry& entry : catalog)
		titles.push_back(entry.title);
	CHECK(titles == std::vector<std::string>({"apple", "libfoo", "Medo", "mytool", "zlib"}));

	// the same version in two repositories: the one with the lower priority number,
	// whatever their order or names
	{
		PackageRecord a = Record("tool", "1.0-1", "Alpha"), b = Record("tool", "1.0-1", "Beta");
		a.priority = 60;
		b.priority = 10;
		CHECK(Find(MergeCatalog({a, b}, {}, {}), "tool")->source == "Beta");
		CHECK(Find(MergeCatalog({b, a}, {}, {}), "tool")->source == "Beta");
		b.priority = 60;
		CHECK(Find(MergeCatalog({a, b}, {}, {}), "tool")->source == "Alpha");	// a tie: first
		b.version = "0.9-1";
		b.priority = 1;
		CHECK(Find(MergeCatalog({a, b}, {}, {}), "tool")->source == "Alpha");	// newer wins
	}

	// the newest version is another vendor's: still the update, installed from its file
	{
		PackageRecord spritz = Record("basilisk", "52.9.0-4", "Spritz"),
			mine = Record("basilisk", "52.9.0-3", "");
		spritz.vendor = "Spritz Depot";
		spritz.fileUrl = "https://example.org/packages/basilisk-52.9.0-4-x86_64.hpkg";
		mine.vendor = "Basilisk port";
		mine.providesApp = 1;	// the installed record is chosen for its provides
		std::vector<Entry> merged = MergeCatalog({spritz}, {mine}, {});
		const Entry* b = Find(merged, "basilisk");
		CHECK(b != nullptr && b->UpdateAvailable() && b->vendorChangeUrl == spritz.fileUrl);
		spritz.vendor = mine.vendor;
		merged = MergeCatalog({spritz}, {mine}, {});
		b = Find(merged, "basilisk");
		CHECK(b != nullptr && b->UpdateAvailable() && b->vendorChangeUrl.empty());
		spritz.vendor = "";		// unknown (V\OS): no change of vendor
		CHECK(Find(MergeCatalog({spritz}, {mine}, {}), "basilisk")->vendorChangeUrl.empty());
		// the installed vendor offers the same version too: a plain update, not a change
		spritz.vendor = "Spritz Depot";
		PackageRecord port = Record("basilisk", "52.9.0-4", "Port");
		port.vendor = mine.vendor;
		port.fileUrl = "https://example.org/port/basilisk-52.9.0-4-x86_64.hpkg";
		merged = MergeCatalog({spritz, port}, {mine}, {});
		b = Find(merged, "basilisk");
		CHECK(b != nullptr && b->UpdateAvailable() && !b->otherVendor && b->vendorChangeUrl.empty());
		// … an older one: still the change, to the other vendor's newer one
		port.version = "52.9.0-3";
		merged = MergeCatalog({spritz, port}, {mine}, {});
		b = Find(merged, "basilisk");
		CHECK(b != nullptr && b->otherVendor && b->vendorChangeUrl == spritz.fileUrl);
		// no file to fetch: still another vendor's (held back in the app, not "updated")
		spritz.fileUrl = "";
		CHECK(Find(MergeCatalog({spritz}, {mine}, {}), "basilisk")->otherVendor);
	}

	// apps by their "app:" provides when HaikuDepotServer doesn't know them; the name
	// guess only without provides
	{
		PackageRecord bash = Record("bash", "5-1", "HaikuPorts"),
			game = Record("libgame", "1-1", "HaikuPorts"), old = Record("oldtool", "1-1", "X");
		bash.providesApp = 0;
		game.providesApp = 1;
		std::vector<Entry> c = MergeCatalog({bash, game, old}, {}, {});
		CHECK(!Find(c, "bash")->desktop);
		CHECK(Find(c, "libgame")->desktop);			// "lib…", but it has an app
		CHECK(Find(c, "oldtool")->desktop);			// unknown: LooksLikeApp
		// an installed record that knows the provides, for a repository one that doesn't
		PackageRecord installedTool = Record("oldtool", "1-1", "");
		installedTool.providesApp = 0;
		CHECK(!Find(MergeCatalog({old}, {installedTool}, {}), "oldtool")->desktop);
		// HaikuDepotServer has the last word
		PackageRecord medo = Record("medo", "1.0.0~beta1.5-2", "HaikuPorts");
		medo.providesApp = 0;
		CHECK(Find(MergeCatalog({medo}, {}, hds), "medo")->desktop);
	}

	Entry forge;
	forge.kind = Entry::ForgeApp;
	forge.name = "zlib";
	forge.title = "Zlib from GitHub";
	forge.source = "GitHub";
	forge.address = "https://github.com/madler/zlib";
	forge.available = "1.4";
	Entry other = forge;
	other.name = "powermix";
	other.title = "PowerMix";
	other.address = "https://github.com/idumych/powermix";
	// zlib's repository package says it's that project, so the forge app takes it over
	for (Entry& e : catalog)
		if (e.name == "zlib")
			e.urls = {"https://github.com/madler/zlib"};
	MergeForgeApps(catalog, {forge, other});
	CHECK(catalog.size() == 6);
	zlib = Find(catalog, "zlib");
	CHECK(zlib != nullptr && zlib->kind == Entry::ForgeApp && zlib->source == "GitHub");
	// again, with a newer release: replaced by address, not added
	forge.available = "1.5";
	MergeForgeApps(catalog, {forge});
	CHECK(catalog.size() == 6 && Find(catalog, "zlib")->available == "1.5");
	CHECK(catalog[4].title == "PowerMix" && catalog.back().title == "Zlib from GitHub");
}


static void
TestForgeSameName()
{
	CHECK(SameProject("https://github.com/idumych/PowerPaint", "https://github.com/idumych/powerpaint"));
	CHECK(SameProject("http://www.github.com/idumych/powerpaint.git/", "https://github.com/idumych/PowerPaint"));
	CHECK(SameProject("https://github.com/idumych/powerpaint/releases", "https://github.com/idumych/powerpaint"));
	CHECK(!SameProject("https://github.com/idumych/powerpaint2", "https://github.com/idumych/powerpaint"));
	CHECK(!SameProject("https://www.gnu.org/software/hello/", "http://192.168.1.10:8765/test/hello"));
	CHECK(!SameProject("https://github.com", "https://github.com"));
	CHECK(!SameProject("https://github.com/idumych", "https://github.com/idumych"));

	std::map<std::string, HdsPackage> hds;
	HdsPackage gnu;
	gnu.name = "hello";
	gnu.title = "GNU Hello";
	gnu.summary = "An advanced \"Hello world!\" program";
	gnu.description = "The GNU Hello program produces a familiar, friendly greeting.";
	gnu.rating = 4;
	gnu.ratingCount = 3;
	gnu.screenshots = {{"abc", 100, 80}};
	hds["hello"] = gnu;
	HdsPackage paint;
	paint.name = "powerpaint";
	paint.title = "PowerPaint";
	paint.summary = "Paint program";
	paint.screenshots = {{"def", 100, 80}};
	hds["powerpaint"] = paint;

	PackageRecord gnuRecord;
	gnuRecord.name = "hello";
	gnuRecord.version = "2.12.2-1";
	gnuRecord.repository = "HaikuPorts";
	gnuRecord.urls = {"https://www.gnu.org/software/hello/"};
	PackageRecord paintRecord;
	paintRecord.name = "powerpaint";
	paintRecord.version = "0.1.0-1";
	paintRecord.repository = "HaikuPorts";
	paintRecord.urls = {"https://github.com/idumych/PowerPaint"};
	PackageRecord powerup;			// installed from its release, in no repository
	powerup.name = "powerup";
	powerup.version = "0.3.0-1";
	powerup.summary = "Installs and updates apps from their releases";
	powerup.urls = {"https://github.com/idumych/powerup"};

	auto forgeApp = [](const char* name, const char* address, const char* installed) {
		Entry e;
		e.kind = Entry::ForgeApp;
		e.name = e.title = name;
		e.source = "Forgejo";
		e.address = address;
		e.available = "1.0.1-1";
		e.installed = installed;
		e.summary = "owner/project on Forgejo";
		return e;
	};
	auto find = [](const std::vector<Entry>& c, const char* name, Entry::Kind kind) {
		const Entry* found = nullptr;
		for (const Entry& e : c)
			if (e.name == name && e.kind == kind)
				found = &e;
		return found;
	};

	// another project named hello, installed from the forge (the package has no URLs)
	PackageRecord forgeHello;
	forgeHello.name = "hello";
	forgeHello.version = "1.0.0-1";
	std::vector<Entry> c = MergeCatalog({gnuRecord}, {forgeHello}, hds);
	MergeForgeApps(c, {forgeApp("hello", "http://192.168.1.10:8765/test/hello", "1.0.0-1")});
	const Entry* repo = find(c, "hello", Entry::RepositoryPackage);
	const Entry* app = find(c, "hello", Entry::ForgeApp);
	CHECK(c.size() == 2 && repo != nullptr && app != nullptr);
	CHECK(app->installed == "1.0.0-1" && repo->installed.empty());
	CHECK(!app->hdsKnown && app->screenshots.empty() && app->rating < 0
		&& app->summary == "owner/project on Forgejo" && app->description.empty());
	CHECK(repo->title == "GNU Hello" && repo->hdsKnown);

	// GNU Hello installed from HaikuPorts: its URLs are the repository package's
	PackageRecord gnuInstalled = gnuRecord;
	gnuInstalled.repository = "";
	c = MergeCatalog({gnuRecord}, {gnuInstalled}, hds);
	MergeForgeApps(c, {forgeApp("hello", "http://192.168.1.10:8765/test/hello", "2.12.2-1")});
	repo = find(c, "hello", Entry::RepositoryPackage);
	app = find(c, "hello", Entry::ForgeApp);
	CHECK(repo != nullptr && app != nullptr);
	CHECK(repo->installed == "2.12.2-1" && app->installed.empty());

	// the same project in a repository: one entry, the forge app's, with HDS's data
	c = MergeCatalog({paintRecord}, {}, hds);
	MergeForgeApps(c, {forgeApp("powerpaint", "https://github.com/idumych/powerpaint", "")});
	CHECK(c.size() == 1 && c[0].kind == Entry::ForgeApp && c[0].hdsKnown
		&& c[0].title == "PowerPaint" && c[0].screenshots.size() == 1
		&& c[0].summary == "Paint program");

	// installed, in no repository: the forge app takes it over with the package's words
	c = MergeCatalog({}, {powerup}, hds);
	MergeForgeApps(c, {forgeApp("powerup", "https://github.com/idumych/powerup", "0.3.0-1")});
	CHECK(c.size() == 1 && c[0].kind == Entry::ForgeApp && c[0].installed == "0.3.0-1"
		&& c[0].summary == "Installs and updates apps from their releases");
}


static void
TestAuthor()
{
	CHECK(CopyrightHolder("2015 Markus Himmel") == "Markus Himmel");
	CHECK(CopyrightHolder("Copyright (C) 2016-2021, HaikuArchives Team ") == "HaikuArchives Team");
	CHECK(CopyrightHolder("\xc2\xa9 2001 - 2003 Be Inc.") == "Be Inc.");
	CHECK(CopyrightHolder("2026 the Testomatic authors") == "the Testomatic authors");
	CHECK(CopyrightHolder("3D Realms") == "3D Realms");
	CHECK(CopyrightHolder("1999-2002") == "");

	PackageRecord r;
	r.name = "2048";
	r.version = "1.1.1-1";
	r.copyrights = {"2015 Markus Himmel", "2016-2021 HaikuArchives Team"};
	HdsPackage p;
	p.name = "2048";
	p.version = "1.1.1-1";
	p.date = 1700000000;
	std::vector<Entry> c = MergeCatalog({r}, {}, {{"2048", p}});
	CHECK(c.size() == 1 && c[0].author == "Markus Himmel" && c[0].date == 1700000000);
	// HDS's newest version isn't the repository's: no date
	p.version = "1.2-1";
	c = MergeCatalog({r}, {}, {{"2048", p}});
	CHECK(c[0].date == 0);
}


static void
TestDpkg()
{
	// captured from dpkg-query on VitruvianOS 0.7.0, plus a package being removed
	std::vector<PackageRecord> r = ReadDpkgPackages(
		"installed\tvos\t0.7.0+git250.5902691-1\tThe Vitruvian Project\t\tVOS built using CMake\n"
		"installed\tfolio\t0.1.5-1\tidumych <19998719+idumych@users.noreply.github.com>"
		"\thttps://github.com/idumych/folio\tNotebooks\n"
		"config-files\told\t1.0-1\tx\t\ty\n"
		"installed\tshort\t1.0\n");
	CHECK(r.size() == 3 && r[0].name == "vos" && r[0].urls.empty()
		&& r[0].copyrights == std::vector<std::string>({"The Vitruvian Project"}));
	CHECK(r[1].name == "folio" && r[1].version == "0.1.5-1" && r[1].summary == "Notebooks"
		&& r[1].copyrights[0] == "idumych" && r[1].urls[0] == "https://github.com/idumych/folio");
	CHECK(r[2].name == "short" && r[2].summary.empty() && r[2].copyrights.empty());

	std::string app, link;
	FindDpkgApp("/.\n/system\n/system/apps\n/system/apps/Folio\n/system/data/deskbar/menu\n"
		"/system/data/deskbar/menu/Applications\n/system/data/deskbar/menu/Applications/Folio\n"
		"/usr/bin/folio\n", app, link);
	CHECK(app == "/system/apps/Folio" && link == "/system/data/deskbar/menu/Applications/Folio");
	FindDpkgApp("/usr/lib/libx.so\n/system/apps/Thing/data\n", app, link);
	CHECK(app.empty() && link.empty());
}


static void
TestApt()
{
	std::vector<PackageRecord> r = ReadAptPackages(
		"Package: artpaint\nVersion: 0.0+git20260920-1+vos2+deb13\nSection: graphics\n"
		"Maintainer: The Vitruvian Project <dev@v-os.dev>\nSize: 812345\n"
		"Homepage: https://github.com/HaikuArchives/ArtPaint\n"
		"Description: Paint program\n Draws pictures.\n .\n With layers.\n\n"
		"Package: artpaint-dbgsym\nVersion: 1\nSection: debug\nDescription: symbols\n\n"
		"\n"
		"Package: libsdl3-0\nVersion: 3.2\nSection: libs\n\n"
		"Package: noversion\n\n"
		// handed to the root helper: only Debian's names, never an option or other text
		"Package: -oDPkg::Pre-Invoke::=x\nVersion: 1\n\nPackage: Foo\nVersion: 1\n",
		"VitruvianOS (stable-nightly)");
	CHECK(r.size() == 3);
	CHECK(r[0].name == "artpaint" && r[0].version == "0.0+git20260920-1+vos2+deb13"
		&& r[0].summary == "Paint program" && r[0].description == "Draws pictures.\n\nWith layers."
		&& r[0].size == 812345 && r[0].urls[0] == "https://github.com/HaikuArchives/ArtPaint"
		&& r[0].copyrights[0] == "The Vitruvian Project" && r[0].providesApp == -1
		&& r[0].repository == "VitruvianOS (stable-nightly)");
	CHECK(r[1].providesApp == 0 && r[2].providesApp == 0);

	std::string origin, suite;
	ReadAptRelease("-----BEGIN PGP SIGNED MESSAGE-----\nHash: SHA512\n\nOrigin: Vitruvian OS\n"
		"Label: vitruvian\nSuite: stable-nightly\nMD5Sum:\n abc 12 main/x\n", origin, suite);
	CHECK(origin == "Vitruvian OS" && suite == "stable-nightly");
	ReadAptRelease("Origin: Debian\nSuite: stable\n", origin, suite);
	CHECK(origin == "Debian" && suite == "stable");

	std::map<std::string, HdsPackage> packages;
	std::vector<HdsCategory> categories;
	std::map<std::string, std::string> icons;
	std::string error;
	CHECK(ReadStoreCatalog(R"({"entries": [
		{"kind": "app", "name": "3D Chess", "category": "Game", "packages": ["3dchess"],
			"origin": "debian"},
		{"kind": "app", "name": "ArtPaint", "summary": "Paint", "category": "Graphics",
			"icon": "https://store.v-os.dev/a.png", "packages": ["artpaint"], "origin": "native"},
		{"kind": "component", "name": "EFL", "packages": ["libelementary1"]},
		{"kind": "app", "name": "BeMines", "category": "Game", "packages": ["bemines"],
			"origin": "native"}]})", packages, categories, icons, error));
	CHECK(packages.size() == 2 && packages["artpaint"].title == "ArtPaint"
		&& packages["artpaint"].summary == "Paint" && packages["artpaint"].desktop
		&& packages["artpaint"].categories == std::vector<std::string>({"graphics"}));
	CHECK(categories.size() == 2 && categories[0].code == "graphics"
		&& categories[0].name == "Graphics" && categories[1].code == "game");
	CHECK(icons.size() == 1 && icons["artpaint"] == "https://store.v-os.dev/a.png");
	CHECK(!ReadStoreCatalog("[", packages, categories, icons, error) && !error.empty());
}

static void
TestMatches()
{
	Entry e;
	e.name = "medo";
	e.title = "Medo";
	e.summary = "A media editor";
	e.description = "Edits UHD video with OpenGL effects.";
	e.categories = {"audio", "video"};
	e.desktop = true;
	e.prominence = 100;

	CHECK(Matches(e, Show::Featured, "", ""));
	CHECK(Matches(e, Show::Apps, "", ""));
	CHECK(Matches(e, Show::AllPackages, "", ""));
	CHECK(!Matches(e, Show::Installed, "", ""));
	CHECK(!Matches(e, Show::Updates, "", ""));
	e.installed = "1.0-1";
	e.available = "1.0-2";
	CHECK(Matches(e, Show::Installed, "", ""));
	CHECK(Matches(e, Show::Updates, "", ""));
	e.prominence = 1000;
	CHECK(!Matches(e, Show::Featured, "", ""));
	e.desktop = false;
	CHECK(!Matches(e, Show::Apps, "", ""));
	CHECK(Matches(e, Show::AllPackages, "", ""));
	e.kind = Entry::ForgeApp;
	CHECK(Matches(e, Show::Apps, "", ""));
	CHECK(!Matches(e, Show::PowerApps, "", ""));
	e.address = "https://github.com/idumych/PowerMix";
	CHECK(Matches(e, Show::PowerApps, "", ""));
	e.address.clear();
	e.urls = {"https://github.com/idumych/powermix"};	// a repository package's homepage
	CHECK(Matches(e, Show::PowerApps, "", ""));
	e.urls.clear();

	CHECK(Matches(e, Show::AllPackages, "video", ""));
	CHECK(!Matches(e, Show::AllPackages, "games", ""));

	CHECK(Matches(e, Show::AllPackages, "", "MEDIA  medo"));
	CHECK(Matches(e, Show::AllPackages, "", "editor"));
	CHECK(!Matches(e, Show::AllPackages, "", "media gimp"));
	CHECK(Matches(e, Show::AllPackages, "", "opengl"));		// in the description
	CHECK(Matches(e, Show::AllPackages, "", "uhd"));
	CHECK(!Matches(e, Show::AllPackages, "", "gl"));		// too short for the description
	CHECK(Matches(e, Show::AllPackages, "", "ed"));			// short, but in the name
	CHECK(!Matches(e, Show::AllPackages, "games", "medo"));

	// the search's order: names and titles first ("power" found Power apps last,
	// after findutils, jam and perl, which are "powerful")
	Entry power, powerful, exact;
	power.name = "powerpaint";
	power.title = "PowerPaint";
	powerful.name = "findutils";
	powerful.title = "findutils";
	powerful.description = "A powerful search tool";
	exact.name = exact.title = "power";
	CHECK(SearchRank(exact, "Power") == 0);
	CHECK(SearchRank(power, "power") == 1);
	CHECK(SearchRank(power, " paint ") == 2);
	CHECK(SearchRank(power, "paint power") == 3);
	CHECK(SearchRank(powerful, "power") == 4);
	CHECK(SearchRank(powerful, "") == 0);
}


static std::string
ReadFixture(const char* name)
{
	std::string path = std::string("tests/fixture/") + name, text;
	FILE* file = fopen(path.c_str(), "rb");
	if (file == nullptr)
		return text;
	char buffer[4096];
	size_t n;
	while ((n = fread(buffer, 1, sizeof(buffer), file)) > 0)
		text.append(buffer, n);
	fclose(file);
	return text;
}


static void
TestSpritz()
{
	CHECK(SafeSpritzId("io.github.idumych.power-theme_2"));
	CHECK(!SafeSpritzId("") && !SafeSpritzId(".hidden") && !SafeSpritzId("a..b"));
	CHECK(!SafeSpritzId("a/b") && !SafeSpritzId("..%2Fetc") && !SafeSpritzId(std::string(129, 'a')));
	CHECK(SafeWebUrl("https://example.org/a.png") && SafeWebUrl("http://example.org/"));
	CHECK(!SafeWebUrl("file:///etc/passwd") && !SafeWebUrl("https://") && !SafeWebUrl("ftp://x/y"));
	CHECK(!SafeWebUrl("https://a/b c") && !SafeWebUrl("https://a/\"x") && !SafeWebUrl("https://a/\nb"));

	// the repository page: app ids and their package files
	std::map<std::string, std::string> packages;
	CHECK(ReadSpritzListing(ReadFixture("spritz-repo.html"), packages));
	CHECK(packages.size() == 4);
	CHECK(packages["io.github.clasqm.backslash-n"] == "backslash_n");
	CHECK(packages["io.github.idumych.folio"] == "folio");
	CHECK(packages["com.ablyssx74.rakarrack-haiku"] == "rakarrack_0.6.1");
	CHECK(packages["org.example.later"] == "later");
	CHECK(packages.count("org.example.nofile") == 0);	// not the next app's file
	CHECK(packages.count("org.example.notapackage") == 0);
	packages.clear();
	CHECK(!ReadSpritzListing("<html>nothing</html>", packages));

	// a cichéto
	SpritzApp folio;
	std::string error;
	CHECK(ReadSpritzCicheto(ReadFixture("spritz-cicheto.json"), folio, error));
	CHECK(folio.id == "io.github.idumych.folio" && folio.name == "Folio");
	CHECK(folio.author == "idumych");
	CHECK(folio.summary.find("OneNote-style") == 0);
	CHECK(folio.description.find("\n\n") != std::string::npos);
	CHECK(folio.homepage == "https://github.com/idumych/folio");
	CHECK(folio.project == "https://github.com/idumych/folio");
	CHECK(folio.icon == "https://raw.githubusercontent.com/idumych/folio/main/packaging/appimage/icon.png");
	CHECK(folio.categories.size() == 1 && folio.categories[0] == "productivity");
	CHECK(folio.screenshots.size() == 4);
	SpritzApp bad;
	CHECK(!ReadSpritzCicheto("{\"id\": \"../x\", \"name\": \"X\"}", bad, error));
	CHECK(!ReadSpritzCicheto("{\"id\": \"a.b\"}", bad, error));
	CHECK(!ReadSpritzCicheto("[1]", bad, error));
	CHECK(ReadSpritzCicheto(R"({"id": "a.b", "name": "B", "icon": "file:///etc/passwd",
		"homepage": "javascript:x", "categories": ["games", "System and Utilities"],
		"screenshots": ["https://x/1.png", "data:image/png;base64,AA"],
		"channels": {"stable": {"source": "github-latest", "repo": "../../x"}}})", bad, error));
	CHECK(bad.icon.empty() && bad.homepage.empty() && bad.project.empty());
	CHECK(bad.categories.size() == 1 && bad.screenshots.size() == 1);
	CHECK(ReadSpritzCicheto("{\"id\": \"a.b\", \"name\": \"" + std::string(300, 'n') + "\"}",
		bad, error) && bad.name.size() == 100);

	CHECK(LooksLikeBitmapImage(std::string("\x89PNG\r\n\x1a\n\0\0", 10)));
	CHECK(LooksLikeBitmapImage("\xff\xd8\xff\xe0"));
	CHECK(!LooksLikeBitmapImage("<svg xmlns=") && !LooksLikeBitmapImage(""));

	// applying it: to Spritz Depot's packages, and to the same project elsewhere
	SpritzCatalog spritz;
	spritz.apps["folio"] = folio;
	SpritzApp vlc;
	vlc.id = "io.github.idumych.vlcreborn";
	vlc.name = "VLC Reborn";
	vlc.homepage = "https://github.com/idumych/vlc-reborn";
	vlc.screenshots = { "https://x/vlc.png" };
	spritz.apps["vlc"] = vlc;
	SpritzApp jack;
	jack.name = "JACK for Renku";
	jack.project = "https://github.com/rations/jack";
	spritz.apps["jack"] = jack;

	std::vector<PackageRecord> repository(4);
	repository[0].name = "folio";
	repository[0].version = "0.1.5-1";
	repository[0].summary = "notebooks";
	repository[0].description = "Folio is a native notebook app in the spirit of OneNote:\n\t"
		"notebooks, sections and pages";	// shorter, though not in bytes
	repository[0].description += std::string(folio.description.size(), '\t');
	repository[0].repository = "spritz-depot-x86_64";
	repository[1].name = "vlc";
	repository[1].version = "3.0.21-1";
	repository[1].description = "the HaikuPorts VLC";
	repository[1].repository = "HaikuPorts";
	repository[1].urls = { "https://www.videolan.org" };
	repository[2].name = "jack";
	repository[2].version = "1.9.23-9";
	repository[2].repository = "Renku";
	repository[2].urls = { "https://github.com/rations/jack/releases" };
	repository[3].name = "unrelated";
	repository[3].version = "1-1";
	repository[3].repository = "Renku";
	std::map<std::string, HdsPackage> hds;
	hds["vlc"].title = "VLC media player";
	hds["vlc"].screenshots = { { "hds-vlc", 640, 480 } };
	std::vector<Entry> catalog = MergeCatalog(repository, {}, hds);
	std::set<std::string> applied = ApplySpritz(catalog, spritz, repository);
	CHECK(applied.size() == 2 && applied.count("folio") && applied.count("jack"));
	for (const Entry& e : catalog) {
		if (e.name == "folio") {
			CHECK(e.title == "Folio" && e.summary == folio.summary);
			CHECK(e.description == folio.description);
			CHECK(e.categories == folio.categories);
			CHECK(e.screenshots.size() == 4 && e.screenshots[0].code == folio.screenshots[0]);
		} else if (e.name == "vlc") {
			// HaikuPorts' VLC is another project than VLC Reborn
			CHECK(e.title == "VLC media player" && e.screenshots[0].code == "hds-vlc");
		} else if (e.name == "jack") {
			CHECK(e.title == "JACK for Renku");	// HDS doesn't know it, same project
		} else
			CHECK(e.title == "unrelated");
	}

	// Spritz Depot's own vlc, newer than HaikuPorts': Spritz's data, not HDS's
	repository.push_back(repository[1]);
	repository.back().version = "3.0.23-6";
	repository.back().repository = "spritz-depot-x86_64";
	repository.back().repositoryIdentifier = "";
	catalog = MergeCatalog(repository, {}, hds);
	applied = ApplySpritz(catalog, spritz, repository);
	CHECK(applied.count("vlc") == 1);
	for (const Entry& e : catalog)
		if (e.name == "vlc")
			CHECK(e.title == "VLC Reborn" && e.screenshots.size() == 1
				&& e.screenshots[0].code == "https://x/vlc.png" && e.rating < 0);
	CHECK(ApplySpritz(catalog, SpritzCatalog(), repository).empty());

	// another repository's packages aren't Spritz's
	repository.pop_back();
	catalog = MergeCatalog(repository, {}, hds);
	applied = ApplySpritz(catalog, spritz, repository);
	CHECK(applied.count("vlc") == 0);
	for (const Entry& e : catalog)
		if (e.name == "vlc")
			CHECK(e.title == "VLC media player" && e.source == "HaikuPorts");
}


static void
TestSpritzLatest()
{
	// the channel, from the cichéto
	SpritzApp folio;
	std::string error;
	CHECK(ReadSpritzCicheto(ReadFixture("spritz-cicheto.json"), folio, error));
	CHECK(folio.latestSource == "github-latest" && folio.latestRepo == "idumych/folio");
	CHECK(folio.latestMatch == "folio-*-{arch}.hpkg" && !folio.latestPrerelease);
	Source source;
	CHECK(SpritzLatestSource(folio, source) && source.kind == Source::GitHub
		&& source.WebUrl() == "https://github.com/idumych/folio");
	CHECK(LatestReleasePageUrl(source) == "https://github.com/idumych/folio/releases/latest");
	CHECK(ReleaseFeedUrl(source) == "https://github.com/idumych/folio/releases.atom");
	CHECK(ReleaseByTagApiUrl(source, "v0.1.5")
		== "https://api.github.com/repos/idumych/folio/releases/tags/v0.1.5");
	CHECK(ReleaseByTagApiUrl(source, "v1/../x").empty());

	SpritzApp app;
	CHECK(ReadSpritzCicheto(R"({"id": "a.b", "name": "B", "channels": {"stable":
		{"source": "codeberg-latest", "repo": "o/n", "match": "n-*-{arch}.hpkg",
		"prerelease": true}}})", app, error));
	CHECK(app.latestPrerelease && SpritzLatestSource(app, source)
		&& source.kind == Source::Forgejo);
	CHECK(LatestReleasePageUrl(source) == "https://codeberg.org/o/n/releases/latest");
	CHECK(ReleaseFeedUrl(source) == "https://codeberg.org/o/n/releases.rss");
	CHECK(ReleaseByTagApiUrl(source, "v2+x")
		== "https://codeberg.org/api/v1/repos/o/n/releases/tags/v2%2Bx");
	// pinned: left alone
	CHECK(ReadSpritzCicheto(R"({"id": "a.b", "name": "B", "channels": {"stable":
		{"source": "pinned", "repo": "o/n", "artifacts": {"x86_64": {"url": "https://x/y",
		"sha256": "00"}}}}})", app, error));
	CHECK(app.latestRepo.empty() && !SpritzLatestSource(app, source));
	CHECK(ReadSpritzCicheto(R"({"id": "a.b", "name": "B", "channels": {"stable":
		{"source": "github-latest", "repo": "o/../n"}}})", app, error));
	CHECK(!SpritzLatestSource(app, source));

	// the tag, from the redirect and the feeds
	CHECK(TagFromReleaseUrl("https://github.com/o/n/releases/tag/v0.3.2") == "v0.3.2");
	CHECK(TagFromReleaseUrl("https://codeberg.org/o/n/releases/tag/v17.0.2?x=1") == "v17.0.2");
	CHECK(TagFromReleaseUrl("https://github.com/o/n/releases/tag/1.0%2Bfix") == "1.0+fix");
	CHECK(TagFromReleaseUrl("https://github.com/o/n/releases").empty());
	CHECK(TagFromReleaseUrl("https://github.com/o/n/releases/tag/a%2Fb").empty());
	CHECK(TagFromReleaseUrl("https://github.com/o/n/releases/tag/x%2").empty());
	CHECK(TagFromReleaseUrl("").empty());
	std::string atom = R"(<?xml version="1.0"?><feed><id>tag:github.com,2008:x</id>
  <entry>
    <id>tag:github.com,2008:Repository/1/v1.3.4</id>
    <link rel="alternate" type="text/html" href="https://github.com/o/n/releases/tag/v1.3.4"/>
    <content type="html">see &lt;a href=&quot;https://github.com/o/n/releases/tag/v1.3.3&quot;</content>
  </entry>
  <entry><link href="https://github.com/o/n/releases/tag/v1.3.3"/></entry></feed>)";
	CHECK(TagFromFeed(atom) == "v1.3.4");
	std::string rss = R"(<rss><channel><link>https://codeberg.org/o/n/releases</link>
    <item><title>v17.0.2</title>
      <link>https://codeberg.org/o/n/releases/tag/v17.0.2</link></item>
    <item><link>https://codeberg.org/o/n/releases/tag/v15.0.12</link></item></channel></rss>)";
	CHECK(TagFromFeed(rss) == "v17.0.2");
	CHECK(TagFromFeed("<feed></feed>").empty());
	CHECK(TagFromFeed("<feed><entry><title>x</title></entry>"
		"<entry><link href=\"https://g/o/n/releases/tag/v2\"/></entry></feed>").empty());

	// the version, compared with the repository's
	CHECK(TagVersion("v0.3.2") == "0.3.2" && TagVersion("1.2") == "1.2");
	CHECK(TagVersion("V2.0~beta1") == "2.0~beta1" && TagVersion("7") == "7");
	CHECK(TagVersion("1.0-beta").empty() && TagVersion("nightly").empty());
	CHECK(TagVersion("v").empty() && TagVersion("1..2").empty() && TagVersion("1.").empty());
	CHECK(TagVersion("release-1.0").empty() && TagVersion("1.0~").empty());
	CHECK(NewerThanRepository("0.3.2", "0.3.1-1"));
	CHECK(NewerThanRepository("0.10", "0.9-3"));
	CHECK(!NewerThanRepository("0.3.1", "0.3.1-1"));
	CHECK(!NewerThanRepository("0.3.0", "0.3.1-1"));
	CHECK(!NewerThanRepository("1.3.0", "1.3.0~20261014-6"));
	CHECK(!NewerThanRepository("0.3.1~beta2", "0.3.1-1"));
	CHECK(NewerThanRepository("0.3.2~beta1", "0.3.1-1"));
	CHECK(!NewerThanRepository("", "0.3.1-1") && !NewerThanRepository("1.0", ""));

	// the asset pattern
	CHECK(MatchPattern("folio-*-{arch}.hpkg", "x86_64") == "folio-*-x86_64.hpkg");
	CHECK(MatchPattern("{arch}/{arch}", "arm64") == "arm64/arm64");
	CHECK(MatchesPattern("folio-0.1.6-1-x86_64.hpkg", "folio-*-x86_64.hpkg"));
	CHECK(!MatchesPattern("folio-0.1.6-1-arm64.hpkg", "folio-*-x86_64.hpkg"));
	CHECK(!MatchesPattern("folio_devel-0.1.6-1-x86_64.hpkg", "folio-*-x86_64.hpkg"));
	CHECK(MatchesPattern("a-b-c", "*") && MatchesPattern("", "*") && !MatchesPattern("a", ""));
	CHECK(MatchesPattern("abcbc", "a*bc") && !MatchesPattern("abcb", "a*bc"));

	// the catalog: Spritz Depot's packages only, and only when clearly newer
	std::vector<Entry> catalog(4);
	catalog[0].name = "powermix";
	catalog[0].source = "Spritz Depot";
	catalog[0].available = "0.3.1-1";
	catalog[0].installed = "0.3.1-1";
	catalog[1].name = "folio";
	catalog[1].source = "Spritz Depot";
	catalog[1].available = "0.1.5-1";
	catalog[2].name = "vlc";
	catalog[2].source = "HaikuPorts";
	catalog[2].available = "3.0.20-1";
	catalog[3].name = "powermix";
	catalog[3].kind = Entry::ForgeApp;
	catalog[3].source = "Spritz Depot";
	catalog[3].available = "0.3.1-1";
	CHECK(!catalog[0].UpdateAvailable());
	std::map<std::string, std::string> versions = ApplySpritzLatest(catalog,
		{ { "powermix", "0.3.2" }, { "folio", "0.1.5" }, { "vlc", "9.0" } });
	CHECK(versions.size() == 1 && versions["powermix"] == "0.3.1-1");
	CHECK(catalog[0].available == "0.3.2" && catalog[0].UpdateAvailable());
	CHECK(catalog[1].available == "0.1.5-1" && catalog[2].available == "3.0.20-1");
	CHECK(catalog[3].available == "0.3.1-1");
	// installed from the release: not an update any more
	catalog[0].installed = "0.3.2-1";
	CHECK(!catalog[0].UpdateAvailable());
}


int
main()
{
	TestJson();
	TestParseSource();
	TestAssets();
	TestRelease();
	TestNeededPackages();
	TestRun();
	TestPkgmanPlan();
	TestPlanConfirmation();
	TestAptPlan();
	TestSearch();
	TestDefaults();
	TestArchive();
	TestHds();
	TestVersions();
	TestLooksLikeApp();
	TestCatalog();
	TestForgeSameName();
	TestAuthor();
	TestDpkg();
	TestApt();
	TestMatches();
	TestSpritz();
	TestSpritzLatest();
	printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
	return failures != 0;
}
