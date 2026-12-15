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

#include "LightGameEngine/Core/CrashReporter.h"

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <system_error>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// dbghelp.h needs windows.h first.
#include <dbghelp.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#if __has_include(<execinfo.h>)
#include <execinfo.h>
#define LGE_CRASH_HAVE_EXECINFO 1
#endif
#endif

namespace lge
{

namespace
{

constexpr std::size_t pathCapacity = 4096;
constexpr int maximumFrames = 64;

#if defined(_WIN32)
using PathChar = wchar_t;
#else
using PathChar = char;
#endif

#if defined(_WIN32)
constexpr char const* platformName = "Windows";
#elif defined(__linux__)
constexpr char const* platformName = "Linux";
#elif defined(__APPLE__)
constexpr char const* platformName = "macOS";
#else
constexpr char const* platformName = "unknown OS";
#endif

#if defined(__x86_64__) || defined(_M_X64)
constexpr char const* architectureName = "x86-64";
#elif defined(__aarch64__) || defined(_M_ARM64)
constexpr char const* architectureName = "arm64";
#else
constexpr char const* architectureName = "unknown architecture";
#endif

#if !defined(_WIN32)
constexpr int fatalSignals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
constexpr std::size_t fatalSignalCount = std::size(fatalSignals);
#endif

struct Notes
{
	char text[CrashReporter::noteCapacity][CrashReporter::noteLength + 1];
	std::atomic<std::uint64_t> written;
	// Writers only: a crash handler reads without it (it may not lock), accepting a torn note if a thread was mid-write.
	std::mutex writers;
};

// The installed reporter. Crash handlers are process-wide and a signal handler can reach nothing but statics, so this is the one
// piece of global state in the engine.
struct Installed
{
	std::atomic<bool> active;
	// Set by the first handler to run, so a second fault (or the abort() after std::terminate) does not write a second report.
	std::atomic<bool> handling;
	PathChar directory[pathCapacity];
	char name[128];
	char version[64];
	// Scratch for the crash handlers (only one runs, see `handling`), kept off a stack that may have overflowed.
	PathChar crashPath[pathCapacity];
	PathChar dumpPath[pathCapacity];
	std::terminate_handler previousTerminate;
#if defined(_WIN32)
	LPTOP_LEVEL_EXCEPTION_FILTER previousFilter;
	void (*previousAbort)(int);
#else
	struct sigaction previous[fatalSignalCount];
	bool alternateStackInstalled;
	stack_t previousStack;
#endif
};

// Not constinit: std::mutex's constructor is only constexpr in recent MSVC releases. Take notes from main() onwards, not from other
// statics' constructors.
Notes notes {};
constinit Installed installed {};
#if !defined(_WIN32)
// A stack overflow leaves no room to run the handler on the thread's own stack.
alignas(16) char alternateStack[64 * 1024];
#endif

// ---- async-signal-safe helpers: no allocation, no locks, no locale

std::size_t textLength(char const* const text) noexcept
{
	std::size_t length = 0;
	while (text[length] != '\0')
	{
		++length;
	}
	return length;
}

// Writes `value` in decimal, padded with zeros to `minimumDigits`; `out` needs 21 characters. Returns the length.
std::size_t formatDecimal(char* const out, std::uint64_t value, std::size_t const minimumDigits) noexcept
{
	char reversed[24];
	std::size_t count = 0;
	do
	{
		reversed[count++] = static_cast<char>('0' + value % 10);
		value /= 10;
	} while (value != 0 && count < sizeof(reversed));
	while (count < minimumDigits && count < sizeof(reversed))
	{
		reversed[count++] = '0';
	}
	for (std::size_t i = 0; i < count; ++i)
	{
		out[i] = reversed[count - 1 - i];
	}
	return count;
}

struct UtcTime
{
	std::int64_t year = 1970;
	std::uint64_t month = 1;
	std::uint64_t day = 1;
	std::uint64_t hour = 0;
	std::uint64_t minute = 0;
	std::uint64_t second = 0;
};

// gmtime() is not async-signal-safe, so the calendar date is computed here (Howard Hinnant's civil_from_days).
UtcTime utcFromUnix(std::int64_t const unixSeconds) noexcept
{
	std::int64_t days = unixSeconds / 86400;
	std::int64_t secondsOfDay = unixSeconds % 86400;
	if (secondsOfDay < 0)
	{
		secondsOfDay += 86400;
		--days;
	}
	days += 719468;
	std::int64_t const era = (days >= 0 ? days : days - 146096) / 146097;
	std::int64_t const dayOfEra = days - era * 146097;
	std::int64_t const yearOfEra = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
	std::int64_t const dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
	std::int64_t const shiftedMonth = (5 * dayOfYear + 2) / 153;
	UtcTime time;
	time.day = static_cast<std::uint64_t>(dayOfYear - (153 * shiftedMonth + 2) / 5 + 1);
	time.month = static_cast<std::uint64_t>(shiftedMonth < 10 ? shiftedMonth + 3 : shiftedMonth - 9);
	time.year = yearOfEra + era * 400 + (time.month <= 2 ? 1 : 0);
	time.hour = static_cast<std::uint64_t>(secondsOfDay / 3600);
	time.minute = static_cast<std::uint64_t>(secondsOfDay / 60 % 60);
	time.second = static_cast<std::uint64_t>(secondsOfDay % 60);
	return time;
}

std::uint64_t processId() noexcept
{
#if defined(_WIN32)
	return GetCurrentProcessId();
#else
	return static_cast<std::uint64_t>(getpid());
#endif
}

// Builds a path in a fixed buffer.
class PathBuilder
{
public:
	explicit PathBuilder(PathChar* const buffer) noexcept
		: buffer_(buffer)
	{
		buffer_[0] = 0;
	}

	void add(PathChar const* const text) noexcept
	{
		for (std::size_t i = 0; text[i] != 0; ++i)
		{
			put(text[i]);
		}
	}

	void addAscii(char const* const text) noexcept
	{
		for (std::size_t i = 0; text[i] != '\0'; ++i)
		{
			put(static_cast<PathChar>(text[i]));
		}
	}

	void addDecimal(std::uint64_t const value, std::size_t const minimumDigits) noexcept
	{
		char digits[24];
		std::size_t const count = formatDecimal(digits, value, minimumDigits);
		for (std::size_t i = 0; i < count; ++i)
		{
			put(static_cast<PathChar>(digits[i]));
		}
	}

	[[nodiscard]] std::size_t length() const noexcept
	{
		return used_;
	}

	// Cuts the path back to `length` characters (to swap an extension).
	void truncate(std::size_t const length) noexcept
	{
		used_ = std::min(length, used_);
		buffer_[used_] = 0;
	}

	[[nodiscard]] bool overflowed() const noexcept
	{
		return overflowed_;
	}

private:
	void put(PathChar const character) noexcept
	{
		if (used_ + 1 >= pathCapacity)
		{
			overflowed_ = true;
			return;
		}
		buffer_[used_++] = character;
		buffer_[used_] = 0;
	}

	PathChar* buffer_;
	std::size_t used_ = 0;
	bool overflowed_ = false;
};

class ReportFile
{
public:
	explicit ReportFile(PathChar const* const path) noexcept
	{
#if defined(_WIN32)
		handle_ = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
#else
		descriptor_ = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
#endif
	}

	~ReportFile()
	{
#if defined(_WIN32)
		if (isOpen())
		{
			FlushFileBuffers(handle_);
			CloseHandle(handle_);
		}
#else
		if (isOpen())
		{
			close(descriptor_);
		}
#endif
	}

	ReportFile(ReportFile const&) = delete;
	ReportFile& operator=(ReportFile const&) = delete;

	[[nodiscard]] bool isOpen() const noexcept
	{
#if defined(_WIN32)
		return handle_ != INVALID_HANDLE_VALUE;
#else
		return descriptor_ >= 0;
#endif
	}

	void text(char const* const value) noexcept
	{
		text(value, textLength(value));
	}

	void text(char const* const value, std::size_t length) noexcept
	{
		std::size_t offset = 0;
		while (isOpen() && offset < length)
		{
#if defined(_WIN32)
			DWORD wrote = 0;
			DWORD const chunk = static_cast<DWORD>(std::min<std::size_t>(length - offset, 1u << 20));
			if (!WriteFile(handle_, value + offset, chunk, &wrote, nullptr) || wrote == 0)
			{
				return;
			}
			offset += wrote;
#else
			ssize_t const wrote = write(descriptor_, value + offset, length - offset);
			if (wrote <= 0)
			{
				return;
			}
			offset += static_cast<std::size_t>(wrote);
#endif
		}
	}

	void decimal(std::uint64_t const value, std::size_t const minimumDigits = 1) noexcept
	{
		char digits[24];
		text(digits, formatDecimal(digits, value, minimumDigits));
	}

	void hex(std::uintptr_t value) noexcept
	{
		char digits[2 + 2 * sizeof(std::uintptr_t)];
		digits[0] = '0';
		digits[1] = 'x';
		for (std::size_t i = sizeof(digits) - 1; i >= 2; --i)
		{
			digits[i] = "0123456789abcdef"[value & 0xFu];
			value >>= 4;
		}
		text(digits, sizeof(digits));
	}

#if defined(_WIN32)
	[[nodiscard]] HANDLE handle() const noexcept
	{
		return handle_;
	}
#else
	[[nodiscard]] int descriptor() const noexcept
	{
		return descriptor_;
	}
#endif

private:
#if defined(_WIN32)
	HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
	int descriptor_ = -1;
#endif
};

struct Cause
{
	char const* headline = "";
	// Free text such as an exception's message; need not be terminated.
	char const* detail = nullptr;
	std::size_t detailLength = 0;
	bool hasAddress = false;
	std::uintptr_t address = 0;
#if defined(_WIN32)
	EXCEPTION_POINTERS* exception = nullptr;
	bool minidump = false;
#endif
};

void writeNotes(ReportFile& file) noexcept
{
	std::uint64_t const written = notes.written.load(std::memory_order_acquire);
	std::uint64_t const first = written > CrashReporter::noteCapacity ? written - CrashReporter::noteCapacity : 0;
	if (written == 0)
	{
		file.text("  (none)\n");
	}
	for (std::uint64_t i = first; i < written; ++i)
	{
		char const* const note = notes.text[i % CrashReporter::noteCapacity];
		std::size_t length = 0;
		while (length < CrashReporter::noteLength && note[length] != '\0')
		{
			++length;
		}
		file.text("  ");
		file.text(note, length);
		file.text("\n");
	}
}

void writeStack(ReportFile& file) noexcept
{
#if defined(LGE_CRASH_HAVE_EXECINFO)
	void* frames[maximumFrames];
	int const count = backtrace(frames, maximumFrames);
	// One line per frame: module(symbol+offset)[address]. Without exported symbols the offset is from the module's base, for addr2line.
	backtrace_symbols_fd(frames, count, file.descriptor());
#elif defined(_WIN32)
	void* frames[maximumFrames];
	USHORT const count = CaptureStackBackTrace(0, maximumFrames, frames, nullptr);
	for (USHORT i = 0; i < count; ++i)
	{
		file.text("  ");
		HMODULE module = nullptr;
		if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				static_cast<LPCWSTR>(frames[i]), &module))
		{
			char name[MAX_PATH];
			DWORD const length = GetModuleFileNameA(module, name, MAX_PATH);
			std::size_t start = 0;
			for (DWORD c = 0; c < length; ++c)
			{
				if (name[c] == '\\' || name[c] == '/')
				{
					start = c + 1;
				}
			}
			file.text(name + start, length - start);
			file.text(" +");
			file.hex(reinterpret_cast<std::uintptr_t>(frames[i]) - reinterpret_cast<std::uintptr_t>(module));
		}
		else
		{
			file.hex(reinterpret_cast<std::uintptr_t>(frames[i]));
		}
		file.text("\n");
	}
#else
	file.text("  (no stack trace on this platform)\n");
#endif
}

// Writes a report and puts its location in `path`. Async-signal-safe.
bool writeReport(Cause const& cause, PathChar* const path) noexcept
{
	if (installed.directory[0] == 0)
	{
		return false;
	}
	UtcTime const time = utcFromUnix(static_cast<std::int64_t>(std::time(nullptr)));
	std::uint64_t const pid = processId();
	PathBuilder builder(path);
	builder.add(installed.directory);
	PathChar const separator[2] = {std::filesystem::path::preferred_separator, 0};
	builder.add(separator);
	// crash-YYYYMMDD-hhmmss-pid: sorting the names sorts the reports by time.
	builder.addAscii("crash-");
	builder.addDecimal(static_cast<std::uint64_t>(std::max<std::int64_t>(time.year, 0)), 4);
	builder.addDecimal(time.month, 2);
	builder.addDecimal(time.day, 2);
	builder.addAscii("-");
	builder.addDecimal(time.hour, 2);
	builder.addDecimal(time.minute, 2);
	builder.addDecimal(time.second, 2);
	builder.addAscii("-");
	builder.addDecimal(pid, 1);
	std::size_t const stemLength = builder.length();
	builder.addAscii(".txt");
	if (builder.overflowed())
	{
		return false;
	}

	ReportFile file(path);
	if (!file.isOpen())
	{
		return false;
	}
	file.text(installed.name);
	if (installed.version[0] != '\0')
	{
		file.text(" ");
		file.text(installed.version);
	}
	file.text(" crash report\n\nTime:     ");
	file.decimal(static_cast<std::uint64_t>(std::max<std::int64_t>(time.year, 0)), 4);
	file.text("-");
	file.decimal(time.month, 2);
	file.text("-");
	file.decimal(time.day, 2);
	file.text(" ");
	file.decimal(time.hour, 2);
	file.text(":");
	file.decimal(time.minute, 2);
	file.text(":");
	file.decimal(time.second, 2);
	file.text(" UTC\nPlatform: ");
	file.text(platformName);
	file.text(" ");
	file.text(architectureName);
	file.text("\nProcess:  ");
	file.decimal(pid);
	file.text("\nCause:    ");
	file.text(cause.headline);
	if (cause.hasAddress)
	{
		file.text(" at ");
		file.hex(cause.address);
	}
	file.text("\n");
	if (cause.detail != nullptr && cause.detailLength > 0)
	{
		file.text("Detail:   ");
		file.text(cause.detail, cause.detailLength);
		file.text("\n");
	}
	file.text("\nRecent notes, oldest first:\n");
	writeNotes(file);
	file.text("\nStack trace:\n");
	writeStack(file);

#if defined(_WIN32)
	if (cause.minidump)
	{
		PathBuilder dump(installed.dumpPath);
		dump.add(path);
		dump.truncate(stemLength);
		dump.addAscii(".dmp");
		HANDLE const dumpFile = CreateFileW(installed.dumpPath,GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (dumpFile != INVALID_HANDLE_VALUE)
		{
			MINIDUMP_EXCEPTION_INFORMATION information {};
			information.ThreadId = GetCurrentThreadId();
			information.ExceptionPointers = cause.exception;
			information.ClientPointers = FALSE;
			BOOL const dumped = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dumpFile, MiniDumpNormal,
				cause.exception != nullptr ? &information : nullptr, nullptr, nullptr);
			CloseHandle(dumpFile);
			file.text(dumped ? "\nA minidump was written beside this report (.dmp).\n" : "\nThe minidump could not be written.\n");
		}
	}
#else
	static_cast<void>(stemLength);
#endif
	return true;
}

// Tells whoever is watching the terminal where the report went.
void announce(bool const written, PathChar const* const path) noexcept
{
#if defined(_WIN32)
	// A GUI program usually has no console; the report is what matters.
	static_cast<void>(written);
	static_cast<void>(path);
#else
	auto const say = [](char const* const text)
	{
		std::size_t const length = textLength(text);
		std::size_t offset = 0;
		while (offset < length)
		{
			ssize_t const wrote = write(STDERR_FILENO, text + offset, length - offset);
			if (wrote <= 0)
			{
				return;
			}
			offset += static_cast<std::size_t>(wrote);
		}
	};
	say("\n");
	say(installed.name);
	if (written)
	{
		say(": fatal error. A crash report was written to ");
		say(path);
		say("\n");
	}
	else
	{
		say(": fatal error. The crash report could not be written.\n");
	}
#endif
}

#if !defined(_WIN32)
char const* describeSignal(int const signalNumber) noexcept
{
	switch (signalNumber)
	{
	case SIGSEGV: return "signal SIGSEGV (invalid memory access)";
	case SIGBUS: return "signal SIGBUS (misaligned or unmapped memory access)";
	case SIGFPE: return "signal SIGFPE (arithmetic error)";
	case SIGILL: return "signal SIGILL (illegal instruction)";
	case SIGABRT: return "signal SIGABRT (abort)";
	default: return "fatal signal";
	}
}

void onFatalSignal(int const signalNumber, siginfo_t* const information, void* const)
{
	if (!installed.handling.exchange(true))
	{
		Cause cause;
		cause.headline = describeSignal(signalNumber);
		// A code of zero or less means kill(), raise() or sigqueue() sent it: nothing in this process faulted, and si_addr means nothing.
		bool const sent = information != nullptr && information->si_code <= 0;
		if (sent)
		{
			static constexpr char sentDetail[] = "sent by kill() or raise(), not a fault in this process";
			cause.detail = sentDetail;
			cause.detailLength = sizeof(sentDetail) - 1;
		}
		else if (information != nullptr && signalNumber != SIGABRT)
		{
			cause.hasAddress = true;
			cause.address = reinterpret_cast<std::uintptr_t>(information->si_addr);
		}
		bool const written = writeReport(cause, installed.crashPath);
		announce(written, installed.crashPath);
	}
	// Hand the signal to whatever handled it before (usually the default action), so the process still dies of it: core dump, exit
	// status and any sanitizer report included. The signal is blocked while this handler runs and is delivered as it returns.
	for (std::size_t i = 0; i < fatalSignalCount; ++i)
	{
		if (fatalSignals[i] == signalNumber)
		{
			sigaction(signalNumber, &installed.previous[i], nullptr);
		}
	}
	raise(signalNumber);
}
#else
char const* describeException(DWORD const code) noexcept
{
	switch (code)
	{
	case EXCEPTION_ACCESS_VIOLATION: return "exception EXCEPTION_ACCESS_VIOLATION (invalid memory access)";
	case EXCEPTION_STACK_OVERFLOW: return "exception EXCEPTION_STACK_OVERFLOW";
	case EXCEPTION_ILLEGAL_INSTRUCTION: return "exception EXCEPTION_ILLEGAL_INSTRUCTION";
	case EXCEPTION_INT_DIVIDE_BY_ZERO: return "exception EXCEPTION_INT_DIVIDE_BY_ZERO";
	case EXCEPTION_IN_PAGE_ERROR: return "exception EXCEPTION_IN_PAGE_ERROR";
	case EXCEPTION_DATATYPE_MISALIGNMENT: return "exception EXCEPTION_DATATYPE_MISALIGNMENT";
	case EXCEPTION_PRIV_INSTRUCTION: return "exception EXCEPTION_PRIV_INSTRUCTION";
	default: return "unhandled structured exception";
	}
}

LONG WINAPI onUnhandledException(EXCEPTION_POINTERS* const exception)
{
	if (!installed.handling.exchange(true))
	{
		Cause cause;
		cause.headline = describeException(exception->ExceptionRecord->ExceptionCode);
		cause.hasAddress = true;
		cause.address = reinterpret_cast<std::uintptr_t>(exception->ExceptionRecord->ExceptionAddress);
		cause.exception = exception;
		cause.minidump = true;
		announce(writeReport(cause, installed.crashPath), installed.crashPath);
	}
	return installed.previousFilter != nullptr ? installed.previousFilter(exception) : EXCEPTION_CONTINUE_SEARCH;
}

void onAbortSignal(int)
{
	if (!installed.handling.exchange(true))
	{
		Cause cause;
		cause.headline = "abort()";
		cause.minidump = true;
		announce(writeReport(cause, installed.crashPath), installed.crashPath);
	}
	// Returning lets abort() finish terminating the process.
}
#endif

[[noreturn]] void onTerminate()
{
	if (!installed.handling.exchange(true))
	{
		// Not a signal handler: allocating the message is fine here.
		Cause cause;
		cause.headline = "std::terminate (an exception was not caught, or a noexcept function threw)";
		std::string message;
		if (std::exception_ptr const current = std::current_exception())
		{
			try
			{
				std::rethrow_exception(current);
			}
			catch (std::exception const& error)
			{
				cause.headline = "uncaught exception";
				message = error.what();
			}
			catch (...)
			{
				cause.headline = "uncaught exception of a non-standard type";
			}
		}
		cause.detail = message.c_str();
		cause.detailLength = message.size();
#if defined(_WIN32)
		cause.minidump = true;
#endif
		announce(writeReport(cause, installed.crashPath), installed.crashPath);
	}
	if (installed.previousTerminate != nullptr)
	{
		installed.previousTerminate();
	}
	std::abort();
}

template <typename Char>
void copyTerminated(Char* const destination, std::size_t const capacity, std::basic_string_view<Char> const source) noexcept
{
	std::size_t const length = std::min(source.size(), capacity - 1);
	std::copy_n(source.data(), length, destination);
	destination[length] = 0;
}

std::vector<std::filesystem::path> listReports(std::filesystem::path const& directory)
{
	std::vector<std::filesystem::path> reports;
	std::error_code error;
	if (directory.empty() || !std::filesystem::is_directory(directory, error))
	{
		return reports;
	}
	for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
	{
		std::string const name = it->path().filename().string();
		if (name.starts_with("crash-") && name.ends_with(".txt") && it->is_regular_file(error))
		{
			reports.push_back(it->path());
		}
	}
	std::sort(reports.begin(), reports.end(), [](std::filesystem::path const& a, std::filesystem::path const& b) { return a.filename() < b.filename(); });
	return reports;
}

void pruneReports(std::filesystem::path const& directory, std::size_t const keep)
{
	std::vector<std::filesystem::path> const reports = listReports(directory);
	for (std::size_t i = 0; i + keep < reports.size(); ++i)
	{
		std::error_code error;
		std::filesystem::remove(reports[i], error);
		std::filesystem::path dump = reports[i];
		std::filesystem::remove(dump.replace_extension(".dmp"), error);
	}
}

std::filesystem::path acknowledgementFile(std::filesystem::path const& directory)
{
	return directory / "acknowledged";
}

void installHandlers() noexcept
{
#if defined(_WIN32)
	// Keeps stack in reserve on this thread so the filter can still run after a stack overflow.
	ULONG guarantee = 64 * 1024;
	SetThreadStackGuarantee(&guarantee);
	installed.previousFilter = SetUnhandledExceptionFilter(onUnhandledException);
	installed.previousAbort = std::signal(SIGABRT, onAbortSignal);
#else
#if defined(LGE_CRASH_HAVE_EXECINFO)
	// backtrace() loads its unwinder on first use, which allocates: do that now rather than in a crashing process.
	void* warmUp[1];
	static_cast<void>(backtrace(warmUp, 1));
#endif
	stack_t stack {};
	stack.ss_sp = alternateStack;
	stack.ss_size = sizeof(alternateStack);
	stack.ss_flags = 0;
	installed.alternateStackInstalled = sigaltstack(&stack, &installed.previousStack) == 0;
	struct sigaction action {};
	action.sa_sigaction = onFatalSignal;
	sigemptyset(&action.sa_mask);
	action.sa_flags = SA_SIGINFO | SA_ONSTACK;
	for (std::size_t i = 0; i < fatalSignalCount; ++i)
	{
		sigaction(fatalSignals[i], &action, &installed.previous[i]);
	}
#endif
	installed.previousTerminate = std::set_terminate(onTerminate);
}

void uninstallHandlers() noexcept
{
	std::set_terminate(installed.previousTerminate);
#if defined(_WIN32)
	SetUnhandledExceptionFilter(installed.previousFilter);
	if (installed.previousAbort != SIG_ERR)
	{
		std::signal(SIGABRT, installed.previousAbort);
	}
#else
	for (std::size_t i = 0; i < fatalSignalCount; ++i)
	{
		sigaction(fatalSignals[i], &installed.previous[i], nullptr);
	}
	if (installed.alternateStackInstalled)
	{
		sigaltstack(&installed.previousStack, nullptr);
		installed.alternateStackInstalled = false;
	}
#endif
}

}

CrashReporter::CrashReporter(CrashReporterSettings settings)
	: directory_(std::move(settings.directory))
{
	if (installed.active.exchange(true))
	{
		throw std::logic_error("CrashReporter: a reporter is already installed");
	}
	installed.directory[0] = 0;
	if (!directory_.empty())
	{
		std::error_code error;
		std::filesystem::create_directories(directory_, error);
		pruneReports(directory_, settings.keepReports);
		std::filesystem::path::string_type const& native = directory_.native();
		// A path too long for the fixed buffer would be cut into a different one: leave reporting off instead.
		if (native.size() + 64 < pathCapacity)
		{
			copyTerminated<PathChar>(installed.directory, pathCapacity, native);
		}
	}
	copyTerminated<char>(installed.name, sizeof(installed.name), settings.applicationName);
	copyTerminated<char>(installed.version, sizeof(installed.version), settings.applicationVersion);
	installed.handling.store(false);
	installHandlers();
}

CrashReporter::~CrashReporter()
{
	uninstallHandlers();
	installed.directory[0] = 0;
	installed.active.store(false);
}

void CrashReporter::note(std::string_view const text) noexcept
{
	std::lock_guard<std::mutex> const lock(notes.writers);
	std::uint64_t const index = notes.written.load(std::memory_order_relaxed);
	char* const slot = notes.text[index % noteCapacity];
	std::size_t const length = std::min(text.size(), noteLength);
	for (std::size_t i = 0; i < length; ++i)
	{
		// One note, one line of the report.
		char const character = text[i];
		slot[i] = character == '\n' || character == '\r' || character == '\t' ? ' ' : character;
	}
	slot[length] = '\0';
	notes.written.store(index + 1, std::memory_order_release);
}

std::vector<std::string> CrashReporter::recentNotes()
{
	std::lock_guard<std::mutex> const lock(notes.writers);
	std::uint64_t const written = notes.written.load(std::memory_order_relaxed);
	std::uint64_t const first = written > noteCapacity ? written - noteCapacity : 0;
	std::vector<std::string> result;
	for (std::uint64_t i = first; i < written; ++i)
	{
		result.emplace_back(notes.text[i % noteCapacity]);
	}
	return result;
}

std::optional<std::filesystem::path> CrashReporter::reportFatalError(std::string_view const description) noexcept
{
	Cause cause;
	cause.headline = "fatal error reported by the application";
	cause.detail = description.data();
	cause.detailLength = description.size();
	PathChar path[pathCapacity];
	if (!writeReport(cause, path))
	{
		return std::nullopt;
	}
	try
	{
		return std::filesystem::path(path);
	}
	catch (...)
	{
		return std::nullopt;
	}
}

std::vector<std::filesystem::path> CrashReporter::unacknowledgedReports() const
{
	std::vector<std::filesystem::path> reports = listReports(directory_);
	std::string acknowledged;
	if (std::ifstream file(acknowledgementFile(directory_)); file)
	{
		std::getline(file, acknowledged);
	}
	std::erase_if(reports, [&acknowledged](std::filesystem::path const& report) { return report.filename().string() <= acknowledged; });
	return reports;
}

void CrashReporter::acknowledgeReports() const
{
	std::vector<std::filesystem::path> const reports = listReports(directory_);
	if (reports.empty())
	{
		return;
	}
	std::ofstream file(acknowledgementFile(directory_), std::ios::trunc);
	file << reports.back().filename().string() << "\n";
}

}
