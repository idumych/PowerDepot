#pragma once

#include <string>
#include <vector>

// Runs argv[0] from PATH without a shell, so arguments need no quoting.
// Collects stdout and stderr in output. Returns the exit status, or -1 if it
// couldn't start.
int Run(const std::vector<std::string>& argv, std::string& output);

// For curl run with -w "\n%{http_code}": takes the HTTP status off the end of
// output and returns it, or 0 when there is none.
int TakeHttpCode(std::string& output);

// Why pkgman failed, from its output: the first problem it names, as in
// "nothing provides haiku>=… needed by app-1.0-1", or else its last line.
std::string PkgmanReason(const std::string& output);
