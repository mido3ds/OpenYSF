#include <chrono>
#include <filesystem>
#include <fstream>

#include "src/dat.h"
#include "src/math.h"
#include "src/parser.h"
#include "src/templates.h"
#include "tests/log_counter.h"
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
	mu_test(parser_from_str("a\r\n\r\nb\n\r\r\nc\r").str == "a\n\nb\n\nc");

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

static bool _file_read_fails(mu::StrView path) {
	try {
		file_read(path);
		return false;
	} catch (const ParserError&) {
		return true;
	}
}

TEST_SUITE(test_parser_files) {
	namespace fs = std::filesystem;
	const auto dir = fs::temp_directory_path() / fmt::format("openysf_test_parser_{}", (long) mu::time_now_millis());
	fs::create_directories(dir / "a_directory.lst");
	mu_defer(fs::remove_all(dir));
	const auto path = [&](const char* name) { return mu::Str((dir / name).string()); };
	for (const char* name : {"air_b.lst", "air_a.lst", "sce.lst", "air.txt"}) {
		std::ofstream(dir / name) << name;
	}

	// a program that nobody can start because of one file is worse than one without the file
	mu_test(file_read(path("sce.lst")) == "sce.lst");
	mu_test(_file_read_fails(path("nothing")));
	mu_test(_file_read_fails(path("")));
	fs::permissions(dir / "air.txt", fs::perms::none);
	if (!std::ifstream(dir / "air.txt").is_open()) { // root may read everything
		mu_test(_file_read_fails(path("air.txt")));
	}
	fs::permissions(dir / "air.txt", fs::perms::owner_all); // else remove_all() fails in node

	// the order of a file system is any
	mu_test((dir_files(path(""), "air", ".lst") == mu::Vec<mu::Str> {path("air_a.lst"), path("air_b.lst")}));
	mu_test(dir_files(path(""), "", ".lst").size() == 3);
	mu_test(dir_files(path("nothing"), "", "").empty());
}

TEST_SUITE(test_parser_words) {
	using Words = mu::Vec<mu::Str>;
	mu_test((words_of_line("one  two\tthree \r") == Words {"one", "two", "three"}));
	mu_test((words_of_line(R"( "with a space" "" x"y )") == Words {"with a space", "", "x\"y"}));
	mu_test((words_of_line("a \"never closed") == Words {"a", "never closed"}));
	mu_test(words_of_line("").empty() && words_of_line(" \t").empty());
}

// one line that nobody understands takes nothing else away
TEST_SUITE(test_parser_malformed_lines) {
	namespace fs = std::filesystem;
	const auto dir = fs::temp_directory_path() / fmt::format("openysf_test_lines_{}", (long) mu::time_now_millis());
	fs::create_directories(dir);
	mu_defer(fs::remove_all(dir));
	const auto lst = (dir / "sce.lst").string(), dat = (dir / "a.dat").string();

	std::ofstream(lst) << "\n\"FIRST ONE\"\ta.fld  a.stp\r\nNOTHING\n  THIRD c.fld c.stp \"\" AIRRACE\nLAST d.fld d.stp d.yfs";
	LogCounter logs;
	mu::Map<mu::Str, SceneryTemplate> sceneries;
	_scenery_templates_from_lst_file(lst, sceneries);
	mu_test(sceneries.size() == 3 && logs.warnings == 1);
	mu_test(sceneries.at("FIRST ONE").stp.ends_with("a.stp") && sceneries.at("FIRST ONE").yfs.empty());
	mu_test(sceneries.at("THIRD").is_airrace && sceneries.at("THIRD").yfs.empty());
	mu_test(sceneries.at("LAST").yfs.ends_with("d.yfs") && !sceneries.at("LAST").is_airrace);

	std::ofstream(dat) << "IDENTIFY \"A B\"\nREALPROP x CL 1\nREALPROP\nREALPROP 1 CD 1deg 2\nEXCAMERA \"open 1m\nWEIGHCLN 5t";
	const auto map = datmap_from_dat_file(dat);
	float mass = 0;
	mu_test(datmap_get_floats(map, "WEIGHCLN", {&mass}) && mass == 5000);
	mu_test(map.map.contains("REALPROP 1 CD") && map.map.at("IDENTIFY") == "\"A B\"");

	// what is wrong, and where, but not the whole file
	mu::Str long_line(100000, 'x');
	auto parser = parser_from_str("first\n" + long_line);
	parser_expect(parser, "first\n");
	try {
		parser_token_float(parser);
		mu_test(!"it isn't a number");
	} catch (const ParserError& e) {
		const mu::StrView error = e.what();
		mu_test(error.size() < 200 && error.find(":2:") != mu::StrView::npos && error.find("xxx") != mu::StrView::npos);
	}
}
