// Minimal JSON reader: enough to read a forge's release response.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

struct Json {
	enum Type { Null, Bool, Number, String, Array, Object } type = Null;
	std::string str;		// String, and Number/Bool as written
	std::vector<Json> items;
	std::map<std::string, Json> members;

	// Missing keys and wrong types read as an empty Null value.
	const Json& operator[](const std::string& key) const;
};

// Returns false on malformed input.
bool ParseJson(const std::string& text, Json& out);
