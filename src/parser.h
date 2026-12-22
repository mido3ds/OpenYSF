#pragma once

#include <mu/utils.h>

struct Parser {
	mu::Str str;
	mu::Str file_path;
	size_t pos; // index in string
	size_t curr_line; // 0 is first line
};

Parser parser_from_str(mu::StrView str, mu::memory::Allocator* allocator = mu::memory::default_allocator());

Parser parser_from_file(mu::StrView file_path, mu::memory::Allocator* allocator = mu::memory::default_allocator());

bool parser_peek(const Parser& self, char c);

bool parser_peek(const Parser& self, mu::StrView s);

bool parser_accept(Parser& self, char c);

bool parser_accept(Parser& self, mu::StrView s);

// return multiplier that converts to standard unit (maybe 1 if no unit or standard unit)
// standard units: m, g, m/s, HP, degrees
double parser_accept_unit(Parser& self);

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

void parser_skip_after(Parser& self, char c);

void parser_skip_after(Parser& self, mu::StrView s);

float parser_token_float(Parser& self);

uint64_t parser_token_u64(Parser& self);

uint8_t parser_token_u8(Parser& self);

int64_t parser_token_i64(Parser& self);

template<typename Function>
inline mu::Str parser_token_str_with(Parser& self, Function predicate, mu::memory::Allocator* allocator = mu::memory::default_allocator()) {
	auto a = &self.str[self.pos];
	while (self.pos < self.str.size() && predicate(self.str[self.pos])) {
		self.pos++;
	}
	return mu::Str(a, &self.str[self.pos], allocator);
}

mu::Str parser_token_str(Parser& self, mu::memory::Allocator* allocator = mu::memory::default_allocator());

mu::Str parser_token_any(Parser& self, std::initializer_list<mu::Str>&& args);

bool parser_finished(Parser& self);

Parser parser_fork(Parser& self, size_t lines);

void _str_unquote(mu::Str& s);
