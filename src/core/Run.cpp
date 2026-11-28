#include "Run.h"

#include <cerrno>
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

	int fds[2];
	if (pipe(fds) != 0)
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
