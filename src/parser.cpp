#include "parser.h"

#include <cmath>
#include <filesystem>

// mu::str_replace() moves the rest of the file for each line, that takes a quarter of a second for 900 KB
static void _crlf_to_lf(mu::Str& str) {
	size_t size = 0;
	for (size_t i = 0; i < str.size(); i++) {
		if (str[i] == '\r' && i + 1 < str.size() && str[i + 1] == '\n') {
			continue;
		}
		str[size++] = str[i];
	}
	str.resize(size);
}

Parser parser_from_str(mu::StrView str, mu::memory::Allocator* allocator) {
	mu::Str str_clone(str, allocator);
	_crlf_to_lf(str_clone);
	return Parser { .str = str_clone };
}

Parser parser_from_file(mu::StrView file_path, mu::memory::Allocator* allocator) {
	const mu::Str path(file_path, mu::memory::tmp());
	std::error_code err;
	if (!std::filesystem::is_regular_file(path.c_str(), err)) {
		throw ParserError(mu::str_tmpf("no file '{}'", path).c_str());
	}

	auto str = mu::file_content_str(path.c_str(), mu::memory::tmp());
	_crlf_to_lf(str);
	return Parser {
		.str = str,
		.file_path = mu::Str(file_path, allocator),
	};
}

bool parser_peek(const Parser& self, char c) {
	if ((self.pos + 1) > self.str.size()) {
		return false;
	}

	if (self.str[self.pos] != c) {
		return false;
	}

	return true;
}

bool parser_peek(const Parser& self, mu::StrView s) {
	if ((self.pos + s.size()) > self.str.size()) {
		return false;
	}
	for (size_t i = 0; i < s.size(); i++) {
		if (self.str[i+self.pos] != s[i]) {
			return false;
		}
	}
	return true;
}

bool parser_accept(Parser& self, char c) {
	if (parser_peek(self, c)) {
		self.pos++;
		if (c == '\n') {
			self.curr_line++;
		}

		return true;
	}
	return false;
}

bool parser_accept(Parser& self, mu::StrView s) {
	if ((self.pos + s.size()) > self.str.size()) {
		return false;
	}

	size_t lines = 0;
	for (size_t i = 0; i < s.size(); i++) {
		if (self.str[i+self.pos] != s[i]) {
			return false;
		}
		if (self.str[i+self.pos] == '\n') {
			lines++;
		}
	}

	self.pos += s.size();
	self.curr_line += lines;
	return true;
}

double parser_accept_unit(Parser& self) {
	if (parser_accept(self, "ft"))   { return 0.3048;    }
	if (parser_accept(self, "kt"))   { return 0.514444;  }
	if (parser_accept(self, "km/h")) { return 0.277778;  }
	if (parser_accept(self, "km"))   { return 1000;      }
	if (parser_accept(self, "MACH")) { return 340.29;    }
	if (parser_accept(self, "kg"))   { return 1;         }
	if (parser_accept(self, "t"))    { return 1000;      }
	if (parser_accept(self, "lb"))   { return 0.45359237; }
	if (parser_accept(self, "HP"))   { return 745.69987; }
	if (parser_accept(self, "%"))    { return .01; }
	if (parser_accept(self, "SM"))   { return 1609.344; } // statute miles
	if (parser_accept(self, "rad"))  { return 57.29577951308232; }

	// accept those units to avoid crashing on them later
	if (parser_accept(self, "deg"))  { return 1;    }
	if (parser_accept(self, "sec"))  { return 1;    }
	if (parser_accept(self, "m^2"))  { return 1;    }
	if (parser_accept(self, "m/s"))  { return 1;    }
	if (parser_accept(self, "m"))    { return 1;    }

	return 1;
}

void parser_skip_after(Parser& self, char c) {
	size_t lines = 0;
	for (size_t i = self.pos; i < self.str.size(); i++) {
		if (self.str[i] == '\n') {
			lines++;
		}
		if (self.str[i] == c) {
			self.pos = i + 1;
			self.curr_line += lines;
			return;
		}
	}
	self.pos = self.str.size();
}

void parser_skip_after(Parser& self, mu::StrView s) {
	const size_t index = self.str.find(s, self.pos);
	if (index == mu::Str::npos) {
		parser_panic(self, "failed to find '{}'", s);
	}

	for (size_t i = self.pos; i < index+s.size(); i++) {
		if (self.str[i] == '\n') {
			self.curr_line++;
		}
	}
	self.pos = index + s.size();
}

float parser_token_float(Parser& self) {
	if (self.pos >= self.str.size()) {
		parser_panic(self, "can't find float at end of str");
	} else if (!(::isdigit(self.str[self.pos]) || self.str[self.pos] == '-')) {
		parser_panic(self, "can't find float, string doesn't start with digit or -");
	}

	char* pos = nullptr;
	const float d = strtod(&self.str[self.pos], &pos);
	if (&self.str[self.pos] == pos) {
		parser_panic(self, "failed to parse float");
	}
	if (!std::isfinite(d)) {
		parser_panic(self, "float is too big or not a number");
	}

	const size_t float_str_len = pos - (&self.str[self.pos]);
	self.pos += float_str_len;

	return d;
}

glm::vec3 parser_token_vec3(Parser& self) {
	glm::vec3 out;
	for (int i = 0; i < 3; i++) {
		while (parser_accept(self, ' ')) {}
		out[i] = parser_token_float(self);
		out[i] *= parser_accept_unit(self);
	}
	return out;
}

uint64_t parser_token_u64(Parser& self) {
	if (self.pos >= self.str.size()) {
		parser_panic(self, "can't find u64 at end of str");
	} else if (!(::isdigit(self.str[self.pos]) || self.str[self.pos] == '-')) {
		parser_panic(self, "can't find u64, string doesn't start with digit or -");
	}

	char* pos = nullptr;
	const uint64_t d = strtoull(&self.str[self.pos], &pos, 10);
	if (&self.str[self.pos] == pos) {
		parser_panic(self, "failed to parse u64");
	}

	const size_t int_str_len = pos - (&self.str[self.pos]);
	self.pos += int_str_len;

	return d;
}

uint8_t parser_token_u8(Parser& self) {
	const uint64_t b = parser_token_u64(self);
	if (b > UINT8_MAX) {
		parser_panic(self, "out of range number, {} > {}", b, UINT8_MAX);
	}
	return (uint8_t) b;
}

int64_t parser_token_i64(Parser& self) {
	if (self.pos >= self.str.size()) {
		parser_panic(self, "can't find i64 at end of str");
	} else if (!(::isdigit(self.str[self.pos]) || self.str[self.pos] == '-')) {
		parser_panic(self, "can't find i64, string doesn't start with digit or -");
	}

	char* pos = nullptr;
	const int64_t d = strtoll(&self.str[self.pos], &pos, 10);
	if (&self.str[self.pos] == pos) {
		parser_panic(self, "failed to parse i64");
	}

	const size_t int_str_len = pos - (&self.str[self.pos]);
	self.pos += int_str_len;

	return d;
}

mu::Str parser_token_str(Parser& self, mu::memory::Allocator* allocator) {
	return parser_token_str_with(self, [](char c){ return !::isspace(c); }, allocator);
}

mu::Str parser_token_any(Parser& self, std::initializer_list<mu::Str>&& args) {
	for (const auto& arg : args) {
		if (parser_accept(self, arg)) {
			return arg;
		}
	}
	parser_panic(self, "unexpected token");
}

bool parser_finished(Parser& self) {
	return self.pos >= self.str.size();
}

// a parser of what is before end, self goes on from there
static Parser _parser_split(Parser& self, size_t end, size_t lines) {
	Parser other {
		.str = self.str.substr(self.pos, end - self.pos), // only that, a file has many parts
		.file_path = self.file_path,
		.curr_line = self.curr_line,
	};
	self.pos = end;
	self.curr_line += lines;
	return other;
}

Parser parser_fork(Parser& self, size_t lines) {
	size_t i = self.pos;
	size_t lines_in_other = 0;
	while (i < self.str.size() && lines_in_other < lines) {
		if (self.str[i] == '\n') {
			lines_in_other++;
		}
		i++;
	}
	if (lines_in_other != lines) {
		parser_panic(self, "failed to fork parser, can't find {} lines in str", lines);
	}
	return _parser_split(self, i, lines);
}

Parser parser_fork_until(Parser& self, mu::StrView last_line) {
	const mu::StrView str = self.str;
	size_t lines = 0;
	for (size_t line = self.pos; line < str.size(); lines++) {
		const size_t line_end = std::min(str.find('\n', line), str.size());
		if (str.substr(line, line_end - line) == last_line) {
			auto other = _parser_split(self, line, lines);
			parser_skip_after(self, '\n');
			return other;
		}
		line = line_end + 1;
	}
	parser_panic(self, "failed to find the line '{}'", last_line);
}

void _str_unquote(mu::Str& s) {
	if (s.size() < 2) {
		return;
	}
	if (s[0] == s[s.size()-1] && s[0] == '\"') {
		s.pop_back();
		s.erase(s.begin());
	}
}
