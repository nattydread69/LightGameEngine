#pragma once

#include <stdexcept>
#include <string>
#include <utility>

namespace lge
{

// Thrown by a platform or renderer backend when the machine cannot run it: no graphics driver or GPU
// support, no display, no window. It is not a programming error, so applications should catch it, show
// what() (a sentence for the end user saying what is wrong and what to try) and exit cleanly, or fall
// back to a headless platform. technicalDetail() keeps the underlying error for logs and bug reports.
class PlatformUnavailableError : public std::runtime_error
{
public:
	PlatformUnavailableError(std::string const& userMessage, std::string detail)
		: std::runtime_error(userMessage), technicalDetail_(std::move(detail))
	{
	}

	[[nodiscard]] std::string const& technicalDetail() const noexcept
	{
		return technicalDetail_;
	}

private:
	std::string technicalDetail_;
};

}
