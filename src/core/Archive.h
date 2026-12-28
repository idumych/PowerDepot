// gzip and tar, for HaikuDepotServer's bulk downloads (.json.gz and the icon .tar.gz).
// Portable: no Haiku headers, so it's tested on the host (tests/test_core.cpp).
#pragma once

#include <functional>
#include <string>

// Inflates a gzip file (one or more members) into out. False with error set on a
// damaged or truncated file, or one that inflates to more than maxSize bytes.
bool Gunzip(const std::string& in, std::string& out, std::string& error,
	size_t maxSize = 256 << 20);

// Calls visit for every regular file in a ustar/GNU/pax tar archive, in order, with its
// path and contents; visit returns false to stop. Returns false on a damaged archive.
bool ForEachTarFile(const std::string& tar,
	const std::function<bool(const std::string& path, const char* data, size_t size)>& visit);
