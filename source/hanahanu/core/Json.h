/*
*	JSON values, parser and writer (settings files, game manifests, dev tool layouts).
*
*	Objects keep their key order (files written back stay diffable). Numbers are doubles; integers up to 2^53 are exact.
*	The parser accepts standard JSON plus `//` line comments (hand-edited settings files).
*/

#pragma once

#include "hanahanu/core/Types.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>


namespace hanahanu
{

	class JsonValue
	{
	public:
		enum class Type : uint8
		{
			Null,
			Bool,
			Number,
			String,
			Array,
			Object,
		};

		using Array = std::vector<JsonValue>;
		using Object = std::vector<std::pair<std::string, JsonValue>>;

	public:
		JsonValue() = default;
		JsonValue(std::nullptr_t)				{}
		JsonValue(bool value)					: mType(Type::Bool), mBool(value) {}
		JsonValue(int value)					: mType(Type::Number), mNumber(value) {}
		JsonValue(int64 value)					: mType(Type::Number), mNumber(static_cast<double>(value)) {}
		JsonValue(double value)					: mType(Type::Number), mNumber(value) {}
		JsonValue(const char* value)			: mType(Type::String), mString(value) {}
		JsonValue(std::string value)			: mType(Type::String), mString(std::move(value)) {}
		JsonValue(std::string_view value)		: mType(Type::String), mString(value) {}

		static JsonValue makeArray()	{ JsonValue value; value.mType = Type::Array; return value; }
		static JsonValue makeObject()	{ JsonValue value; value.mType = Type::Object; return value; }

		Type getType() const		{ return mType; }
		bool isNull() const			{ return mType == Type::Null; }
		bool isBool() const			{ return mType == Type::Bool; }
		bool isNumber() const		{ return mType == Type::Number; }
		bool isString() const		{ return mType == Type::String; }
		bool isArray() const		{ return mType == Type::Array; }
		bool isObject() const		{ return mType == Type::Object; }

		// Typed access with a fallback for another type
		bool asBool(bool fallback = false) const;
		double asNumber(double fallback = 0.0) const;
		int64 asInt(int64 fallback = 0) const;
		const std::string& asString() const;		// empty for another type

		// Arrays (an empty array for another type)
		const Array& getArray() const;
		Array& getArray();							// makes this an array if it isn't one
		void push(JsonValue value);

		// Objects
		const Object& getObject() const;			// empty for another type
		const JsonValue* find(std::string_view key) const;
		JsonValue& operator[](std::string_view key);	// makes this an object if it isn't one; adds the key if missing
														// (adding a key invalidates references to other members)
		void remove(std::string_view key);

		// Members with a fallback (missing key or wrong type)
		bool getBool(std::string_view key, bool fallback) const;
		double getNumber(std::string_view key, double fallback) const;
		int64 getInt(std::string_view key, int64 fallback) const;
		std::string getString(std::string_view key, std::string_view fallback) const;

		bool operator==(const JsonValue& other) const;

	private:
		Type mType = Type::Null;
		bool mBool = false;
		double mNumber = 0.0;
		std::string mString;
		Array mArray;
		Object mObject;
	};

	namespace json
	{
		// Returns false with a message ("line 3, column 7: expected ':'") on a syntax error
		bool parse(std::string_view text, JsonValue& outValue, std::string* outError = nullptr);

		// Indented with tabs (indent = true) or on one line
		std::string write(const JsonValue& value, bool indent = true);
	}

}
