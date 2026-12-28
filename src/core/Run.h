#pragma once

#include <functional>
#include <string>
#include <vector>

// Runs argv[0] from PATH without a shell, so arguments need no quoting.
// Collects stdout and stderr in output. Returns the exit status, or -1 if it
// couldn't start.
int Run(const std::vector<std::string>& argv, std::string& output);

// The same, with input written to the program's standard input (then closed).
int Run(const std::vector<std::string>& argv, std::string& output, const std::string& input);

// The same, calling onOutput with each piece of the output as it comes (for a log).
int Run(const std::vector<std::string>& argv, std::string& output,
	const std::function<void(const std::string&)>& onOutput);

// For curl run with -w "\n%{http_code}": takes the HTTP status off the end of
// output and returns it, or 0 when there is none.
int TakeHttpCode(std::string& output);

// Why pkgman failed, from its output: the first problem it names, as in
// "nothing provides haiku>=… needed by app-1.0-1"; else its first "*** …" line
// without the stars ("Failed to download package …"), else the first line that
// mentions an error or a failure, else its last line.
std::string PkgmanReason(const std::string& output);

// One change in pkgman's plan ("The following changes will be made:").
struct PkgmanChange {
	enum Kind { Install, Upgrade, Uninstall } kind = Install;
	std::string package;		// "xz_utils"
	std::string version;		// the version installed, or uninstalled
	std::string newVersion;		// Upgrade: the version it becomes
	std::string from;			// Install, Upgrade: "repository HaikuPorts", "local file"
	std::string location;		// "system", "home"
};

// Installing one app that brings up to this many other packages along (libraries,
// usually) goes ahead without asking, as in HaikuDepot.
const size_t kQuietExtras = 10;

// Whether a plan needs the user's yes: always to uninstall; to install or update,
// when it uninstalls anything, replaces an installed package the user didn't choose
// with a downloaded file, or brings more than kQuietExtras other packages along.
// chosen: the packages the user asked for.
bool PlanNeedsConfirmation(const std::string& verb, const std::vector<PkgmanChange>& changes,
	const std::vector<std::string>& chosen);

// Reads the plan pkgman prints before "Continue? [yes/no]" (run without -y and
// answered "n"). True with changes filled ("Nothing to do.": none); false when
// the output has no plan (pkgman failed: see PkgmanReason()).
bool ReadPkgmanPlan(const std::string& output, std::vector<PkgmanChange>& changes);

// Reads the plan "apt-get -s" prints on V\OS ("Inst name (1.0-1 …)", "Inst name
// [0.9-1] (1.0-1 …)" for an upgrade, "Remv name [1.0-1]") into the same changes
// pkgman's give. True with changes filled (none: nothing to do); false when apt
// printed an error ("E: …": see AptReason()) or no plan at all.
bool ReadAptPlan(const std::string& output, std::vector<PkgmanChange>& changes);

// Why apt-get (or pkexec in front of it) failed: the unmet dependency it names
// ("folio : Depends: …"), else its first "E: " line without the "E: " (or pkexec's "Error executing
// command as another user: …"), else its last line.
std::string AptReason(const std::string& output);
