#include "dat.h"

static void _datmap_from_dat_str(Parser& parser, DATMap& dat) {
	while (!parser_finished(parser)) {
		if (parser_accept(parser, '\n')) {
		} else if (parser_accept(parser, "REM ")) {
			parser_skip_after(parser, '\n');
		} else {
			auto key = parser_token_str(parser);

			if (key == "AUTOCALC") { break; }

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
				auto camera_name = parser_token_str(parser, mu::memory::tmp());
				key = mu::str_format("EXCAMERA {}", camera_name);
			}

			auto value = parser_token_str_with(parser, [](char c){ return c != '#' && c != '\n'; });
			mu::str_trim_spaces(value);

			parser_skip_after(parser, '\n');

			dat.map[std::move(key)] = std::move(value);
		}
	}
}

DATMap datmap_from_dat_file(mu::StrView dat_file_path) {
	DATMap dat {};
	parser_try(dat_file_path, [&] {
		auto parser = parser_from_file(dat_file_path, mu::memory::tmp());
		_datmap_from_dat_str(parser, dat);
	});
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

bool datmap_get_floats(const DATMap& self, const mu::Str& key, mu::Vec<float*>&& ptrs) {
	auto it = self.map.find(key);
	if (it == self.map.end()) {
		return false;
	}

	mu::Vec<float> out(mu::memory::tmp());
	parser_try(key, [&] {
		auto parser = parser_from_str(it->second, mu::memory::tmp());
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

	for (const auto& [k, v] : self.map) {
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

				excamera.inside = parser_token_str(parser, mu::memory::tmp()) == "INSIDE";
			});
			if (ok) {
				out.push_back(excamera);
			}
		}
	}

	return out;
}
