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

#include "TestHarness.h"

#include "LightGameEngine/Core/Json.h"

#include <cmath>
#include <limits>
#include <string>

using namespace lge;
using namespace lge::test;

namespace
{

std::string parseError(std::string_view const text)
{
	std::string error;
	auto const value = json::tryParse(text, error);
	return value ? std::string {} : error;
}

TestCase const jsonRoundTrip {"Json: documents read back as written, members in file order", []
	{
		json::Value const v = json::parse(R"({"b": 1, "a": [true, null, "x"], "c": {"d": -2.5e-3}})");
		checkEqual(v.size(), std::size_t {3}, "three members");
		checkEqual(v.asObject()[0].first, std::string {"b"}, "first member keeps its position");
		check(v.get("a").items()[0].asBool() && v.get("a").items()[1].isNull(), "array items");
		checkNear(v.get("c").numberOr("d", 0.0), -2.5e-3, 1e-15, "nested number");
		check(json::parse(json::dump(v)) == v, "indented output parses back to the same document");
		check(json::parse(json::dumpCompact(v)) == v, "compact output parses back to the same document");
		checkEqual(json::dumpCompact(v), std::string {R"({"b":1,"a":[true,null,"x"],"c":{"d":-0.0025}})"}, "compact text");
	}};

TestCase const jsonDuplicateKeys {"Json: a repeated key keeps its first position and its last value", []
	{
		json::Value const v = json::parse(R"({"k": 1, "j": 2, "k": 3})");
		checkEqual(v.size(), std::size_t {2}, "one member per key");
		checkEqual(v.asObject()[0].first, std::string {"k"}, "first position");
		checkNear(v.numberOr("k", 0.0), 3.0, 0.0, "last value");
	}};

TestCase const jsonStrings {"Json: escapes, surrogate pairs and control characters", []
	{
		checkEqual(json::parse(R"("a\"\\\/\b\f\n\r\t")").asString(), std::string {"a\"\\/\b\f\n\r\t"}, "simple escapes");
		checkEqual(json::parse(R"("\u00e9\uD83D\uDE00")").asString(), std::string {"\xC3\xA9\xF0\x9F\x98\x80"}, "BMP and astral characters");
		check(!parseError(R"("\uD800")").empty(), "a lone high surrogate is rejected");
		check(!parseError(R"("\uDC00")").empty(), "a lone low surrogate is rejected");
		check(!parseError("\"a\nb\"").empty(), "a raw control character is rejected");
		check(!parseError(R"("\x")").empty(), "an unknown escape is rejected");
		json::Value written("tab\there \x01");
		checkEqual(json::dumpCompact(written), std::string {"\"tab\\there \\u0001\""}, "control characters are escaped on output");
	}};

TestCase const jsonNumbers {"Json: numbers are strict on input and shortest on output", []
	{
		for (char const* bad : {"01", "1.", ".5", "-", "1e", "+1", "NaN", "Infinity", "1e400"})
		{
			check(!parseError(bad).empty(), std::string {"rejects "} + bad);
		}
		checkEqual(json::dumpCompact(json::Value(0.1)), std::string {"0.1"}, "shortest round-trip text");
		checkEqual(json::dumpCompact(json::Value(-42.0)), std::string {"-42"}, "whole numbers as integers");
		checkEqual(json::dumpCompact(json::Value(9007199254740991.0)), std::string {"9007199254740991"}, "largest exact integer");
		checkEqual(json::dumpCompact(json::Value(std::numeric_limits<double>::quiet_NaN())), std::string {"null"}, "NaN as null");
		checkEqual(json::dumpCompact(json::Value(1e300)), std::string {"1e+300"}, "large numbers in exponent form");
	}};

TestCase const jsonIndices {"Json: indices are whole numbers in [0, 2^53)", []
	{
		json::Value const v = json::parse(R"({"ok": 7, "neg": -1, "frac": 1.5, "big": 9007199254740992, "huge": 1e300, "text": "7"})");
		checkEqual(v.indexOr("ok"), 7LL, "a plain index");
		for (char const* key : {"neg", "frac", "big", "huge", "text", "missing"})
		{
			checkEqual(v.indexOr(key), -1LL, std::string {"rejects "} + key);
		}
		checkEqual(v.indexOr("missing", 5), 5LL, "custom fallback");
	}};

TestCase const jsonTolerantAccess {"Json: tolerant accessors fall back instead of throwing", []
	{
		json::Value const v = json::parse(R"({"n": "not a number", "s": 3})");
		checkNear(v.numberOr("n", 4.0), 4.0, 0.0, "mistyped number");
		checkEqual(v.stringOr("s", "x"), std::string {"x"}, "mistyped string");
		check(v.get("missing").isNull() && v.get("missing").get("deeper").isNull(), "missing members chain to null");
		check(v.get("n").items().empty() && v.get("n").members().empty() && v.get("s").stringValue().empty(), "empty containers");
		checkThrows<json::ParseError>([&] { static_cast<void>(v.get("n").asNumber()); }, "strict access throws");
	}};

TestCase const jsonErrors {"Json: errors give line and column; depth and trailing text are limited", []
	{
		checkEqual(parseError("{\n  \"a\": 1\n  \"b\": 2\n}"), std::string {"line 3, column 3: expected ',' or '}'"}, "position of a missing comma");
		check(parseError("[1] x").find("after the JSON value") != std::string::npos, "trailing text");
		check(!parseError("").empty() && !parseError("[1,]").empty() && !parseError("{\"a\":1,}").empty(), "empty input and trailing commas");
		std::string deep(300, '[');
		deep += std::string(300, ']');
		check(parseError(deep).find("nesting too deep") != std::string::npos, "deep nesting is rejected");
		json::ParseOptions shallow;
		shallow.maxDepth = 400;
		std::string error;
		check(json::tryParse(deep, error, shallow).has_value(), "the depth limit is configurable");
	}};

TestCase const jsonWriterLayout {"Json: short scalar arrays, or number tables, stay on one line", []
	{
		json::Value doc = json::Value::object();
		json::Value& numbers = doc.set("numbers", json::Value::array());
		for (int i = 0; i < 20; ++i)
		{
			numbers.push(i);
		}
		doc.set("short", json::parse(R"([1, "a", true])"));
		std::string const standard = json::dump(doc);
		check(standard.find("[1, \"a\", true]") != std::string::npos, "a short scalar array is flat");
		check(standard.find("[0, 1,") == std::string::npos, "a 20-item array is broken over lines by default");
		json::WriteOptions tables;
		tables.flatNumbersOnly = true;
		std::string const table = json::dump(doc, tables);
		check(table.find("[0, 1, 2,") != std::string::npos, "number tables stay flat");
		check(table.find("[1, \"a\", true]") == std::string::npos, "mixed arrays are broken in number-table mode");
		check(standard.back() == '\n', "indented output ends with a newline");
	}};

TestCase const jsonBuilding {"Json: set and push build documents; kinds are enforced", []
	{
		json::Value v;
		v.set("a", json::Value::array()).push(2);
		check(v.isObject() && v.get("a").size() == 1, "set on null makes an object; set and push return the new value");
		v.set("a", 5);
		checkEqual(v.size(), std::size_t {1}, "set replaces");
		json::Value list;
		list.push("x");
		list.push(json::Value::array()).push(3);
		check(list.isArray() && list.size() == 2 && list.items()[1].size() == 1, "push on null makes an array");
		checkThrows<json::ParseError>([&] { list.set("k", 1); }, "an array has no members");
	}};

}
