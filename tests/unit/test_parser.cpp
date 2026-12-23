#include <chrono>

#include "src/math.h"
#include "src/parser.h"
#include "tests/test.h"

TEST_SUITE(test_parser) {
	mu_test_suite("test_parser");

	Parser parser = parser_from_str("hello world \r\n m", mu::memory::tmp());
	auto orig = parser;

	mu_test(parser_peek(parser, "hello"));
	mu_test(parser_peek(parser, "ello") == false);

	{
		parser = orig;
		mu_test(parser_accept(parser, "hello"));
		mu_test(parser_accept(parser, ' '));
		mu_test(parser_finished(parser) == false);
		mu_test(parser.curr_line == 0);
		mu_test(parser_accept(parser, "world \n"));
		mu_test(parser.curr_line == 1);
		mu_test(parser_accept(parser, " m"));
		mu_test(parser_finished(parser));

		parser = orig;
		mu_test(parser_accept(parser, "ello") == false);
	}

	{
		parser = orig;
		parser_expect(parser, "hello");
		parser_expect(parser, ' ');
		mu_test(parser.curr_line == 0);
		parser_expect(parser, "world \n");
		mu_test(parser.curr_line == 1);
		parser_expect(parser, " m");
	}

	parser = parser_from_str("5\n-1.4\nhello 1%", mu::memory::tmp());
	mu_test(parser_token_u64(parser) == 5);
	parser_expect(parser, '\n');
	mu_test(parser_token_float(parser) == -1.4f);
	parser_expect(parser, '\n');
	mu_test(parser_token_str(parser, mu::memory::tmp()) == "hello");
	parser_expect(parser, ' ');
	mu_test(parser_token_u64(parser) == 1);
	parser_expect(parser, '%');
	mu_test(parser.curr_line == 2);

	parser = parser_from_str("0deg 0.2ft 15HP 1.2 2%", mu::memory::tmp());
	mu_test(parser_token_float(parser) == 0);
	mu_test(parser_accept_unit(parser) == 1);
	parser_expect(parser, ' ');
	mu_test(almost_equal(parser_token_float(parser) * parser_accept_unit(parser), 0.06096f));
	parser_expect(parser, ' ');
	mu_test(almost_equal((float)parser_token_i64(parser) * parser_accept_unit(parser), 15 * 745.69987f)); // watts
	parser_expect(parser, ' ');
	mu_test(almost_equal(parser_token_float(parser) * parser_accept_unit(parser), 1.2));
	parser_expect(parser, ' ');
	mu_test(almost_equal(parser_token_float(parser) * parser_accept_unit(parser), 0.02));
	mu_test(parser_finished(parser));

	// all in kg
	parser = parser_from_str("3kg 2t 1000lb", mu::memory::tmp());
	mu_test(almost_equal(parser_token_float(parser) * parser_accept_unit(parser), 3));
	parser_expect(parser, ' ');
	mu_test(almost_equal(parser_token_float(parser) * parser_accept_unit(parser), 2000));
	parser_expect(parser, ' ');
	mu_test(almost_equal(parser_token_float(parser) * parser_accept_unit(parser), 453.592f));

	// kilometres aren't kilometres per hour
	parser = parser_from_str("160km 36km/h", mu::memory::tmp());
	mu_test(almost_equal(parser_token_float(parser) * parser_accept_unit(parser), 160000));
	parser_expect(parser, ' ');
	mu_test(std::abs(parser_token_float(parser) * parser_accept_unit(parser) - 10) < 0.001f);
	mu_test(parser_finished(parser));

	// of missions: statute miles, seconds, and angles in degrees
	parser = parser_from_str("10SM 90sec 3.14159265rad", mu::memory::tmp());
	mu_test(std::abs(parser_token_float(parser) * parser_accept_unit(parser) - 16093.44) < 0.01);
	parser_expect(parser, ' ');
	mu_test(parser_token_float(parser) * parser_accept_unit(parser) == 90);
	parser_expect(parser, ' ');
	mu_test(std::abs(parser_token_float(parser) * parser_accept_unit(parser) - 180) < 0.001);
	mu_test(parser_finished(parser));
}

TEST_SUITE(test_parser_line_ends) {
	mu_test(parser_from_str("a\r\n\r\nb\rc\n\r\r\nd\r").str == "a\n\nb\rc\n\r\nd\r");

	mu::Str big;
	for (int i = 0; i < 500'000; i++) {
		big += "\r\n";
	}
	const auto begin = std::chrono::steady_clock::now();
	mu_test(parser_from_str(big).str.size() == 500'000);
	mu_test(std::chrono::steady_clock::now() - begin < std::chrono::seconds(2)); // it took nearly 5 when each line moved the rest
}

TEST_SUITE(test_parser_fork) {
	auto parser = parser_from_str("a\nb\nc\nEND\nd\nEND");
	auto one = parser_fork(parser, 1);
	mu_test(one.str == "a\n" && one.curr_line == 0);
	auto two = parser_fork_until(parser, "END");
	mu_test(two.str == "b\nc\n" && two.curr_line == 1);
	mu_test(parser.curr_line == 4 && parser_accept(parser, "d\n"));

	auto nothing = parser_fork_until(parser, "END"); // the last line has no new line
	mu_test(parser_finished(nothing) && parser_finished(parser));

	for (const auto& too_far : {std::function([&] { parser_fork(parser, 1); }), std::function([&] { parser_fork_until(parser, "END"); })}) {
		bool thrown = false;
		try { too_far(); } catch (const ParserError&) { thrown = true; }
		mu_test(thrown);
	}
}
