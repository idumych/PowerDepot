#pragma once

#include <string>
#include <vector>

// Runs argv[0] from PATH without a shell, so arguments need no quoting.
// Collects stdout and stderr in output. Returns the exit status, or -1 if it
// couldn't start.
int Run(const std::vector<std::string>& argv, std::string& output);

// The same, with input written to the program's standard input (then closed).
int Run(const std::vector<std::string>& argv, std::string& output, const std::string& input);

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

// Reads the plan pkgman prints before "Continue? [yes/no]" (run without -y and
// answered "n"). True with changes filled ("Nothing to do.": none); false when
// the output has no plan (pkgman failed: see PkgmanReason()).
bool ReadPkgmanPlan(const std::string& output, std::vector<PkgmanChange>& changes);
