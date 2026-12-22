#include "stp.h"

#include "math.h"
#include "parser.h"

static void _start_infos_from_stp_str(Parser& parser, mu::Vec<StartInfo>& start_infos) {
	while (parser_finished(parser) == false) {
		StartInfo start_info {};

		parser_expect(parser, "N ");
		start_info.name = parser_token_str(parser);
		parser_expect(parser, '\n');

		while (parser_accept(parser, 'P')) {
			mu::log_warning("found P line, ignoring it");
			parser_skip_after(parser, '\n');
		}

		while (parser_accept(parser, "C ")) {
			if (parser_accept(parser, "POSITION ")) {
				start_info.position.x = parser_token_float(parser) * parser_accept_unit(parser);
				parser_expect(parser, ' ');
				start_info.position.y = -parser_token_float(parser) * parser_accept_unit(parser);
				parser_expect(parser, ' ');
				start_info.position.z = parser_token_float(parser) * parser_accept_unit(parser);
				parser_expect(parser, '\n');
			} else if (parser_accept(parser, "ATTITUDE ")) {
				start_info.attitude.x = parser_token_float(parser) * parser_accept_unit(parser);
				parser_expect(parser, ' ');
				start_info.attitude.y = parser_token_float(parser) * parser_accept_unit(parser);
				parser_expect(parser, ' ');
				start_info.attitude.z = parser_token_float(parser) * parser_accept_unit(parser);
				start_info.attitude = glm::radians(start_info.attitude);
				parser_expect(parser, '\n');
			} else if (parser_accept(parser, "INITSPED ")) {
				start_info.speed = parser_token_float(parser) * parser_accept_unit(parser);
				parser_expect(parser, '\n');
			} else if (parser_accept(parser, "CTLTHROT ")) {
				start_info.throttle = parser_token_float(parser);
				parser_expect(parser, '\n');
				if (start_info.throttle > 1 || start_info.throttle < 0) {
					mu::log_warning("{}: throttle={} out of bounds [0,1]", parser.curr_line, start_info.throttle);
					start_info.throttle = clamp(start_info.throttle, 0.0f, 1.0f);
				}
			} else if (parser_accept(parser, "CTLLDGEA ")) {
				start_info.landing_gear_is_out = parser_token_any(parser, {"TRUE", "FALSE"}) == "TRUE";
				parser_expect(parser, '\n');
			} else {
				parser_panic(parser, "unrecognized type");
			}

			while (parser_accept(parser, '\n')) {}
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
