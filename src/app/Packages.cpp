// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "Packages.h"
#include "Source.h"
#include "Text.h"

#include <AppFileInfo.h>
#include <Architecture.h>
#include <Bitmap.h>
#include <DataIO.h>
#include <Entry.h>
#include <File.h>
#include <FindDirectory.h>
#include <IconUtils.h>
#include <StringList.h>
#include <TranslationUtils.h>
#include <View.h>

#include <math.h>
#include <string.h>
#include <sys/stat.h>

// V\OS has no package kit: PackagesVos.cpp reads dpkg's instead
#ifndef APP_VOS
#include <package/PackageInfo.h>
#include <package/PackageInfoSet.h>
#include <package/PackageRoster.h>
#include <package/PackageResolvable.h>
#include <package/RepositoryCache.h>
#include <package/RepositoryConfig.h>
#include <package/RepositoryInfo.h>
#include <package/hpkg/NoErrorOutput.h>
#include <package/hpkg/PackageContentHandler.h>
#include <package/hpkg/PackageEntry.h>
#include <package/hpkg/PackageEntryAttribute.h>
#include <package/hpkg/PackageReader.h>

using namespace BPackageKit;


static PackageRecord
Record(const BPackageInfo& info)
{
	PackageRecord record;
	record.name = info.Name().String();
	record.version = info.Version().ToString().String();
	record.summary = info.Summary().String();
	record.description = info.Description().String();
	record.vendor = info.Vendor().String();
	// an "app:NAME" resolvable: the package has an app (HaikuPorts' recipes declare
	// one for each Deskbar entry)
	record.providesApp = 0;
	const BObjectList<BPackageResolvable, true>& provides = info.ProvidesList();
	for (int32 i = 0; i < provides.CountItems(); i++) {
		if (provides.ItemAt(i)->Name().StartsWith("app:")) {
			record.providesApp = 1;
			break;
		}
	}
	// to tell a forge app from another project with the same package name
	for (const BStringList* list : { &info.URLList(), &info.SourceURLList() })
		for (int32 i = 0; i < list->CountStrings(); i++)
			record.urls.push_back(list->StringAt(i).String());
	for (int32 i = 0; i < info.CopyrightList().CountStrings(); i++)
		record.copyrights.push_back(info.CopyrightList().StringAt(i).String());
	return record;
}


void
ReadInstalled(std::vector<PackageRecord>& records, std::map<std::string, Installed>& installed)
{
	records.clear();
	installed.clear();
	BPackageRoster roster;
	struct { BPackageInstallationLocation location; directory_which packages, root; }
		locations[] = {
			{ B_PACKAGE_INSTALLATION_LOCATION_SYSTEM, B_SYSTEM_PACKAGES_DIRECTORY,
				B_SYSTEM_DIRECTORY },
			{ B_PACKAGE_INSTALLATION_LOCATION_HOME, B_USER_PACKAGES_DIRECTORY,
				B_USER_CONFIG_DIRECTORY } };
	for (const auto& l : locations) {
		BPackageInfoSet packages;
		if (roster.GetActivePackages(l.location, packages) != B_OK)
			continue;
		BPath dir, root;
		find_directory(l.packages, &dir);
		find_directory(l.root, &root);
		BPackageInfoSet::Iterator it = packages.GetIterator();
		while (const BPackageInfo* info = it.Next()) {
			Installed& entry = installed[info->Name().String()];
			entry.name = info->Name().String();
			entry.version = info->Version().ToString().String();
			entry.file.SetTo(dir.Path(), info->FileName().String());
			entry.root = root;
			records.push_back(Record(*info));
		}
	}
}


static BPackageArchitecture
MachineArchitecture()
{
	BPackageArchitecture architecture = B_PACKAGE_ARCHITECTURE_ANY;
	BPackageInfo::GetArchitectureByName(get_primary_architecture(), architecture);
	return architecture;
}


std::string
HdsArchitecture()
{
	return get_primary_architecture();
}


struct CacheVisit {
	std::vector<PackageRecord>* records;
	std::string repository, identifier;
	std::string baseUrl;			// the configured one, "" when not http(s)
	BPackageArchitecture architecture;
	int priority;
};


static bool
VisitPackage(void* context, const BPackageInfo& info)
{
	CacheVisit* visit = static_cast<CacheVisit*>(context);
	if (info.Architecture() != B_PACKAGE_ARCHITECTURE_ANY
		&& info.Architecture() != visit->architecture)
		return true;
	PackageRecord record = Record(info);
	record.repository = visit->repository;
	record.repositoryIdentifier = visit->identifier;
	record.priority = visit->priority;
	// where pkgman downloads it from (a vendor change): a file name safe to save as
	if (!visit->baseUrl.empty() && SafeFileName(info.CanonicalFileName().String()))
		record.fileUrl = visit->baseUrl + "/packages/" + info.CanonicalFileName().String();
	visit->records->push_back(std::move(record));
	return true;
}


bool
ReadRepositories(std::vector<PackageRecord>& records, std::vector<Repository>& repositories,
	std::vector<std::string>& uncached, std::string& error)
{
	records.clear();
	repositories.clear();
	uncached.clear();
	BPackageRoster roster;
	BStringList names;
	if (roster.GetRepositoryNames(names) != B_OK) {
		error = "Could not list the repositories.";
		return false;
	}
	BPackageArchitecture architecture = MachineArchitecture();
	BPath userCaches, commonCaches;
	roster.GetUserRepositoryCachePath(&userCaches, false);
	roster.GetCommonRepositoryCachePath(&commonCaches, false);
	for (int32 i = 0; i < names.CountStrings(); i++) {
		const BString& name = names.StringAt(i);
		// a repository not refreshed yet has no cache: looked for first, since the
		// package kit says "Failed to open repository file" on stderr otherwise
		BEntry user(BPath(userCaches.Path(), name.String()).Path());
		BEntry common(BPath(commonCaches.Path(), name.String()).Path());
		BRepositoryCache cache;
		if ((!user.Exists() && !common.Exists())
			|| roster.GetRepositoryCache(name, &cache) != B_OK) {
			uncached.push_back(name.String());
			continue;
		}
		Repository repository;
		repository.name = cache.Info().Name().String();
		repository.identifier = cache.Info().Identifier().String();
		repositories.push_back(repository);
		// the configured priority, else the repository's own, as the solver does
		BRepositoryConfig config;
		int priority = cache.Info().Priority();
		if (roster.GetRepositoryConfig(name, &config) == B_OK
			&& config.Priority() != BRepositoryConfig::kUnsetPriority)
			priority = config.Priority();
		std::string baseUrl;
		if (roster.GetRepositoryConfig(name, &config) == B_OK)
			baseUrl = config.BaseURL().String();
		while (!baseUrl.empty() && baseUrl.back() == '/')
			baseUrl.pop_back();
		if (!SafeWebUrl(baseUrl))
			baseUrl.clear();
		CacheVisit visit = { &records, repository.name, repository.identifier, baseUrl,
			architecture, priority };
		cache.GetPackageInfos(VisitPackage, &visit);
	}
	return true;
}


// ── An installed package's app ──

static std::string
EntryPath(const BHPKG::BPackageEntry* entry)
{
	std::string path = entry->Name();
	for (const BHPKG::BPackageEntry* p = entry->Parent(); p != nullptr; p = p->Parent())
		path = std::string(p->Name()) + "/" + path;
	return path;
}


// Finds a package's app: the first file with an icon or an app signature (the
// icon may be in its resources only), preferring apps/; and its first Deskbar
// menu link, which HaikuDepot's Open button launches too.
class PackageScanner : public BHPKG::BPackageContentHandler {
public:
	std::string fPath;
	std::string fLink;		// e.g. data/deskbar/menu/Applications/PowerUp
	std::string fLinkTarget;	// what the link points to, often relative

	status_t HandleEntry(BHPKG::BPackageEntry* entry) override
	{
		if (fLink.empty() && entry->SymlinkPath() != nullptr) {
			std::string path = EntryPath(entry);
			if (path.compare(0, 18, "data/deskbar/menu/") == 0) {
				fLink = path;
				fLinkTarget = entry->SymlinkPath();
			}
		}
		return B_OK;
	}
	status_t HandleEntryDone(BHPKG::BPackageEntry*) override { return B_OK; }
	status_t HandlePackageAttribute(const BHPKG::BPackageInfoAttributeValue&) override
	{
		return B_OK;
	}
	void HandleErrorOccurred() override {}

	status_t HandleEntryAttribute(BHPKG::BPackageEntry* entry,
		BHPKG::BPackageEntryAttribute* attribute) override
	{
		if (!S_ISREG(entry->Mode()) || (strcmp(attribute->Name(), "BEOS:ICON") != 0
				&& strcmp(attribute->Name(), "BEOS:APP_SIG") != 0))
			return B_OK;
		std::string path = EntryPath(entry);
		bool app = path.compare(0, 5, "apps/") == 0;
		if (fPath.empty() || (app && fPath.compare(0, 5, "apps/") != 0))
			fPath = path;
		return B_OK;
	}
};


PackageApp
ReadPackageApp(const Installed& package, float size, float smallSize)
{
	std::lock_guard<std::mutex> reading(PackageReadLock());
	PackageApp app;
	BHPKG::BNoErrorOutput quiet;
	BHPKG::BPackageReader reader(&quiet);
	PackageScanner scanner;
	if (reader.Init(package.file.Path()) != B_OK || reader.ParseContent(&scanner) != B_OK)
		return app;

	if (!scanner.fLink.empty()) {
		app.name = scanner.fLink.substr(scanner.fLink.rfind('/') + 1);
		if (scanner.fLinkTarget[0] == '/')
			app.launch.SetTo(scanner.fLinkTarget.c_str());
		else {
			BPath link(package.root.Path(), scanner.fLink.c_str()), dir;
			link.GetParent(&dir);
			app.launch.SetTo(dir.Path(), scanner.fLinkTarget.c_str(), true);
		}
	}

	if (!scanner.fPath.empty()) {
		BPath path(package.root.Path(), scanner.fPath.c_str());
		ReadAppIcons(path.Path(), size, smallSize, app);
	}
	return app;
}

#endif	// APP_VOS


std::map<std::string, Installed>
InstalledPackages()
{
	std::vector<PackageRecord> records;
	std::map<std::string, Installed> installed;
	ReadInstalled(records, installed);
	return installed;
}


void
ReadAppIcons(const char* path, float size, float smallSize, PackageApp& app)
{
	BFile file(path, B_READ_ONLY);
	BAppFileInfo info(&file);
	auto read = [&](float edge) {
		BBitmap* icon = new BBitmap(BRect(0, 0, edge - 1, edge - 1), B_RGBA32);
		if (info.InitCheck() != B_OK || info.GetIcon(icon, (icon_size)edge) != B_OK) {
			delete icon;
			icon = nullptr;
		}
		return icon;
	};
	app.icon = read(size);
	app.smallIcon = read(smallSize);
}


std::mutex&
PackageReadLock()
{
	static std::mutex lock;
	return lock;
}


// ── HaikuDepotServer's icons ──

// bitmap scaled into a size x size B_RGBA32 bitmap
static BBitmap*
Scaled(BBitmap* bitmap, float size)
{
	if (bitmap == nullptr)
		return nullptr;
	if (bitmap->Bounds().Width() + 1 == size && bitmap->ColorSpace() == B_RGBA32)
		return bitmap;
	BBitmap* scaled = new BBitmap(BRect(0, 0, size - 1, size - 1), B_RGBA32, true);
	BView* view = new BView(scaled->Bounds(), "scale", 0, 0);
	scaled->AddChild(view);
	scaled->Lock();
	memset(scaled->Bits(), 0, scaled->BitsLength());
	view->SetDrawingMode(B_OP_ALPHA);
	view->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_COMPOSITE);
	view->DrawBitmap(bitmap, bitmap->Bounds(), scaled->Bounds(), B_FILTER_BITMAP_BILINEAR);
	view->Sync();
	scaled->Unlock();
	delete bitmap;
	return scaled;
}


BBitmap*
HdsIconBitmap(const HdsIcon& icon, float size)
{
	if (!icon.hvif.empty()) {
		BBitmap* bitmap = new BBitmap(BRect(0, 0, size - 1, size - 1), B_RGBA32);
		if (BIconUtils::GetVectorIcon((const uint8*)icon.hvif.data(), icon.hvif.size(),
				bitmap) == B_OK)
			return bitmap;
		delete bitmap;
	}
	// the png nearest the size, preferring a bigger one to scale down
	const std::string* png = nullptr;
	if (size <= 16 && !icon.png16.empty())
		png = &icon.png16;
	else if (size <= 32 && !icon.png32.empty())
		png = &icon.png32;
	else if (!icon.png64.empty())
		png = &icon.png64;
	else if (!icon.png32.empty())
		png = &icon.png32;
	else if (!icon.png16.empty())
		png = &icon.png16;
	if (png == nullptr)
		return nullptr;
	BMemoryIO io(png->data(), png->size());
	return Scaled(BTranslationUtils::GetBitmap(&io), size);
}
