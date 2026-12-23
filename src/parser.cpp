#include "parser.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

// of a char, which may be negative
static bool _is_space(char c) { return isspace((unsigned char) c); }
static bool _is_digit(char c) { return isdigit((unsigned char) c); }

mu::Str file_read(mu::StrView file_path, mu::memory::Allocator* allocator) {
	const mu::Str path(file_path, mu::memory::tmp());
	std::error_code err;
	FILE* file = std::filesystem::is_regular_file(path.c_str(), err) ? fopen(path.c_str(), "rb") : nullptr;
	if (file == nullptr) {
		throw ParserError(mu::str_tmpf("can't open the file '{}'", path).c_str());
	}
	mu_defer(fclose(file));

	mu::Str content(allocator);
	char buffer[1 << 16];
	while (const size_t size = fread(buffer, 1, sizeof(buffer), file)) {
		content.append(buffer, size);
	}
	if (ferror(file)) {
		throw ParserError(mu::str_tmpf("can't read the file '{}'", path).c_str());
	}
	return content;
}

mu::Vec<mu::Str> dir_files(mu::StrView dir, mu::StrView prefix, mu::StrView suffix) {
	mu::Vec<mu::Str> out;
	std::error_code err;
	for (std::filesystem::directory_iterator it(std::filesystem::path(dir), err), end; !err && it != end; it.increment(err)) {
		std::error_code ignored; // a link to nowhere
		const auto name = it->path().filename().string();
		if (name.starts_with(prefix) && name.ends_with(suffix) && it->is_regular_file(ignored)) {
			out.push_back(mu::Str(it->path().string()));
		}
	}
	std::sort(out.begin(), out.end());
	return out;
}

mu::Vec<mu::Str> words_of_line(mu::StrView line) {
	mu::Vec<mu::Str> words;
	for (size_t i = 0; i < line.size();) {
		if (_is_space(line[i])) {
			i++;
		} else if (line[i] == '"') {
			const size_t end = std::min(line.find('"', i+1), line.size());
			words.push_back(mu::Str(line.substr(i+1, end - i - 1)));
			i = end + 1;
		} else {
			const size_t end = std::find_if(line.begin() + i, line.end(), _is_space) - line.begin();
			words.push_back(mu::Str(line.substr(i, end - i)));
			i = end;
		}
	}
	return words;
}

Parser parser_from_str(mu::StrView str, mu::memory::Allocator* allocator) {
	mu::Str str_clone(str, allocator);
	std::erase(str_clone, '\r');
	return Parser { .str = std::move(str_clone) };
}

Parser parser_from_file(mu::StrView file_path, mu::memory::Allocator* allocator) {
	auto str = file_read(file_path, mu::memory::tmp());
	std::erase(str, '\r');
	return Parser {
		.str = std::move(str),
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
	} else if (!_is_digit(self.str[self.pos]) && mu::StrView("-+.").find(self.str[self.pos]) == mu::StrView::npos) {
		parser_panic(self, "can't find float"); // strtod() would take spaces and words like "nan" too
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
	} else if (!(_is_digit(self.str[self.pos]) || self.str[self.pos] == '-')) {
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
	} else if (!(_is_digit(self.str[self.pos]) || self.str[self.pos] == '-')) {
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
	return parser_token_str_with(self, [](char c){ return !_is_space(c); }, allocator);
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
