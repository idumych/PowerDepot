// Host-side tests of the portable core: make test
#include "Json.h"
#include "Run.h"
#include "Source.h"

#include <cstdio>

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
}


int
main()
{
	TestJson();
	TestParseSource();
	TestAssets();
	TestRelease();
	TestRun();
	printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
	return failures != 0;
}
