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

#include "LightGameEngine/Core/Json.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace lge::json
{

namespace
{

// Every integer below 2^53 is exactly representable as a double.
constexpr double kExactIntegerLimit = 9007199254740992.0;

void appendUtf8(std::string& out, unsigned const codepoint)
{
	if (codepoint < 0x80)
	{
		out.push_back(static_cast<char>(codepoint));
	}
	else if (codepoint < 0x800)
	{
		out.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
		out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
	}
	else if (codepoint < 0x10000)
	{
		out.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
		out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
		out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
	}
	else
	{
		out.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
		out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
		out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
		out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
	}
}

class Parser
{
public:
	Parser(std::string_view const text, ParseOptions const& options) : text_ {text}, options_ {options} {}

	Value parseDocument()
	{
		skipSpace();
		Value value = parseValue(0);
		skipSpace();
		if (position_ != text_.size())
		{
			fail("unexpected characters after the JSON value", position_);
		}
		return value;
	}

private:
	[[noreturn]] void fail(char const* const message, std::size_t const offset) const
	{
		std::size_t line = 1;
		std::size_t column = 1;
		for (std::size_t i = 0; i < offset && i < text_.size(); ++i)
		{
			if (text_[i] == '\n')
			{
				++line;
				column = 1;
			}
			else
			{
				++column;
			}
		}
		throw ParseError("line " + std::to_string(line) + ", column " + std::to_string(column) + ": " + message);
	}

	void skipSpace()
	{
		while (position_ < text_.size())
		{
			char const c = text_[position_];
			if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
			{
				break;
			}
			++position_;
		}
	}

	[[nodiscard]] char peek() const
	{
		if (position_ >= text_.size())
		{
			fail("unexpected end of input", position_);
		}
		return text_[position_];
	}

	void expect(char const c, char const* const message)
	{
		if (peek() != c)
		{
			fail(message, position_);
		}
		++position_;
	}

	bool consumeLiteral(std::string_view const literal)
	{
		if (text_.substr(position_, literal.size()) == literal)
		{
			position_ += literal.size();
			return true;
		}
		return false;
	}

	Value parseValue(int const depth)
	{
		if (depth > options_.maxDepth)
		{
			fail("nesting too deep", position_);
		}
		char const c = peek();
		if (c == '{')
		{
			return parseObject(depth);
		}
		if (c == '[')
		{
			return parseArray(depth);
		}
		if (c == '"')
		{
			return Value(parseString());
		}
		if (consumeLiteral("true"))
		{
			return Value(true);
		}
		if (consumeLiteral("false"))
		{
			return Value(false);
		}
		if (consumeLiteral("null"))
		{
			return Value();
		}
		return parseNumber();
	}

	Value parseObject(int const depth)
	{
		expect('{', "expected '{'");
		Value result = Value::object();
		skipSpace();
		if (peek() == '}')
		{
			++position_;
			return result;
		}
		while (true)
		{
			skipSpace();
			if (peek() != '"')
			{
				fail("expected a string key", position_);
			}
			std::string key = parseString();
			skipSpace();
			expect(':', "expected ':'");
			skipSpace();
			result.set(std::move(key), parseValue(depth + 1));
			skipSpace();
			char const c = peek();
			if (c == '}')
			{
				++position_;
				return result;
			}
			if (c != ',')
			{
				fail("expected ',' or '}'", position_);
			}
			++position_;
		}
	}

	Value parseArray(int const depth)
	{
		expect('[', "expected '['");
		Value result = Value::array();
		skipSpace();
		if (peek() == ']')
		{
			++position_;
			return result;
		}
		while (true)
		{
			skipSpace();
			result.push(parseValue(depth + 1));
			skipSpace();
			char const c = peek();
			if (c == ']')
			{
				++position_;
				return result;
			}
			if (c != ',')
			{
				fail("expected ',' or ']'", position_);
			}
			++position_;
		}
	}

	unsigned parseHex4()
	{
		if (position_ + 4 > text_.size())
		{
			fail("truncated \\u escape", position_);
		}
		unsigned value = 0;
		for (int i = 0; i < 4; ++i)
		{
			char const c = text_[position_];
			value <<= 4;
			if (c >= '0' && c <= '9')
			{
				value |= static_cast<unsigned>(c - '0');
			}
			else if (c >= 'a' && c <= 'f')
			{
				value |= static_cast<unsigned>(c - 'a' + 10);
			}
			else if (c >= 'A' && c <= 'F')
			{
				value |= static_cast<unsigned>(c - 'A' + 10);
			}
			else
			{
				fail("invalid \\u escape", position_);
			}
			++position_;
		}
		return value;
	}

	std::string parseString()
	{
		expect('"', "expected '\"'");
		std::string out;
		while (true)
		{
			char const c = peek();
			if (c == '"')
			{
				++position_;
				return out;
			}
			if (static_cast<unsigned char>(c) < 0x20)
			{
				fail("control character in a string", position_);
			}
			++position_;
			if (c != '\\')
			{
				out.push_back(c);
				continue;
			}
			char const escape = peek();
			++position_;
			switch (escape)
			{
			case '"': out.push_back('"'); break;
			case '\\': out.push_back('\\'); break;
			case '/': out.push_back('/'); break;
			case 'b': out.push_back('\b'); break;
			case 'f': out.push_back('\f'); break;
			case 'n': out.push_back('\n'); break;
			case 'r': out.push_back('\r'); break;
			case 't': out.push_back('\t'); break;
			case 'u':
			{
				unsigned codepoint = parseHex4();
				if (codepoint >= 0xD800 && codepoint <= 0xDBFF)
				{
					if (!consumeLiteral("\\u"))
					{
						fail("unpaired surrogate", position_);
					}
					unsigned const low = parseHex4();
					if (low < 0xDC00 || low > 0xDFFF)
					{
						fail("invalid low surrogate", position_);
					}
					codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (low - 0xDC00);
				}
				else if (codepoint >= 0xDC00 && codepoint <= 0xDFFF)
				{
					fail("unpaired surrogate", position_);
				}
				appendUtf8(out, codepoint);
				break;
			}
			default: fail("invalid escape", position_ - 1);
			}
		}
	}

	Value parseNumber()
	{
		std::size_t const start = position_;
		if (position_ < text_.size() && text_[position_] == '-')
		{
			++position_;
		}
		auto const digits = [&]()
		{
			std::size_t count = 0;
			while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9')
			{
				++position_;
				++count;
			}
			return count;
		};
		if (position_ < text_.size() && text_[position_] == '0')
		{
			++position_;
		}
		else if (digits() == 0)
		{
			fail("invalid value", start);
		}
		if (position_ < text_.size() && text_[position_] == '.')
		{
			++position_;
			if (digits() == 0)
			{
				fail("invalid fraction", position_);
			}
		}
		if (position_ < text_.size() && (text_[position_] == 'e' || text_[position_] == 'E'))
		{
			++position_;
			if (position_ < text_.size() && (text_[position_] == '+' || text_[position_] == '-'))
			{
				++position_;
			}
			if (digits() == 0)
			{
				fail("invalid exponent", position_);
			}
		}
		std::string const token(text_.substr(start, position_ - start));
		double const value = std::strtod(token.c_str(), nullptr);
		if (!std::isfinite(value))
		{
			fail("number out of range", start);
		}
		return Value(value);
	}

	std::string_view text_;
	ParseOptions options_;
	std::size_t position_ = 0;
};

void writeString(std::string& out, std::string const& text)
{
	out.push_back('"');
	for (char const character : text)
	{
		auto const c = static_cast<unsigned char>(character);
		switch (c)
		{
		case '"': out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		case '\b': out += "\\b"; break;
		case '\f': out += "\\f"; break;
		default:
			if (c < 0x20)
			{
				char buffer[8];
				std::snprintf(buffer, sizeof buffer, "\\u%04x", static_cast<unsigned>(c));
				out += buffer;
			}
			else
			{
				out.push_back(static_cast<char>(c));
			}
		}
	}
	out.push_back('"');
}

void writeNumber(std::string& out, double const value)
{
	if (!std::isfinite(value))
	{
		out += "null";
		return;
	}
	if (value == std::floor(value) && std::fabs(value) < kExactIntegerLimit)
	{
		out += std::to_string(static_cast<long long>(value));
		return;
	}
	// The shortest text that reads back as the same double.
	char buffer[40];
	auto const result = std::to_chars(buffer, buffer + sizeof buffer, value);
	out.append(buffer, result.ptr);
}

bool staysFlat(Value::Array const& items, WriteOptions const& options)
{
	if (options.flatNumbersOnly)
	{
		for (Value const& item : items)
		{
			if (!item.isNumber() && !item.isNull())
			{
				return false;
			}
		}
		return true;
	}
	if (items.size() > options.flatArrayItems)
	{
		return false;
	}
	for (Value const& item : items)
	{
		if (item.isArray() || item.isObject())
		{
			return false;
		}
	}
	return true;
}

void writeValue(std::string& out, Value const& value, WriteOptions const& options, int const level)
{
	int const indent = options.indent;
	auto const newline = [&](int const depth)
	{
		if (indent >= 0)
		{
			out.push_back('\n');
			out.append(static_cast<std::size_t>(depth * indent), ' ');
		}
	};
	switch (value.kind())
	{
	case Value::Kind::Null: out += "null"; break;
	case Value::Kind::Bool: out += value.asBool() ? "true" : "false"; break;
	case Value::Kind::Number: writeNumber(out, value.asNumber()); break;
	case Value::Kind::String: writeString(out, value.asString()); break;
	case Value::Kind::Array:
	{
		Value::Array const& items = value.asArray();
		if (items.empty())
		{
			out += "[]";
			break;
		}
		bool const flat = staysFlat(items, options);
		out.push_back('[');
		for (std::size_t i = 0; i < items.size(); ++i)
		{
			if (i > 0)
			{
				out += flat && indent >= 0 ? ", " : ",";
			}
			if (!flat)
			{
				newline(level + 1);
			}
			writeValue(out, items[i], options, level + 1);
		}
		if (!flat)
		{
			newline(level);
		}
		out.push_back(']');
		break;
	}
	case Value::Kind::Object:
	{
		Value::Object const& members = value.asObject();
		if (members.empty())
		{
			out += "{}";
			break;
		}
		out.push_back('{');
		for (std::size_t i = 0; i < members.size(); ++i)
		{
			if (i > 0)
			{
				out.push_back(',');
			}
			newline(level + 1);
			writeString(out, members[i].first);
			out += indent >= 0 ? ": " : ":";
			writeValue(out, members[i].second, options, level + 1);
		}
		newline(level);
		out.push_back('}');
		break;
	}
	}
}

Value const& nullValue() noexcept
{
	static Value const null;
	return null;
}

}

Value Value::array()
{
	Value value;
	value.kind_ = Kind::Array;
	return value;
}

Value Value::object()
{
	Value value;
	value.kind_ = Kind::Object;
	return value;
}

bool Value::asBool() const
{
	if (kind_ != Kind::Bool)
	{
		throw ParseError("JSON value is not a boolean");
	}
	return boolean_;
}

double Value::asNumber() const
{
	if (kind_ != Kind::Number)
	{
		throw ParseError("JSON value is not a number");
	}
	return number_;
}

std::string const& Value::asString() const
{
	if (kind_ != Kind::String)
	{
		throw ParseError("JSON value is not a string");
	}
	return string_;
}

Value::Array const& Value::asArray() const
{
	if (kind_ != Kind::Array)
	{
		throw ParseError("JSON value is not an array");
	}
	return array_;
}

Value::Array& Value::asArray()
{
	if (kind_ != Kind::Array)
	{
		throw ParseError("JSON value is not an array");
	}
	return array_;
}

Value::Object const& Value::asObject() const
{
	if (kind_ != Kind::Object)
	{
		throw ParseError("JSON value is not an object");
	}
	return object_;
}

Value::Object& Value::asObject()
{
	if (kind_ != Kind::Object)
	{
		throw ParseError("JSON value is not an object");
	}
	return object_;
}

bool Value::boolValue(bool const fallback) const noexcept
{
	return kind_ == Kind::Bool ? boolean_ : fallback;
}

double Value::numberValue(double const fallback) const noexcept
{
	return kind_ == Kind::Number ? number_ : fallback;
}

std::string const& Value::stringValue() const noexcept
{
	static std::string const empty;
	return kind_ == Kind::String ? string_ : empty;
}

Value::Array const& Value::items() const noexcept
{
	static Array const empty;
	return kind_ == Kind::Array ? array_ : empty;
}

Value::Object const& Value::members() const noexcept
{
	static Object const empty;
	return kind_ == Kind::Object ? object_ : empty;
}

long long Value::indexValue(long long const fallback) const noexcept
{
	if (kind_ != Kind::Number || !(number_ >= 0.0 && number_ < kExactIntegerLimit) || number_ != std::floor(number_))
	{
		return fallback;
	}
	return static_cast<long long>(number_);
}

Value const* Value::find(std::string_view const key) const noexcept
{
	if (kind_ != Kind::Object)
	{
		return nullptr;
	}
	for (Member const& member : object_)
	{
		if (member.first == key)
		{
			return &member.second;
		}
	}
	return nullptr;
}

Value const& Value::get(std::string_view const key) const noexcept
{
	Value const* const found = find(key);
	return found != nullptr ? *found : nullValue();
}

double Value::numberOr(std::string_view const key, double const fallback) const noexcept
{
	return get(key).numberValue(fallback);
}

bool Value::boolOr(std::string_view const key, bool const fallback) const noexcept
{
	return get(key).boolValue(fallback);
}

std::string Value::stringOr(std::string_view const key, std::string const& fallback) const
{
	Value const& found = get(key);
	return found.isString() ? found.string_ : fallback;
}

long long Value::indexOr(std::string_view const key, long long const fallback) const noexcept
{
	return get(key).indexValue(fallback);
}

Value& Value::set(std::string key, Value value)
{
	if (kind_ == Kind::Null)
	{
		kind_ = Kind::Object;
	}
	if (kind_ != Kind::Object)
	{
		throw ParseError("JSON value is not an object");
	}
	for (Member& member : object_)
	{
		if (member.first == key)
		{
			member.second = std::move(value);
			return member.second;
		}
	}
	object_.emplace_back(std::move(key), std::move(value));
	return object_.back().second;
}

Value& Value::push(Value value)
{
	if (kind_ == Kind::Null)
	{
		kind_ = Kind::Array;
	}
	if (kind_ != Kind::Array)
	{
		throw ParseError("JSON value is not an array");
	}
	array_.push_back(std::move(value));
	return array_.back();
}

std::size_t Value::size() const noexcept
{
	if (kind_ == Kind::Array)
	{
		return array_.size();
	}
	if (kind_ == Kind::Object)
	{
		return object_.size();
	}
	return 0;
}

bool operator==(Value const& a, Value const& b)
{
	if (a.kind_ != b.kind_)
	{
		return false;
	}
	switch (a.kind_)
	{
	case Value::Kind::Null: return true;
	case Value::Kind::Bool: return a.boolean_ == b.boolean_;
	case Value::Kind::Number: return a.number_ == b.number_;
	case Value::Kind::String: return a.string_ == b.string_;
	case Value::Kind::Array: return a.array_ == b.array_;
	case Value::Kind::Object: return a.object_ == b.object_;
	}
	return false;
}

Value parse(std::string_view const text, ParseOptions const& options)
{
	return Parser(text, options).parseDocument();
}

std::optional<Value> tryParse(std::string_view const text, std::string& error, ParseOptions const& options)
{
	try
	{
		return parse(text, options);
	}
	catch (ParseError const& e)
	{
		error = e.what();
		return std::nullopt;
	}
}

std::string dump(Value const& value, WriteOptions const& options)
{
	std::string out;
	writeValue(out, value, options, 0);
	if (options.indent >= 0 && options.finalNewline)
	{
		out.push_back('\n');
	}
	return out;
}

std::string dumpCompact(Value const& value)
{
	WriteOptions options;
	options.indent = -1;
	return dump(value, options);
}

}
