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

#include "TestHarness.h"

#include "LightGameEngine/Core/CrashReporter.h"
#include "LightGameEngine/Core/SessionLog.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

#if !defined(_WIN32)
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif
#if defined(__linux__)
#include <sys/prctl.h>
#endif

using namespace lge;
using namespace lge::test;

namespace
{

// A fresh, empty directory under the system temporary directory, removed again at the end of the test.
class ScratchDirectory
{
public:
	explicit ScratchDirectory(std::string const& name)
	{
		static int counter = 0;
		std::ostringstream unique;
		unique << "lge-" << name << "-" << std::chrono::steady_clock::now().time_since_epoch().count() << "-" << counter++;
		path_ = std::filesystem::temp_directory_path() / unique.str();
		std::filesystem::remove_all(path_);
	}

	~ScratchDirectory()
	{
		std::error_code error;
		std::filesystem::remove_all(path_, error);
	}

	ScratchDirectory(ScratchDirectory const&) = delete;
	ScratchDirectory& operator=(ScratchDirectory const&) = delete;

	[[nodiscard]] std::filesystem::path const& path() const
	{
		return path_;
	}

private:
	std::filesystem::path path_;
};

std::string readFile(std::filesystem::path const& path)
{
	std::ifstream file(path);
	std::ostringstream text;
	text << file.rdbuf();
	return text.str();
}

bool contains(std::string const& text, std::string const& part)
{
	return text.find(part) != std::string::npos;
}

std::size_t reportCount(std::filesystem::path const& directory)
{
	std::size_t count = 0;
	std::error_code error;
	for (auto const& entry : std::filesystem::directory_iterator(directory, error))
	{
		std::string const name = entry.path().filename().string();
		count += name.starts_with("crash-") && name.ends_with(".txt") ? 1u : 0u;
	}
	return count;
}

CrashReporterSettings settingsFor(std::filesystem::path const& directory)
{
	CrashReporterSettings settings;
	settings.directory = directory;
	settings.applicationName = "TestGame";
	settings.applicationVersion = "1.2.3";
	return settings;
}

TestCase const notesKeepTheMostRecentLines {"CrashReporter: notes keep the most recent lines, one line each, cut to length", []
	{
		for (std::size_t i = 0; i < CrashReporter::noteCapacity + 5; ++i)
		{
			CrashReporter::note("note " + std::to_string(i));
		}
		CrashReporter::note("two\nlines");
		CrashReporter::note(std::string(CrashReporter::noteLength + 40, 'x'));
		std::vector<std::string> const notes = CrashReporter::recentNotes();
		checkEqual(notes.size(), CrashReporter::noteCapacity, "only the most recent notes are kept");
		checkEqual(notes[notes.size() - 2], std::string("two lines"), "a note stays on one line");
		checkEqual(notes.back().size(), CrashReporter::noteLength, "a long note is cut");
		checkEqual(notes.front(), std::string("note 7"), "the oldest kept note is the first after the ones pushed out");
	}};

TestCase const fatalErrorReportHasTheEssentials {"CrashReporter: a reported fatal error names the program, the cause and the recent notes", []
	{
		ScratchDirectory const scratch("report");
		CrashReporter reporter(settingsFor(scratch.path()));
		CrashReporter::note("entered deck 3");
		std::optional<std::filesystem::path> const report = reporter.reportFatalError("the reactor exploded");
		if (!check(report.has_value(), "the report was written"))
		{
			return;
		}
		check(report->parent_path() == scratch.path(), "the report is in the chosen directory");
		std::string const text = readFile(*report);
		check(contains(text, "TestGame 1.2.3 crash report"), "the report names the program and its version");
		check(contains(text, "Detail:   the reactor exploded"), "the report gives the error");
		check(contains(text, "  entered deck 3\n"), "the report lists the notes");
		check(contains(text, "Stack trace:"), "the report has a stack section");

		// The name carries today's date (UTC), so names sort by time.
		auto const today = std::chrono::year_month_day(std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now()));
		char expected[32];
		std::snprintf(expected, sizeof(expected), "crash-%04d%02u%02u-", static_cast<int>(today.year()), static_cast<unsigned>(today.month()),
			static_cast<unsigned>(today.day()));
		check(report->filename().string().starts_with(expected), "the report's name starts with the UTC date");
	}};

TestCase const reportsAreAcknowledgedOnce {"CrashReporter: reports are listed until acknowledged", []
	{
		ScratchDirectory const scratch("acknowledge");
		CrashReporter reporter(settingsFor(scratch.path()));
		check(reporter.unacknowledgedReports().empty(), "a new directory has no reports");
		std::optional<std::filesystem::path> const first = reporter.reportFatalError("first");
		std::vector<std::filesystem::path> const pending = reporter.unacknowledgedReports();
		checkEqual(pending.size(), std::size_t {1}, "the new report is waiting to be acknowledged");
		check(first && !pending.empty() && pending.front() == *first, "it is the report just written");
		reporter.acknowledgeReports();
		check(reporter.unacknowledgedReports().empty(), "acknowledging clears the list");

		// A later report (later in name order) shows up again.
		std::ofstream(scratch.path() / "crash-99991231-235959-1.txt") << "later\n";
		checkEqual(reporter.unacknowledgedReports().size(), std::size_t {1}, "a later report is new");
	}};

TestCase const oldReportsArePruned {"CrashReporter: installing keeps only the newest reports and their minidumps", []
	{
		ScratchDirectory const scratch("prune");
		std::filesystem::create_directories(scratch.path());
		for (int i = 0; i < 12; ++i)
		{
			char name[64];
			std::snprintf(name, sizeof(name), "crash-202601%02d-120000-1", i + 1);
			std::ofstream(scratch.path() / (std::string(name) + ".txt")) << "report\n";
			std::ofstream(scratch.path() / (std::string(name) + ".dmp")) << "dump\n";
		}
		std::ofstream(scratch.path() / "notes.txt") << "not a report\n";
		CrashReporterSettings settings = settingsFor(scratch.path());
		settings.keepReports = 10;
		CrashReporter const reporter(settings);
		checkEqual(reportCount(scratch.path()), std::size_t {10}, "ten reports are kept");
		check(!std::filesystem::exists(scratch.path() / "crash-20260101-120000-1.txt"), "the oldest report is gone");
		check(!std::filesystem::exists(scratch.path() / "crash-20260101-120000-1.dmp"), "and its minidump");
		check(std::filesystem::exists(scratch.path() / "crash-20260112-120000-1.txt"), "the newest report stays");
		check(std::filesystem::exists(scratch.path() / "notes.txt"), "other files are left alone");
	}};

TestCase const onlyOneReporterAtATime {"CrashReporter: only one reporter may be installed at a time", []
	{
		ScratchDirectory const scratch("single");
		{
			CrashReporter const reporter(settingsFor(scratch.path()));
			checkThrows<std::logic_error>([&] { CrashReporter const second(settingsFor(scratch.path())); }, "a second reporter is refused");
		}
		// The first one's destructor freed the slot.
		CrashReporter const again(settingsFor(scratch.path()));
		check(true, "a reporter can be installed again after the first is gone");
	}};

TestCase const noDirectoryWritesNothing {"CrashReporter: without a directory nothing is written", []
	{
		CrashReporter reporter(CrashReporterSettings {});
		check(!reporter.reportFatalError("nowhere to go").has_value(), "no report without a directory");
		check(reporter.unacknowledgedReports().empty(), "and none listed");
	}};

#if !defined(_WIN32)
// Runs `crash` in a child process with a reporter installed and returns the child's wait status.
template <typename Crash>
int runCrashingChild(std::filesystem::path const& directory, Crash&& crash)
{
	std::cout.flush();
	std::cerr.flush();
	pid_t const child = fork();
	if (child == 0)
	{
#if defined(__linux__)
		// No core file for a crash made on purpose.
		prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
#endif
		CrashReporter const reporter(settingsFor(directory));
		CrashReporter::note("about to crash");
		crash();
		_exit(0);
	}
	int status = 0;
	waitpid(child, &status, 0);
	return status;
}

std::string onlyReport(std::filesystem::path const& directory)
{
	std::error_code error;
	for (auto const& entry : std::filesystem::directory_iterator(directory, error))
	{
		std::string const name = entry.path().filename().string();
		if (name.starts_with("crash-") && name.ends_with(".txt"))
		{
			return readFile(entry.path());
		}
	}
	return {};
}

TestCase const fatalSignalWritesAReport {"CrashReporter: a fatal signal writes a report and the process still dies of it", []
	{
		ScratchDirectory const scratch("signal");
		int const status = runCrashingChild(scratch.path(), [] { std::raise(SIGSEGV); });
		check(!(WIFEXITED(status) && WEXITSTATUS(status) == 0), "the child did not carry on");
		// Without a sanitizer taking the signal over, the child dies of the signal itself.
#if !defined(__SANITIZE_ADDRESS__)
		check(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV, "the child died of SIGSEGV");
#endif
		checkEqual(reportCount(scratch.path()), std::size_t {1}, "one report");
		std::string const report = onlyReport(scratch.path());
		check(contains(report, "SIGSEGV"), "the report names the signal");
		check(contains(report, "about to crash"), "the report has the notes");
		check(contains(report, "not a fault in this process"), "a raised signal is not mistaken for a fault");
	}};

// Volatile, so the compiler cannot see the access is invalid and remove or replace it.
int* volatile invalidAddress = nullptr;

TestCase const invalidAccessReportsItsAddress {"CrashReporter: a real invalid memory access reports the address", []
	{
		ScratchDirectory const scratch("fault");
		int const status = runCrashingChild(scratch.path(), [] { *invalidAddress = 1; });
		check(!(WIFEXITED(status) && WEXITSTATUS(status) == 0), "the child did not carry on");
		std::string const report = onlyReport(scratch.path());
		check(contains(report, "SIGSEGV (invalid memory access) at 0x0000000000000000"), "the report gives the faulting address");
		check(!contains(report, "not a fault"), "a real fault is reported as one");
	}};

void throwRuntimeError()
{
	throw std::runtime_error("deck generator ran out of rooms");
}

// The child runs inside the test harness's try block, so the exception has to leave through a noexcept boundary to reach std::terminate.
void callWithoutCatching(void (*const function)()) noexcept
{
	function();
}

TestCase const uncaughtExceptionWritesOneReport {"CrashReporter: an uncaught exception writes one report naming it", []
	{
		ScratchDirectory const scratch("terminate");
		int const status = runCrashingChild(scratch.path(), [] { callWithoutCatching(throwRuntimeError); });
		check(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT, "the child aborted");
		// terminate's abort() raises SIGABRT, which must not write a second report.
		checkEqual(reportCount(scratch.path()), std::size_t {1}, "exactly one report");
		std::string const report = onlyReport(scratch.path());
		check(contains(report, "uncaught exception"), "the report says what happened");
		check(contains(report, "deck generator ran out of rooms"), "the report has the exception's message");
	}};
#endif

TestCase const sessionLogCopiesErrorOutput {"SessionLog: copies std::cerr and std::clog to the file and keeps the previous session's", []
	{
		ScratchDirectory const scratch("log");
		std::filesystem::path const file = scratch.path() / "session.log";
		std::streambuf* const original = std::cerr.rdbuf();
		{
			SessionLog const log(file);
			check(log.active(), "the log opened");
			std::cerr << "first session warning\n";
		}
		check(std::cerr.rdbuf() == original, "the stream is restored");
		{
			SessionLog const log(file);
			std::cerr << "second session: deck " << 4 << "\n";
			std::clog << "a line without its newline";
			check(std::filesystem::exists(log.previousFile()), "the previous session's log is kept");
			check(contains(readFile(log.previousFile()), "first session warning"), "with its contents");
		}
		std::string const text = readFile(file);
		check(contains(text, "] second session: deck 4\n"), "a line is copied with a time stamp");
		check(contains(text, "a line without its newline"), "an unfinished line is written at the end");
		check(!contains(text, "first session"), "the file holds only this session");
		std::vector<std::string> const notes = CrashReporter::recentNotes();
		check(!notes.empty() && notes.back() == "a line without its newline", "lines become crash-report notes");
	}};

}
