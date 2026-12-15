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

#include "LightGameEngine/Core/SessionLog.h"

#include "LightGameEngine/Core/CrashReporter.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <mutex>
#include <streambuf>
#include <string>
#include <system_error>

namespace lge
{

namespace
{

// Passes every character on to the stream's original buffer and keeps a copy of each finished line for the log.
class TeeBuffer final : public std::streambuf
{
public:
	TeeBuffer(std::streambuf* const original, std::ofstream& file, std::mutex& mutex, std::chrono::steady_clock::time_point const start)
		: original_(original), file_(file), mutex_(mutex), start_(start)
	{
	}

	// Writes a line that was left without its newline (the program ended mid-line).
	void finish()
	{
		std::lock_guard<std::mutex> const lock(mutex_);
		if (!line_.empty())
		{
			emitLine();
		}
	}

protected:
	int_type overflow(int_type const character) override
	{
		if (traits_type::eq_int_type(character, traits_type::eof()))
		{
			return traits_type::not_eof(character);
		}
		char const value = traits_type::to_char_type(character);
		std::lock_guard<std::mutex> const lock(mutex_);
		accept(&value, 1);
		return character;
	}

	std::streamsize xsputn(char const* const text, std::streamsize const count) override
	{
		std::lock_guard<std::mutex> const lock(mutex_);
		accept(text, count);
		return count;
	}

	int sync() override
	{
		std::lock_guard<std::mutex> const lock(mutex_);
		file_.flush();
		return original_ != nullptr ? original_->pubsync() : 0;
	}

private:
	void accept(char const* const text, std::streamsize const count)
	{
		if (original_ != nullptr)
		{
			original_->sputn(text, count);
		}
		for (std::streamsize i = 0; i < count; ++i)
		{
			if (text[i] == '\n')
			{
				emitLine();
			}
			else
			{
				line_ += text[i];
			}
		}
	}

	void emitLine()
	{
		double const seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
		char stamp[32];
		std::snprintf(stamp, sizeof(stamp), "[%9.3f] ", seconds);
		file_ << stamp << line_ << '\n';
		// Flushed per line so the log is complete up to the moment of a crash.
		file_.flush();
		if (!line_.empty())
		{
			CrashReporter::note(line_);
		}
		line_.clear();
	}

	std::streambuf* original_;
	std::ofstream& file_;
	std::mutex& mutex_;
	std::chrono::steady_clock::time_point start_;
	std::string line_;
};

}

struct SessionLog::Impl
{
	std::filesystem::path path;
	std::ofstream file;
	// Shared by both streams so their lines do not interleave mid-line in the file.
	std::mutex mutex;
	std::unique_ptr<TeeBuffer> errorTee;
	std::unique_ptr<TeeBuffer> logTee;
	std::streambuf* originalError = nullptr;
	std::streambuf* originalLog = nullptr;
};

SessionLog::SessionLog(std::filesystem::path file)
	: impl_(std::make_unique<Impl>())
{
	impl_->path = std::move(file);
	std::error_code error;
	if (impl_->path.has_parent_path())
	{
		std::filesystem::create_directories(impl_->path.parent_path(), error);
	}
	if (std::filesystem::exists(impl_->path, error))
	{
		std::filesystem::rename(impl_->path, previousFile(), error);
	}
	impl_->file.open(impl_->path, std::ios::out | std::ios::trunc);
	if (!impl_->file)
	{
		return;
	}
	auto const start = std::chrono::steady_clock::now();
	impl_->originalError = std::cerr.rdbuf();
	impl_->originalLog = std::clog.rdbuf();
	impl_->errorTee = std::make_unique<TeeBuffer>(impl_->originalError, impl_->file, impl_->mutex, start);
	impl_->logTee = std::make_unique<TeeBuffer>(impl_->originalLog, impl_->file, impl_->mutex, start);
	std::cerr.rdbuf(impl_->errorTee.get());
	std::clog.rdbuf(impl_->logTee.get());
}

SessionLog::~SessionLog()
{
	if (!active())
	{
		return;
	}
	std::cerr.flush();
	std::clog.flush();
	impl_->errorTee->finish();
	impl_->logTee->finish();
	std::cerr.rdbuf(impl_->originalError);
	std::clog.rdbuf(impl_->originalLog);
}

bool SessionLog::active() const noexcept
{
	return impl_->errorTee != nullptr;
}

std::filesystem::path const& SessionLog::file() const noexcept
{
	return impl_->path;
}

std::filesystem::path SessionLog::previousFile() const
{
	std::filesystem::path previous = impl_->path;
	previous.replace_filename(impl_->path.stem().string() + ".previous" + impl_->path.extension().string());
	return previous;
}

}
