// SPDX-License-Identifier: LGPL-3.0-or-later
//
// Light Game Engine
// Copyright (C) 2026 and onwards Dr. Nathanael John Inkson
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Lesser General Public License as published
// by the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lge
{

struct CrashReporterSettings
{
	// Where reports go, created when needed: usually a folder under the user's config or data directory. Empty disables reporting.
	std::filesystem::path directory;
	std::string applicationName = "application";
	std::string applicationVersion;
	// When a reporter is installed, older reports beyond this many are deleted.
	std::size_t keepReports = 10;
};

// Writes a plain-text report when the process dies, so a player can send something useful and a developer can see what happened:
//
// - a fatal signal (SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT) on POSIX, or an unhandled structured exception on Windows;
// - an exception escaping to std::terminate (the report names it);
// - an error the application caught itself and reports with reportFatalError().
//
// A report holds the application's name and version, the time (UTC), the cause, the most recent notes (see note()) and a stack trace
// where the platform gives one: glibc's backtrace() on Linux (module and offset; symbolise with addr2line against the shipped binary),
// module and offset per frame on Windows, which also writes a minidump (crash-*.dmp) beside the report.
//
// Install one near the top of main(), before anything that can crash, and keep it alive until main() returns; the destructor restores the
// previous handlers. Crash handlers are process-wide, so only one reporter may exist at a time and its state lives in one static slot
// (the signal handler can reach nothing else). The handlers only use async-signal-safe calls: no allocation, no locks, no iostreams.
// The alternate signal stack (so a stack overflow can still be reported) covers the thread that installed the reporter.
class CrashReporter
{
public:
	// Throws std::logic_error if another reporter is installed. Never throws because the directory cannot be created: reports are then
	// simply not written (best effort, like everything a crashing process does).
	explicit CrashReporter(CrashReporterSettings settings);
	~CrashReporter();
	CrashReporter(CrashReporter const&) = delete;
	CrashReporter& operator=(CrashReporter const&) = delete;

	// How many notes a report keeps (the most recent) and how long each may be (longer ones are cut).
	static constexpr std::size_t noteCapacity = 32;
	static constexpr std::size_t noteLength = 160;

	// Remembers a short line of context for the next report ("entered deck 3", "seed 42"). Safe from any thread, from main() onwards,
	// with or without an installed reporter. Not for the audio thread or other real-time code: it takes a lock.
	static void note(std::string_view text) noexcept;

	// For a fatal error the application caught itself, such as an exception that reached main(). Returns where the report was written.
	std::optional<std::filesystem::path> reportFatalError(std::string_view description) noexcept;

	// Reports written since acknowledgeReports() was last called, by this run or an earlier one, oldest first. Lets an application tell
	// the user once that the previous session crashed and where the report is.
	[[nodiscard]] std::vector<std::filesystem::path> unacknowledgedReports() const;
	void acknowledgeReports() const;

	[[nodiscard]] std::filesystem::path const& directory() const noexcept
	{
		return directory_;
	}

	// The notes as a report would list them, oldest first (for tests and diagnostics).
	[[nodiscard]] static std::vector<std::string> recentNotes();

private:
	std::filesystem::path directory_;
};

}
