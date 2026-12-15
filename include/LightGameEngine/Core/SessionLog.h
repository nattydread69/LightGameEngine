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

#include <filesystem>
#include <memory>

namespace lge
{

// Copies everything written to std::cerr and std::clog into a log file for the session, while still writing it to the terminal. A GUI
// program on Windows usually has no console, so without this its warnings and errors are lost. Each line in the file starts with the
// seconds since the log opened, and each line also becomes a CrashReporter note, so a crash report shows the last things the program
// said.
//
// Opening a log renames the previous session's file to <name>.previous<extension> first, so the log of a session that crashed survives
// one restart. If the file cannot be opened the streams are left alone (active() is false). The destructor restores the streams.
// Writes are serialised by a mutex: not for real-time threads.
class SessionLog
{
public:
	explicit SessionLog(std::filesystem::path file);
	~SessionLog();
	SessionLog(SessionLog const&) = delete;
	SessionLog& operator=(SessionLog const&) = delete;

	[[nodiscard]] bool active() const noexcept;
	[[nodiscard]] std::filesystem::path const& file() const noexcept;
	// Where the previous session's log was moved to (it may not exist).
	[[nodiscard]] std::filesystem::path previousFile() const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

}
