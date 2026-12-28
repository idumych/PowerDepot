#include "Json.h"

#include <cctype>
#include <cstdlib>
#include <cstring>


const Json&
Json::operator[](const std::string& key) const
{
	static const Json kNull;
	auto it = members.find(key);
	return it == members.end() ? kNull : it->second;
}


namespace {

struct Parser {
	const std::string& s;
	size_t i = 0;
	int depth = 0;

	void Space() { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++; }

	static void Utf8(std::string& out, unsigned c)
	{
		if (c < 0x80) out += char(c);
		else if (c < 0x800) { out += char(0xc0 | c >> 6); out += char(0x80 | (c & 0x3f)); }
		else if (c < 0x10000) { out += char(0xe0 | c >> 12); out += char(0x80 | (c >> 6 & 0x3f)); out += char(0x80 | (c & 0x3f)); }
		else { out += char(0xf0 | c >> 18); out += char(0x80 | (c >> 12 & 0x3f)); out += char(0x80 | (c >> 6 & 0x3f)); out += char(0x80 | (c & 0x3f)); }
	}

	bool Hex4(unsigned& c)
	{
		if (i + 4 > s.size()) return false;
		// exactly four hex digits: strtoul would take "+041" or "0x41"
		for (size_t k = i; k < i + 4; k++)
			if (!isxdigit((unsigned char)s[k])) return false;
		c = strtoul(s.substr(i, 4).c_str(), nullptr, 16);
		i += 4;
		return true;
	}

	bool Str(std::string& out)
	{
		if (s[i++] != '"') return false;
		while (i < s.size()) {
			char ch = s[i++];
			if (ch == '"') return true;
			if (ch != '\\') { out += ch; continue; }
			if (i >= s.size()) return false;
			switch (s[i++]) {
				case '"': out += '"'; break;
				case '\\': out += '\\'; break;
				case '/': out += '/'; break;
				case 'b': out += '\b'; break;
				case 'f': out += '\f'; break;
				case 'n': out += '\n'; break;
				case 'r': out += '\r'; break;
				case 't': out += '\t'; break;
				case 'u': {
					unsigned c;
					if (!Hex4(c)) return false;
					if (c >= 0xd800 && c < 0xdc00) {
						// a pair only with a low half next; a lone half is U+FFFD
						unsigned lo;
						size_t at = i;
						if (s.compare(i, 2, "\\u") == 0 && (i += 2, Hex4(lo))
								&& lo >= 0xdc00 && lo < 0xe000)
							c = 0x10000 + ((c - 0xd800) << 10) + (lo - 0xdc00);
						else {
							i = at;
							c = 0xfffd;
						}
					} else if (c >= 0xdc00 && c < 0xe000)
						c = 0xfffd;
					Utf8(out, c);
					break;
				}
				default: return false;
			}
		}
		return false;
	}

	bool Value(Json& v)
	{
		if (++depth > 64) return false;
		Space();
		if (i >= s.size()) return false;
		char c = s[i];
		bool ok = true;
		if (c == '{') {
			v.type = Json::Object;
			i++; Space();
			if (i < s.size() && s[i] == '}') i++;
			else for (;;) {
				std::string key;
				Space();
				if (i >= s.size() || !Str(key)) { ok = false; break; }
				Space();
				if (i >= s.size() || s[i++] != ':') { ok = false; break; }
				Json& member = v.members[key];
				member = Json();	// a repeated key: the last one, not the two merged
				if (!Value(member)) { ok = false; break; }
				Space();
				if (i < s.size() && s[i] == ',') { i++; continue; }
				if (i < s.size() && s[i] == '}') { i++; break; }
				ok = false; break;
			}
		} else if (c == '[') {
			v.type = Json::Array;
			i++; Space();
			if (i < s.size() && s[i] == ']') i++;
			else for (;;) {
				v.items.emplace_back();
				if (!Value(v.items.back())) { ok = false; break; }
				Space();
				if (i < s.size() && s[i] == ',') { i++; continue; }
				if (i < s.size() && s[i] == ']') { i++; break; }
				ok = false; break;
			}
		} else if (c == '"') {
			v.type = Json::String;
			ok = Str(v.str);
		} else if (s.compare(i, 4, "true") == 0 || s.compare(i, 5, "false") == 0) {
			v.type = Json::Bool;
			v.str = s[i] == 't' ? "true" : "false";
			i += v.str.size();
		} else if (s.compare(i, 4, "null") == 0) {
			i += 4;
		} else {
			size_t start = i;
			while (i < s.size() && (isdigit((unsigned char)s[i]) || (s[i] && strchr("+-.eE", s[i])))) i++;
			v.type = Json::Number;
			v.str = s.substr(start, i - start);
			ok = i > start;
		}
		depth--;
		return ok;
	}
};

}	// namespace


bool
ParseJson(const std::string& text, Json& out)
{
	Parser p{text};
	out = Json();
	if (!p.Value(out))
		return false;
	p.Space();
	return p.i == text.size();
}
