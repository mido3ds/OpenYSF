#include "dat.h"

// from its beginning, `parser` goes to its end
static void _parse_line(Parser& parser, DATMap& dat) {
	auto key = parser_token_str(parser);

	// | <--key--> | |  <--  value  -->  |
	// REALPROP 0 CD -5deg 0.006 20deg 0.4
	// key = "REALPROP 0 CD"
	// val = "-5deg 0.006 20deg 0.4"
	if (key == "REALPROP") {
		parser_expect(parser, ' ');
		int index = parser_token_u8(parser);
		parser_expect(parser, ' ');
		auto rest_of_key = parser_token_str(parser, mu::memory::tmp());
		key = mu::str_format("REALPROP {} {}", index, rest_of_key);
	}

	// | <--   key   --> | |  <--            value            -->  |
	// EXCAMERA "CO-PILOT" 0.4m  1.22m  9.00m 0deg 0deg 0deg INSIDE
	// key = "EXCAMERA \"CO-PILOT\""
	// val = "0.4m  1.22m  9.00m 0deg 0deg 0deg INSIDE"
	if (key == "EXCAMERA") {
		parser_expect(parser, ' ');
		if (parser_accept(parser, '"')) { // names may have spaces
			const auto camera_name = parser_token_str_with(parser, [](char c) { return c != '"' && c != '\n'; }, mu::memory::tmp());
			parser_accept(parser, '"');
			key = mu::str_format("EXCAMERA \"{}\"", camera_name);
		} else {
			key = mu::str_format("EXCAMERA {}", parser_token_str(parser, mu::memory::tmp()));
		}
	}

	auto value = parser_token_str_with(parser, [](char c){ return c != '#' && c != '\n'; });
	mu::str_trim_spaces(value);

	dat.lines.push_back({key, value});
	dat.map[std::move(key)] = std::move(value);
}

static bool _datmap_from_dat_str(Parser& parser, DATMap& dat) {
	bool is_whole = true;
	while (!parser_finished(parser) && !parser_peek(parser, "AUTOCALC")) {
		if (!parser_peek(parser, '\n') && !parser_peek(parser, "REM ")) {
			is_whole &= parser_try(parser.file_path, [&] { _parse_line(parser, dat); }); // the other lines may be fine
		}
		parser_skip_after(parser, '\n');
	}
	return is_whole && parser_finished(parser);
}

DATMap datmap_from_dat_file(mu::StrView dat_file_path, bool* is_whole) {
	DATMap dat {};
	bool ok = false;
	parser_try(dat_file_path, [&] {
		auto parser = parser_from_file(dat_file_path, mu::memory::tmp());
		ok = _datmap_from_dat_str(parser, dat);
	});
	if (is_whole) {
		*is_whole = ok;
	}
	return dat;
}

mu::Str datmap_get_str(const DATMap& self, const mu::Str& key,
	mu::memory::Allocator* allocator) {
	auto it = self.map.find(key);
	if (it == self.map.end()) {
		return "";
	}
	return mu::Str(it->second, allocator);
}

bool datmap_get_bool(const DATMap& self, const mu::Str& key, bool fallback) {
	auto it = self.map.find(key);
	if (it == self.map.end()) {
		return fallback;
	}
	if (it->second != "TRUE" && it->second != "FALSE") {
		mu::log_warning("{} should be TRUE or FALSE, not '{}'", key, it->second);
		return fallback;
	}
	return it->second == "TRUE";
}

mu::Vec<mu::Str> datmap_get_all(const DATMap& self, mu::StrView key, mu::memory::Allocator* allocator) {
	mu::Vec<mu::Str> out(allocator);
	for (const auto& line : self.lines) {
		if (line.key == key) {
			out.push_back(line.value);
		}
	}
	return out;
}

bool datmap_get_floats(const DATMap& self, const mu::Str& key, mu::Vec<float*>&& ptrs) {
	auto it = self.map.find(key);
	return it != self.map.end() && dat_parse_floats(it->second, key, std::move(ptrs));
}

bool dat_parse_floats(mu::StrView value, mu::StrView context, mu::Vec<float*>&& ptrs) {
	mu::Vec<float> out(mu::memory::tmp());
	parser_try(context, [&] {
		auto parser = parser_from_str(value, mu::memory::tmp());
		while (!parser_finished(parser) && out.size() < ptrs.size()) {
			out.push_back(parser_token_float(parser) * parser_accept_unit(parser));
			while (parser_accept(parser, ' ')) { }
		}
	});

	if (out.size() < ptrs.size()) {
		return false;
	}
	for (size_t i = 0; i < ptrs.size(); i++) {
		(*ptrs[i]) = out[i];
	}
	return true;
}

mu::Vec<ExternalCameraLocation> datmap_get_excameras(const DATMap& self,
	mu::memory::Allocator* allocator) {
	constexpr mu::StrView SUFFIX = "EXCAMERA ";
	mu::Vec<ExternalCameraLocation> out(allocator);

	for (const auto& [k, v] : self.lines) {
		if (k.starts_with(SUFFIX)) {
			ExternalCameraLocation excamera {  };

			excamera.name = mu::Str(k.substr(SUFFIX.size(), k.size()-SUFFIX.size()), allocator);
			_str_unquote(excamera.name);

			const bool ok = parser_try(k, [&] {
				auto parser = parser_from_str(v, mu::memory::tmp());

				for (int i = 0; i < 3; i++) {
					excamera.pos[i] = parser_token_float(parser) * parser_accept_unit(parser);
					while (parser_accept(parser, ' ')) { }
				}

				excamera.pos.y = -excamera.pos.y; // files have +y up

				for (int i = 0; i < 3; i++) {
					excamera.angles[i] = parser_token_float(parser) * parser_accept_unit(parser);
					while (parser_accept(parser, ' ')) { }
				}

				excamera.angles = glm::radians(excamera.angles);

				const auto place = parser_token_str(parser, mu::memory::tmp());
				excamera.inside = place == "INSIDE";
				while (parser_accept(parser, ' ')) { }
				excamera.has_hud = place != "CABIN" && !parser_accept(parser, "NOHUD");
			});
			if (ok) {
				out.push_back(excamera);
			}
		}
	}

	return out;
}
