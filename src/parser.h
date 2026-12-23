#pragma once

#include <stdexcept>

#include <glm/vec3.hpp>
#include <mu/utils.h>

struct Parser {
	mu::Str str;
	mu::Str file_path;
	size_t pos; // index in string
	size_t curr_line; // 0 is first line
};

// The input isn't what it should be. Files come from users and modders, so whoever loads one must catch it and go on
// without the file, see parser_try().
struct ParserError : std::runtime_error {
	using std::runtime_error::runtime_error;
};

// all of a file, throws ParserError if it isn't there or nobody may read it. mu::file_content_str() would end the program.
mu::Str file_read(mu::StrView file_path, mu::memory::Allocator* allocator = mu::memory::default_allocator());

// Paths of the files of a directory whose names begin and end so, always in the same order. None if there is no such directory.
mu::Vec<mu::Str> dir_files(mu::StrView dir, mu::StrView prefix, mu::StrView suffix);

// The words of a line. "Quotes" are around one with spaces, or with nothing, and the end of the line may be the closing one.
mu::Vec<mu::Str> words_of_line(mu::StrView line);

Parser parser_from_str(mu::StrView str, mu::memory::Allocator* allocator = mu::memory::default_allocator());

// same as file_read()
Parser parser_from_file(mu::StrView file_path, mu::memory::Allocator* allocator = mu::memory::default_allocator());

bool parser_peek(const Parser& self, char c);

bool parser_peek(const Parser& self, mu::StrView s);

bool parser_accept(Parser& self, char c);

bool parser_accept(Parser& self, mu::StrView s);

// return multiplier that converts to standard unit (maybe 1 if no unit or standard unit)
// standard units: m, kg, m/s, watts, seconds, degrees
double parser_accept_unit(Parser& self);

template<typename ... Args>
[[noreturn]] inline void parser_panic(const Parser& self, mu::StrView err_msg, const Args& ... args) {
	const mu::StrView rest = mu::StrView(self.str).substr(std::min(self.pos, self.str.size()));
	throw ParserError(mu::str_tmpf("{}:{}: {} at '{}'", self.file_path.empty() ? mu::StrView("%memory%") : self.file_path, self.curr_line+1,
		mu::str_tmpf(err_msg, args...), rest.substr(0, std::min<size_t>(rest.find('\n'), 80))).c_str());
}

// Runs f, which parses a file. If the file is malformed logs why and returns false, what f did until then stays.
template<typename Function>
inline bool parser_try(mu::StrView file_path, Function f) {
	try {
		f();
		return true;
	} catch (const std::exception& e) { // also std::bad_alloc and such, because of nonsense sizes
		mu::log_error("failed to load '{}': {}", file_path, e.what());
		return false;
	}
}

template<typename T>
inline void parser_expect(Parser& self, T s) {
	if (!parser_accept(self, s)) {
		parser_panic(self, "failed to find '{}'", s);
	}
}

// to the end if there is no c
void parser_skip_after(Parser& self, char c);

void parser_skip_after(Parser& self, mu::StrView s);

float parser_token_float(Parser& self);

// three numbers with their units, and spaces before each
glm::vec3 parser_token_vec3(Parser& self);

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

// a parser of the next lines only, self goes on after them
Parser parser_fork(Parser& self, size_t lines);

// same, for the lines before the next one that is last_line, self goes on after that one
Parser parser_fork_until(Parser& self, mu::StrView last_line);

void _str_unquote(mu::Str& s);
