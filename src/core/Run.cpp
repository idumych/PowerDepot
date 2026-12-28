#include "Run.h"
#include "Text.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <functional>
#include <sstream>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>


static int
RunWith(const std::vector<std::string>& argv, std::string& output, const std::string* input,
	const std::function<void(const std::string&)>* onOutput = nullptr)
{
	output.clear();
	if (argv.empty())
		return -1;
	std::vector<char*> args;
	for (const std::string& a : argv)
		args.push_back(const_cast<char*>(a.c_str()));
	args.push_back(nullptr);

	// Close-on-exec: a program started from another thread at the same time
	// mustn't hold this pipe open, or reading it waits for that program too.
	int fds[2];
	if (pipe2(fds, O_CLOEXEC) != 0)
		return -1;
	int in[2] = { -1, -1 };
	if (input != nullptr && pipe2(in, O_CLOEXEC) != 0) {
		close(fds[0]);
		close(fds[1]);
		return -1;
	}
	pid_t pid = fork();
	if (pid < 0) {
		close(fds[0]);
		close(fds[1]);
		if (input != nullptr) {
			close(in[0]);
			close(in[1]);
		}
		return -1;
	}
	if (pid == 0) {
		// no terminal: started from a shell, the app shares it, and apt touching it
		// stopped the whole job (SIGTTOU); pkexec then asks in its window, not there
		setsid();
		dup2(fds[1], 1);
		dup2(fds[1], 2);
		close(fds[0]);
		close(fds[1]);
		if (input != nullptr) {
			dup2(in[0], 0);
			close(in[0]);
			close(in[1]);
		} else {
			int null = open("/dev/null", O_RDONLY);
			if (null >= 0) {
				dup2(null, 0);
				close(null);
			}
		}
		// kept across exec: if the app quits mid-install, apt or pkgman gets EPIPE
		// writing its output and carries on, rather than dying half-way through
		signal(SIGPIPE, SIG_IGN);
		execvp(args[0], args.data());
		_exit(127);
	}
	close(fds[1]);
	if (input != nullptr) {
		// short (an answer to a prompt): fits in the pipe, so writing it before
		// reading the output can't block
		close(in[0]);
		size_t done = 0;
		while (done < input->size()) {
			ssize_t n = write(in[1], input->data() + done, input->size() - done);
			if (n < 0 && errno == EINTR)
				continue;
			if (n <= 0)
				break;
			done += n;
		}
		close(in[1]);
	}
	char buffer[4096];
	ssize_t n;
	while ((n = read(fds[0], buffer, sizeof(buffer))) != 0) {
		if (n < 0) {
			if (errno == EINTR) continue;
			break;
		}
		output.append(buffer, n);
		if (onOutput != nullptr)
			(*onOutput)(std::string(buffer, n));
	}
	close(fds[0]);
	int status;
	while (waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			return -1;
	if (!WIFEXITED(status))
		return -1;
	return WEXITSTATUS(status) == 127 && output.empty() ? -1 : WEXITSTATUS(status);
}


int
Run(const std::vector<std::string>& argv, std::string& output)
{
	return RunWith(argv, output, nullptr);
}


int
Run(const std::vector<std::string>& argv, std::string& output, const std::string& input)
{
	return RunWith(argv, output, &input);
}


int
Run(const std::vector<std::string>& argv, std::string& output,
	const std::function<void(const std::string&)>& onOutput)
{
	return RunWith(argv, output, nullptr, &onOutput);
}


int
TakeHttpCode(std::string& output)
{
	size_t nl = output.rfind('\n');
	std::string last = nl == std::string::npos ? output : output.substr(nl + 1);
	if (last.size() != 3 || last.find_first_not_of("0123456789") != std::string::npos)
		return 0;
	output.resize(nl == std::string::npos ? 0 : nl);
	return atoi(last.c_str());
}


bool
PlanNeedsConfirmation(const std::string& verb, const std::vector<PkgmanChange>& changes,
	const std::vector<std::string>& chosen)
{
	if (verb == "uninstall")
		return true;
	size_t extras = 0;
	for (const PkgmanChange& change : changes) {
		if (change.kind == PkgmanChange::Uninstall)
			return true;
		bool extra = std::find(chosen.begin(), chosen.end(), change.package) == chosen.end();
		// a release's other package replacing an installed one: the user says yes
		// … or any other installed package upgraded (V\OS: vos, which ends the session)
		if (extra && change.kind == PkgmanChange::Upgrade)
			return true;
		extras += extra;
	}
	return extras > kQuietExtras;
}


static std::vector<std::string>
Lines(const std::string& text)
{
	std::vector<std::string> lines;
	size_t start = 0;
	while (start < text.size()) {
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		lines.push_back(text.substr(start, end - start));
		start = end + 1;
	}
	return lines;
}


static bool
ContainsWord(std::string line, const char* word)
{
	for (char& c : line)
		c = tolower((unsigned char)c);
	return line.find(word) != std::string::npos;
}


std::string
PkgmanReason(const std::string& output)
{
	// "problem 1: nothing provides …"
	size_t problem = output.find("problem ");
	if (problem != std::string::npos && (problem == 0 || output[problem - 1] == '\n')) {
		size_t colon = output.find(": ", problem);
		size_t end = output.find('\n', problem);
		if (colon != std::string::npos && colon < end)
			return output.substr(colon + 2, end == std::string::npos ? end : end - colon - 2);
	}
	std::vector<std::string> lines = Lines(output);
	// "*** Failed to download package …": stderr, which can come before the
	// buffered prompt on stdout, so it isn't always the last line
	for (const std::string& line : lines) {
		if (line.compare(0, 3, "***") == 0)
			return Trimmed(line.substr(line.find_first_not_of('*')));
	}
	for (const std::string& line : lines) {
		if (ContainsWord(line, "error") || ContainsWord(line, "failed"))
			return Trimmed(line);
	}
	for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
		std::string line = Trimmed(*it);
		if (!line.empty())
			return line;
	}
	return "";
}


// "xz_utils-5.8.3-1" -> "xz_utils", "5.8.3-1": a package name has no '-'
static void
SplitNameVersion(const std::string& text, std::string& name, std::string& version)
{
	size_t dash = text.find('-');
	name = text.substr(0, dash);
	version = dash == std::string::npos ? "" : text.substr(dash + 1);
}


bool
ReadPkgmanPlan(const std::string& output, std::vector<PkgmanChange>& changes)
{
	changes.clear();
	std::vector<std::string> lines = Lines(output);
	bool inPlan = false, found = false;
	std::string location;
	for (const std::string& raw : lines) {
		std::string line = Trimmed(raw);
		if (line == "Nothing to do.")
			found = true;
		if (line == "The following changes will be made:") {
			inPlan = found = true;
			continue;
		}
		if (!inPlan)
			continue;
		// "in system:", "in home:"
		if (line.compare(0, 3, "in ") == 0 && !line.empty() && line.back() == ':') {
			location = line.substr(3, line.size() - 4);
			continue;
		}
		PkgmanChange change;
		change.location = location;
		std::string rest;
		if (line.compare(0, 18, "uninstall package ") == 0) {
			change.kind = PkgmanChange::Uninstall;
			rest = line.substr(18);
		} else if (line.compare(0, 16, "install package ") == 0) {
			change.kind = PkgmanChange::Install;
			rest = line.substr(16);
		} else if (line.compare(0, 16, "upgrade package ") == 0) {
			change.kind = PkgmanChange::Upgrade;
			rest = line.substr(16);
		} else {
			// "Continue? [yes/no]", or whatever follows the plan
			inPlan = false;
			continue;
		}
		// "NAME-VERSION[ to NEWVERSION][ from WHERE]"
		size_t from = rest.find(" from ");
		if (from != std::string::npos) {
			change.from = rest.substr(from + 6);
			rest.resize(from);
		}
		size_t to = rest.find(" to ");
		if (to != std::string::npos) {
			change.newVersion = rest.substr(to + 4);
			rest.resize(to);
		}
		SplitNameVersion(rest, change.package, change.version);
		changes.push_back(change);
	}
	return found;
}


bool
ReadAptPlan(const std::string& output, std::vector<PkgmanChange>& changes)
{
	changes.clear();
	std::istringstream lines(output);
	std::string line;
	bool read = false;
	while (std::getline(lines, line)) {
		if (line.compare(0, 3, "E: ") == 0)
			return false;
		// apt reads its lists before planning; a plan without them is no plan
		if (line.compare(0, 22, "Reading package lists.") == 0)
			read = true;
		bool install = line.compare(0, 5, "Inst ") == 0;
		if (!install && line.compare(0, 5, "Remv ") != 0)
			continue;
		std::istringstream words(line.substr(5));
		PkgmanChange change;
		std::string word;
		words >> change.package;
		while (words >> word) {
			if (word.size() > 2 && word.front() == '[' && word.back() == ']'
					&& change.version.empty() && change.newVersion.empty())
				change.version = word.substr(1, word.size() - 2);
			else if (word.size() > 1 && word.front() == '(' && change.newVersion.empty()) {
				change.newVersion = word.substr(1);
				// the rest says where from: "local-deb", "Vitruvian:stable-nightly"
				if (words >> word)
					change.from = word == "local-deb" ? "local file" : word;
			}
		}
		if (change.package.empty())
			continue;
		if (!install)
			change.kind = PkgmanChange::Uninstall;
		else if (change.version.empty()) {
			change.kind = PkgmanChange::Install;
			change.version = change.newVersion;
			change.newVersion.clear();
		} else
			change.kind = PkgmanChange::Upgrade;
		change.location = "system";
		changes.push_back(change);
	}
	return read;
}


std::string
AptReason(const std::string& output)
{
	std::istringstream lines(output);
	std::string line, last, unmet;
	while (std::getline(lines, line)) {
		// " folio : Depends: vos (< 0.7~) but 0.7.0-1 is to be installed" says more
		// than the "E: Unable to correct problems" after it
		if (unmet.empty() && line.compare(0, 1, " ") == 0 && line.find(" : ") != std::string::npos)
			unmet = line.substr(line.find_first_not_of(' '));
		if (line.compare(0, 3, "E: ") == 0)
			return unmet.empty() ? line.substr(3) : unmet;
		// pkexec: "This incident has been reported." follows when the password was refused
		if (line.compare(0, 41, "Error executing command as another user: ") == 0)
			return line;
		if (line.find_first_not_of(" \t\r") != std::string::npos)
			last = line;
	}
	return last;
}
