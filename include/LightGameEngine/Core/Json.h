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

// A small JSON document model, reader and writer (RFC 8259). Objects keep their members in insertion (file) order, so
// written files are stable and diff-friendly. The reader is strict (no comments, trailing commas, NaN or unpaired
// surrogates), limits nesting depth so hostile input cannot exhaust the stack, and reports errors by line and column.

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lge::json
{

// Thrown by parse() for malformed text, and by the as...() accessors for a value of the wrong kind.
class ParseError : public std::runtime_error
{
public:
	using std::runtime_error::runtime_error;
};

class Value;

// One "key": value pair of an object.
using Member = std::pair<std::string, Value>;

class Value
{
public:
	enum class Kind
	{
		Null,
		Bool,
		Number,
		String,
		Array,
		Object
	};

	using Array = std::vector<Value>;
	using Object = std::vector<Member>;

	Value() = default;
	Value(std::nullptr_t) {}
	Value(bool const value) : kind_ {Kind::Bool}, boolean_ {value} {}
	Value(int const value) : kind_ {Kind::Number}, number_ {static_cast<double>(value)} {}
	Value(unsigned const value) : kind_ {Kind::Number}, number_ {static_cast<double>(value)} {}
	Value(long const value) : kind_ {Kind::Number}, number_ {static_cast<double>(value)} {}
	Value(unsigned long const value) : kind_ {Kind::Number}, number_ {static_cast<double>(value)} {}
	Value(long long const value) : kind_ {Kind::Number}, number_ {static_cast<double>(value)} {}
	Value(unsigned long long const value) : kind_ {Kind::Number}, number_ {static_cast<double>(value)} {}
	Value(double const value) : kind_ {Kind::Number}, number_ {value} {}
	Value(float const value) : kind_ {Kind::Number}, number_ {static_cast<double>(value)} {}
	Value(char const* const value) : kind_ {Kind::String}, string_ {value} {}
	Value(std::string value) : kind_ {Kind::String}, string_ {std::move(value)} {}
	Value(std::string_view const value) : kind_ {Kind::String}, string_ {value} {}

	[[nodiscard]] static Value array();
	[[nodiscard]] static Value object();

	[[nodiscard]] Kind kind() const noexcept { return kind_; }
	[[nodiscard]] bool isNull() const noexcept { return kind_ == Kind::Null; }
	[[nodiscard]] bool isBool() const noexcept { return kind_ == Kind::Bool; }
	[[nodiscard]] bool isNumber() const noexcept { return kind_ == Kind::Number; }
	[[nodiscard]] bool isString() const noexcept { return kind_ == Kind::String; }
	[[nodiscard]] bool isArray() const noexcept { return kind_ == Kind::Array; }
	[[nodiscard]] bool isObject() const noexcept { return kind_ == Kind::Object; }

	// Strict access: throws ParseError when the value is of another kind.
	[[nodiscard]] bool asBool() const;
	[[nodiscard]] double asNumber() const;
	[[nodiscard]] std::string const& asString() const;
	[[nodiscard]] Array const& asArray() const;
	[[nodiscard]] Array& asArray();
	[[nodiscard]] Object const& asObject() const;
	[[nodiscard]] Object& asObject();

	// Tolerant access, for reading older or hand-edited files: a value of another kind gives the fallback (or an empty
	// string, array or object) instead of throwing.
	[[nodiscard]] bool boolValue(bool fallback = false) const noexcept;
	[[nodiscard]] double numberValue(double fallback = 0.0) const noexcept;
	[[nodiscard]] std::string const& stringValue() const noexcept;
	[[nodiscard]] Array const& items() const noexcept;
	[[nodiscard]] Object const& members() const noexcept;
	// A whole number in [0, 2^53) - an index, count or size - or `fallback` for anything else (negative, fractional,
	// too large, or not a number). Converting other doubles to an integer type would be undefined behaviour.
	[[nodiscard]] long long indexValue(long long fallback = -1) const noexcept;

	// Object members. find() gives nullptr, and get() a null value, when the key is absent or this is not an object.
	[[nodiscard]] Value const* find(std::string_view key) const noexcept;
	[[nodiscard]] Value const& get(std::string_view key) const noexcept;
	[[nodiscard]] bool contains(std::string_view key) const noexcept { return find(key) != nullptr; }
	// Tolerant member access, as the value accessors above.
	[[nodiscard]] double numberOr(std::string_view key, double fallback) const noexcept;
	[[nodiscard]] bool boolOr(std::string_view key, bool fallback) const noexcept;
	[[nodiscard]] std::string stringOr(std::string_view key, std::string const& fallback = {}) const;
	[[nodiscard]] long long indexOr(std::string_view key, long long fallback = -1) const noexcept;

	// Building. set() inserts or replaces a member (keeping its first position) and push() appends an item; a null value
	// becomes an object or array on first use. Both throw ParseError on a value of another kind.
	Value& set(std::string key, Value value);
	Value& push(Value value);
	// Items of an array or members of an object; 0 for anything else.
	[[nodiscard]] std::size_t size() const noexcept;

	friend bool operator==(Value const& a, Value const& b);

private:
	Kind kind_ = Kind::Null;
	bool boolean_ = false;
	double number_ = 0.0;
	std::string string_;
	Array array_;
	Object object_;
};

struct ParseOptions
{
	// Deeper documents are rejected rather than parsed recursively.
	int maxDepth = 256;
};

// Parses a whole document; throws ParseError ("line 3, column 7: expected ',' or '}'") for malformed input, including
// anything but whitespace after the value. A repeated object key keeps its first position and its last value.
[[nodiscard]] Value parse(std::string_view text, ParseOptions const& options = {});
// As parse(), but reports failure through `error` instead of throwing.
[[nodiscard]] std::optional<Value> tryParse(std::string_view text, std::string& error, ParseOptions const& options = {});

struct WriteOptions
{
	// Spaces per nesting level; negative writes compact JSON on one line with no spaces.
	int indent = 2;
	// Arrays of at most this many scalar items stay on one line.
	std::size_t flatArrayItems = 16;
	// When true, only arrays of numbers and nulls (missing values) stay on one line, however long, so tables stay readable.
	bool flatNumbersOnly = false;
	// End the text with a newline (indented output only).
	bool finalNewline = true;
};

// Whole numbers below 2^53 are written as integers, other numbers with the shortest text that reads back as the same
// double, and non-finite numbers as null (JSON has no NaN or infinity).
[[nodiscard]] std::string dump(Value const& value, WriteOptions const& options = {});
// Compact one-line JSON, as dump() with a negative indent.
[[nodiscard]] std::string dumpCompact(Value const& value);

}
