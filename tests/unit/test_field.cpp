#include "src/assets.h"
#include "tests/test.h"

TEST_SUITE(test_base64) {
	mu_test_suite("test_base64");

	// "Hello, World!" in base64
	auto decoded = base64_decode("SGVsbG8sIFdvcmxkIQ==");
	mu_test(decoded.size() == 13);
	mu_test(decoded[0] == 'H');
	mu_test(decoded[7] == 'W');
	mu_test(decoded[12] == '!');

	// empty input
	auto empty = base64_decode("");
	mu_test(empty.size() == 0);

	// newlines in input (as in TEXMAN format)
	auto with_newlines = base64_decode("SGVs\nbG8=\n");
	mu_test(with_newlines.size() == 5);
	mu_test(with_newlines[0] == 'H');
	mu_test(with_newlines[4] == 'o');
}
