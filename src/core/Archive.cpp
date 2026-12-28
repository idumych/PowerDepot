#include "Archive.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <zlib.h>


bool
Gunzip(const std::string& in, std::string& out, std::string& error, size_t maxSize)
{
	out.clear();
	if (in.empty()) {
		error = "The file is empty.";
		return false;
	}

	z_stream z = {};
	if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) {
		error = "Couldn't start inflating.";
		return false;
	}
	z.next_in = (Bytef*)in.data();
	z.avail_in = in.size();

	char buffer[65536];
	int status = Z_OK;
	for (;;) {
		z.next_out = (Bytef*)buffer;
		z.avail_out = sizeof(buffer);
		status = inflate(&z, Z_NO_FLUSH);
		out.append(buffer, sizeof(buffer) - z.avail_out);
		if (out.size() > maxSize) {
			// a small .gz can inflate to gigabytes
			inflateEnd(&z);
			out.clear();
			error = "The file is too large.";
			return false;
		}
		if (status == Z_STREAM_END) {
			if (z.avail_in == 0)
				break;
			// another gzip member follows
			inflateReset(&z);
			continue;
		}
		if (status != Z_OK || (z.avail_in == 0 && z.avail_out != 0)) {
			// Z_OK with nothing left to read and room to write: truncated
			if (status == Z_OK)
				status = Z_BUF_ERROR;
			break;
		}
	}
	inflateEnd(&z);

	if (status != Z_STREAM_END) {
		error = status == Z_BUF_ERROR ? "The file is truncated." : "The file is damaged.";
		out.clear();
		return false;
	}
	return true;
}


static bool
Octal(const char* field, size_t length, size_t& value)
{
	value = 0;
	size_t i = 0;
	while (i < length && field[i] == ' ')
		i++;
	bool any = false;
	for (; i < length && field[i] >= '0' && field[i] <= '7'; i++) {
		value = value * 8 + (field[i] - '0');
		any = true;
	}
	for (; i < length; i++)
		if (field[i] != ' ' && field[i] != '\0')
			return false;
	return any;
}


static std::string
Field(const char* field, size_t length)
{
	return std::string(field, strnlen(field, length));
}


bool
ForEachTarFile(const std::string& tar,
	const std::function<bool(const std::string& path, const char* data, size_t size)>& visit)
{
	const size_t kBlock = 512;
	std::string longName;
	size_t pos = 0;
	while (pos + kBlock <= tar.size()) {
		const char* h = tar.data() + pos;
		bool zero = true;
		for (size_t i = 0; i < kBlock && zero; i++)
			zero = h[i] == 0;
		if (zero) {
			if (pos + 2 * kBlock <= tar.size()) {
				const char* next = h + kBlock;
				bool zero2 = true;
				for (size_t i = 0; i < kBlock && zero2; i++)
					zero2 = next[i] == 0;
				if (zero2)
					return true;
			}
			pos += kBlock;
			continue;
		}

		size_t checksum, size;
		if (!Octal(h + 148, 8, checksum) || !Octal(h + 124, 12, size))
			return false;
		size_t sum = 0;
		for (size_t i = 0; i < kBlock; i++)
			sum += i >= 148 && i < 156 ? ' ' : (unsigned char)h[i];
		if (sum != checksum)
			return false;

		pos += kBlock;
		if (size > tar.size() - pos)
			return false;
		const char* data = tar.data() + pos;
		pos += (size + kBlock - 1) / kBlock * kBlock;

		char type = h[156];
		if (type == 'L') {
			longName = Field(data, size);
			continue;
		}
		if (type == 'x') {
			// pax records, "LEN key=value\n": the next entry's path may be among them
			for (size_t at = 0; at < size;) {
				size_t length = strtoul(std::string(data + at, std::min<size_t>(size - at, 20)).c_str(),
					nullptr, 10);
				if (length == 0 || length > size - at)
					break;
				std::string record(data + at, length);
				size_t space = record.find(' ');
				if (space != std::string::npos && record.compare(space + 1, 5, "path=") == 0
					&& record.back() == '\n')
					longName = record.substr(space + 6, record.size() - space - 7);
				at += length;
			}
			continue;
		}
		std::string path;
		if (!longName.empty()) {
			path = longName;
			longName.clear();
		} else {
			path = Field(h, 100);
			// only POSIX ustar has a prefix; old GNU ("ustar  ") keeps other fields there
			std::string prefix = memcmp(h + 257, "ustar", 6) == 0 ? Field(h + 345, 155) : "";
			if (!prefix.empty())
				path = prefix + "/" + path;
		}
		if (type != '0' && type != '\0' && type != '7')
			continue;
		if (!visit(path, data, size))
			return true;
	}
	return pos == tar.size();
}
