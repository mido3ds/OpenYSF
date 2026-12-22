#pragma once

#include <glm/vec3.hpp>
#include <mu/utils.h>

#include "parser.h"

struct DATMap {
	mu::Map<mu::Str, mu::Str> map;
};

DATMap datmap_from_dat_file(mu::StrView dat_file_path);

mu::Str datmap_get_str(const DATMap& self, const mu::Str& key,
	mu::memory::Allocator* allocator = mu::memory::default_allocator());

bool datmap_get_floats(const DATMap& self, const mu::Str& key, mu::Vec<float*>&& ptrs);

template<typename T>
bool datmap_get_ints(const DATMap& self, const mu::Str& key, mu::Vec<T*>&& ptrs) {
	static_assert(std::is_integral_v<T>);
	auto it = self.map.find(key);
	if (it == self.map.end()) {
		return false;
	}

	auto parser = parser_from_str(it->second, mu::memory::tmp());
	mu::Vec<int64_t> out(mu::memory::tmp());
	out.reserve(ptrs.size());
	while (!parser_finished(parser) && out.size() < ptrs.size()) {
		out.push_back(parser_token_i64(parser) * parser_accept_unit(parser));
		while (parser_accept(parser, ' ')) { }
	}

	if (out.size() < ptrs.size()) {
		return false;
	}
	for (int i = 0; i < ptrs.size(); i++) {
		(*ptrs[i]) = out[i];
	}
	return true;
}

struct ExternalCameraLocation {
	mu::Str name;
	glm::vec3 pos, angles;
	bool inside;
};

mu::Vec<ExternalCameraLocation> datmap_get_excameras(const DATMap& self,
	mu::memory::Allocator* allocator = mu::memory::default_allocator());
