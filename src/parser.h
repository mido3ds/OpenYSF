#pragma once

#include <mu/utils.h>

struct Parser {
	mu::Str str;
	mu::Str file_path;
	size_t pos; // index in string
	size_t curr_line; // 0 is first line
};

inline Parser parser_from_str(mu::StrView str, mu::memory::Allocator* allocator = mu::memory::default_allocator()) {
	mu::Str str_clone(str, allocator);
	mu::str_replace(str_clone, "\r\n", "\n");
	return Parser { .str = str_clone };
}

inline Parser parser_from_file(mu::StrView file_path, mu::memory::Allocator* allocator = mu::memory::default_allocator()) {
	auto str = mu::file_content_str(file_path.data(), mu::memory::tmp());
	mu::str_replace(str, "\r\n", "\n");
	return Parser {
		.str = str,
		.file_path = mu::Str(file_path, allocator),
	};
}

inline bool parser_peek(const Parser& self, char c) {
	if ((self.pos + 1) > self.str.size()) {
		return false;
	}

	if (self.str[self.pos] != c) {
		return false;
	}

	return true;
}

inline bool parser_peek(const Parser& self, mu::StrView s) {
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

inline bool parser_accept(Parser& self, char c) {
	if (parser_peek(self, c)) {
		self.pos++;
		if (c == '\n') {
			self.curr_line++;
		}

		return true;
	}
	return false;
}

inline bool parser_accept(Parser& self, mu::StrView s) {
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

// return multiplier that converts to standard unit (maybe 1 if no unit or standard unit)
// standard units: m, g, m/s, HP, degrees
inline double parser_accept_unit(Parser& self) {
	if (parser_accept(self, "ft"))   { return 0.3048;    }
	if (parser_accept(self, "kt"))   { return 0.514444;  }
	if (parser_accept(self, "km/h")) { return 0.277778;  }
	if (parser_accept(self, "MACH")) { return 340.29;    }
	if (parser_accept(self, "kg"))   { return 1000;      }
	if (parser_accept(self, "t"))    { return 1000*1000; }
	if (parser_accept(self, "%"))    { return .01; }

	// accept those units to avoid crashing on them later
	if (parser_accept(self, "deg"))  { return 1;    }
	if (parser_accept(self, "HP"))   { return 1;    }
	if (parser_accept(self, "m^2"))  { return 1;    }
	if (parser_accept(self, "m/s"))  { return 1;    }
	if (parser_accept(self, "m"))    { return 1;    }

	return 1;
}

template<typename ... Args>
inline void parser_panic(const Parser& self, mu::StrView err_msg, const Args& ... args) {
	mu::Str summary(self.str, mu::memory::tmp());
	if (summary.size() > 90) {
		summary.resize(90);
		summary += "....";
	}
	mu::str_replace(summary, "\n", "\\n");

	auto file_path = self.file_path.empty() ? "%memory%" : self.file_path;
	mu::panic("{}:{}: {}, parser.str='{}', parser.pos={}", file_path, self.curr_line+1, mu::str_tmpf(err_msg.data(), args...), summary, self.pos);
}

template<typename T>
inline void parser_expect(Parser& self, T s) {
	if (!parser_accept(self, s)) {
		parser_panic(self, "failed to find '{}'", s);
	}
}

inline void parser_skip_after(Parser& self, char c) {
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
}

inline void parser_skip_after(Parser& self, mu::StrView s) {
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

inline float parser_token_float(Parser& self) {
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

	const size_t float_str_len = pos - (&self.str[self.pos]);
	self.pos += float_str_len;

	return d;
}

inline uint64_t parser_token_u64(Parser& self) {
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

inline uint8_t parser_token_u8(Parser& self) {
	const uint64_t b = parser_token_u64(self);
	if (b > UINT8_MAX) {
		parser_panic(self, "out of range number, {} > {}", b, UINT8_MAX);
	}
	return (uint8_t) b;
}

inline int64_t parser_token_i64(Parser& self) {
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

template<typename Function>
inline mu::Str parser_token_str_with(Parser& self, Function predicate, mu::memory::Allocator* allocator = mu::memory::default_allocator()) {
	auto a = &self.str[self.pos];
	while (self.pos < self.str.size() && predicate(self.str[self.pos])) {
		self.pos++;
	}
	return mu::Str(a, &self.str[self.pos], allocator);
}

inline mu::Str parser_token_str(Parser& self, mu::memory::Allocator* allocator = mu::memory::default_allocator()) {
	return parser_token_str_with(self, [](char c){ return !::isspace(c); }, allocator);
}

inline mu::Str parser_token_any(Parser& self, std::initializer_list<mu::Str>&& args) {
	for (const auto& arg : args) {
		if (parser_accept(self, arg)) {
			return arg;
		}
	}
	parser_panic(self, "unexpected token");
	return "";
}

inline bool parser_finished(Parser& self) {
	return self.pos >= self.str.size();
}

inline Parser parser_fork(Parser& self, size_t lines) {
	auto other = self;

	size_t i = other.pos;
	size_t lines_in_other = 0;
	while (i < other.str.size() && lines_in_other < lines) {
		if (self.str[i] == '\n') {
			lines_in_other++;
		}
		i++;
	}
	if (lines_in_other != lines) {
		parser_panic(self, "failed to fork parser, can't find {} lines in str", lines);
	}

	other.str.resize(i+1);
	self.pos = i;
	self.curr_line += lines;

	return other;
}

inline void _str_unquote(mu::Str& s) {
	if (s.size() < 2) {
		return;
	}
	if (s[0] == s[s.size()-1] && s[0] == '\"') {
		s.pop_back();
		s.erase(s.begin());
	}
}
