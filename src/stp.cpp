#include "stp.h"

#include "math.h"
#include "parser.h"

// the rest of a line: metres, then degrees, each with its unit
static void _parse_vec3(Parser& parser, glm::vec3& out) {
	for (int i = 0; i < 3; i++) {
		while (parser_accept(parser, ' ')) {}
		out[i] = parser_token_float(parser);
		out[i] *= parser_accept_unit(parser);
	}
}

// what follows N, P or C
static void _parse_line(Parser& parser, StartInfo& start_info) {
	if (parser_accept(parser, "C POSITION ")) {
		_parse_vec3(parser, start_info.position);
		start_info.position.y = -start_info.position.y; // files have +y up
	} else if (parser_accept(parser, "C ATTITUDE ")) {
		_parse_vec3(parser, start_info.attitude);
		start_info.attitude = glm::radians(start_info.attitude);
	} else if (parser_accept(parser, "C INITSPED ")) {
		start_info.speed = parser_token_float(parser);
		start_info.speed *= parser_accept_unit(parser);
	} else if (parser_accept(parser, "C CTLTHROT ")) {
		start_info.throttle = parser_token_float(parser);
		if (start_info.throttle > 1 || start_info.throttle < 0) {
			mu::log_warning("{}: throttle={} out of bounds [0,1]", parser.curr_line+1, start_info.throttle);
			start_info.throttle = clamp(start_info.throttle, 0.0f, 1.0f);
		}
	} else if (parser_accept(parser, "C CTLLDGEA ")) {
		start_info.landing_gear_is_out = parser_token_any(parser, {"TRUE", "FALSE"}) == "TRUE";
	} else if (parser_accept(parser, "P IFF ")) {
		start_info.iff = parser_token_u8(parser);
	} else if (parser_accept(parser, "P CARRIER ")) {
		start_info.carrier = parser_token_str(parser);
		_str_unquote(start_info.carrier);
		_parse_vec3(parser, start_info.carrier_position);
		start_info.carrier_position.y = -start_info.carrier_position.y;
		_parse_vec3(parser, start_info.carrier_attitude);
		start_info.carrier_attitude = glm::radians(start_info.carrier_attitude);
	} else {
		mu::log_warning("{}:{}: skip unknown '{}'", parser.file_path, parser.curr_line+1,
			parser_token_str_with(parser, [](char c) { return c != '\n'; }, mu::memory::tmp()));
	}

	while (parser_accept(parser, ' ')) {}
	if (!parser_finished(parser)) {
		parser_expect(parser, '\n');
	}
}

static void _start_infos_from_stp_str(Parser& parser, mu::Vec<StartInfo>& start_infos) {
	while (parser_finished(parser) == false) {
		if (parser_accept(parser, '\n')) {
			continue;
		}

		StartInfo start_info {};
		parser_expect(parser, "N ");
		start_info.name = parser_token_str(parser);
		parser_expect(parser, '\n');

		while (!parser_finished(parser) && !parser_peek(parser, "N ")) {
			if (!parser_accept(parser, '\n')) {
				_parse_line(parser, start_info);
			}
		}
		start_infos.push_back(start_info);
	}
}

mu::Vec<StartInfo> start_info_from_stp_file(mu::StrView stp_file_abs_path) {
	mu::Vec<StartInfo> start_infos;
	parser_try(stp_file_abs_path, [&] {
		auto parser = parser_from_file(stp_file_abs_path, mu::memory::tmp());
		_start_infos_from_stp_str(parser, start_infos);
	});
	return start_infos;
}
