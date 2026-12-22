#pragma once

#include <mu/utils.h>

// Counts what is logged as long as it lives, to test that something is reported, or that nothing is.
struct LogCounter : public mu::ILogger {
	int warnings = 0, errors = 0;

	LogCounter() : _before(mu::log_global_logger) { mu::log_global_logger = this; }
	LogCounter(const LogCounter&) = delete;
	virtual ~LogCounter() { mu::log_global_logger = _before; }

	virtual void log_debug(mu::StrView) override {}
	virtual void log_info(mu::StrView) override {}
	virtual void log_warning(mu::StrView str) override { warnings++; fmt::print(stderr, "[warning] {}\n", str); }
	virtual void log_error(mu::StrView str) override { errors++; fmt::print(stderr, "[error] {}\n", str); }

private:
	mu::ILogger* _before;
};
