#include "Run.h"

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>


int
Run(const std::vector<std::string>& argv, std::string& output)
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
	pid_t pid = fork();
	if (pid < 0) {
		close(fds[0]);
		close(fds[1]);
		return -1;
	}
	if (pid == 0) {
		dup2(fds[1], 1);
		dup2(fds[1], 2);
		close(fds[0]);
		close(fds[1]);
		execvp(args[0], args.data());
		_exit(127);
	}
	close(fds[1]);
	char buffer[4096];
	ssize_t n;
	while ((n = read(fds[0], buffer, sizeof(buffer))) != 0) {
		if (n < 0) {
			if (errno == EINTR) continue;
			break;
		}
		output.append(buffer, n);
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
TakeHttpCode(std::string& output)
{
	size_t nl = output.rfind('\n');
	std::string last = nl == std::string::npos ? output : output.substr(nl + 1);
	if (last.size() != 3 || last.find_first_not_of("0123456789") != std::string::npos)
		return 0;
	output.resize(nl == std::string::npos ? 0 : nl);
	return atoi(last.c_str());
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
	std::string text = output;
	while (!text.empty() && text.back() == '\n')
		text.pop_back();
	size_t nl = text.rfind('\n');
	return nl == std::string::npos ? text : text.substr(nl + 1);
}
