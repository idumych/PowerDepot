// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// Host-side tests of ForgeMedia: make test
#include "ForgeMedia.h"

#include <cstdio>
#include <fstream>
#include <sstream>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)


static std::string
Fixture(const char* name)
{
	std::ifstream in(std::string("tests/fixture/") + name, std::ios::binary);
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}


static Source
Parsed(const char* address)
{
	Source source;
	std::string error;
	ParseSource(address, source, error);
	return source;
}


static void
TestUrls()
{
	Source github = Parsed("https://github.com/idumych/PowerMix");
	CHECK(ReadmeUrl(github) == "https://api.github.com/repos/idumych/PowerMix/readme");
	CHECK(RawBaseUrl(github) == "https://raw.githubusercontent.com/idumych/PowerMix/HEAD/");
	Source gitlab = Parsed("https://gitlab.com/group/sub/app");
	CHECK(ReadmeUrl(gitlab)
		== "https://gitlab.com/api/v4/projects/group%2Fsub%2Fapp/repository/files/README.md/raw?ref=HEAD");
	CHECK(RawBaseUrl(gitlab) == "https://gitlab.com/group/sub/app/-/raw/HEAD/");
	Source forgejo = Parsed("https://codeberg.org/owner/app");
	CHECK(ReadmeUrl(forgejo) == "https://codeberg.org/api/v1/repos/owner/app/raw/README.md");
	CHECK(RawBaseUrl(forgejo) == "https://codeberg.org/api/v1/repos/owner/app/raw/");
}


static void
TestPowerMixReadme()
{
	// a Power app's README as it is on GitHub
	std::vector<std::string> images = ReadmeImages(Fixture("readme-powermix.md"),
		Parsed("https://github.com/idumych/powermix"));
	const std::string base = "https://raw.githubusercontent.com/idumych/powermix/HEAD/";
	CHECK(images.size() == 6);
	if (images.size() == 6) {
		CHECK(images[0] == base + "docs/screenshots/haiku-mixer.png");
		CHECK(images[1] == base + "docs/screenshots/haiku-tracks.png");
		CHECK(images[2] == base + "docs/screenshots/linux-editor.png");
		CHECK(images[5] == base + "docs/screenshots/linux-mixer.png");
	}
	CHECK(ReadmeImages(Fixture("readme-powermix.md"),
		Parsed("https://github.com/idumych/powermix"), false, 2).size() == 2);
}


static void
TestMixedReadme()
{
	std::vector<std::string> images = ReadmeImages(Fixture("readme-mixed.md"),
		Parsed("https://github.com/someone/app"));
	const std::string base = "https://raw.githubusercontent.com/someone/app/HEAD/";
	CHECK(images.size() == 6);
	if (images.size() == 6) {
		CHECK(images[0] == base + "docs/screenshots/main%20window.png");
		CHECK(images[1] == "https://raw.githubusercontent.com/someone/app/main/docs/shot2.jpg");
		CHECK(images[2] == base + "docs/third.GIF");
		CHECK(images[3]
			== "https://github.com/user-attachments/assets/0d6f1c1e-1111-2222-3333-444455556666");
		CHECK(images[4] == base + "docs/ref-shot.png");
		CHECK(images[5] == "https://i.imgur.com/abc123.jpeg");
	}
	for (const std::string& image : images) {
		CHECK(image.find("badge") == std::string::npos);
		CHECK(image.find("example.png") == std::string::npos);
	}
	// a forge served over http may use http pictures
	images = ReadmeImages(Fixture("readme-mixed.md"), Parsed("http://localhost:8766/test/hello"),
		true, 20);
	bool plain = false;
	for (const std::string& image : images)
		plain = plain || image == "http://example.org/plain.png";
	CHECK(plain);
	CHECK(!images.empty() && images[0]
		== "http://localhost:8766/api/v1/repos/test/hello/raw/docs/screenshots/main%20window.png");

	CHECK(ReadmeImages("", Parsed("owner/repo")).empty());
	CHECK(ReadmeImages("![x](", Parsed("owner/repo")).empty());
	CHECK(ReadmeImages("![x](javascript:alert(1).png)", Parsed("owner/repo")).empty());
	CHECK(ReadmeImages("<img src=shot.png>", Parsed("owner/repo")).size() == 1);
}


static void
TestCacheNames()
{
	CHECK(ForgeCacheName("https://github.com/idumych/PowerVM") == "github.com_2Fidumych_2Fpowervm");
	CHECK(ForgeCacheName("https://www.github.com/idumych/PowerVM.git/") == "github.com_2Fidumych_2Fpowervm");
	CHECK(ForgeCacheName("http://localhost:8766/a/../b") == "localhost_3A8766_2Fa_2F.._2Fb");
	// '_' in a name and '/' between names: two projects, two files
	CHECK(ForgeCacheName("https://github.com/foo_bar/baz") == "github.com_2Ffoo__bar_2Fbaz");
	CHECK(ForgeCacheName("https://github.com/foo_bar/baz") != ForgeCacheName("https://github.com/foo/bar_baz"));
	CHECK(ForgeCacheName(".hidden/x")[0] != '.');
	std::vector<std::string> urls = { "https://a.example/1.png", "http://b.example/2.jpg" };
	CHECK(ReadUrlList(WriteUrlList(urls)) == urls);
	CHECK(ReadUrlList("file:///etc/passwd\nhttps://x/a b.png\n\nhttps://ok/1.png")
		== std::vector<std::string>{ "https://ok/1.png" });
}


int
main()
{
	TestUrls();
	TestPowerMixReadme();
	TestMixedReadme();
	TestCacheNames();
	if (failures == 0)
		printf("forge media tests passed\n");
	return failures == 0 ? 0 : 1;
}
