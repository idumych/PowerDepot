#pragma once

#include <string>
#include <vector>

// Runs argv[0] from PATH without a shell, so arguments need no quoting.
// Collects stdout and stderr in output. Returns the exit status, or -1 if it
// couldn't start.
int Run(const std::vector<std::string>& argv, std::string& output);
