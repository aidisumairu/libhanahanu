/*
*	JSON values, parser and writer (see Json.h).
*/

#include "hanahanu/core/Json.h"

#include <charconv>
#include <cmath>
#include <format>


namespace hanahanu
{

	namespace
	{
		const std::string EMPTY_STRING;
		const JsonValue::Array EMPTY_ARRAY;
		const JsonValue::Object EMPTY_OBJECT;


		class Parser
		{
		public:
			explicit Parser(std::string_view text) : mText(text) {}

			bool parseDocument(JsonValue& outValue, std::string* outError)
			{
				skipWhitespace();
				if (!parseValue(outValue, 0))
				{
					if (nullptr != outError)
						*outError = mError;
					return false;
				}
				skipWhitespace();
				if (mPosition != mText.size())
				{
					fail("unexpected text after the value");
					if (nullptr != outError)
						*outError = mError;
					return false;
				}
				return true;
			}

		private:
			static const constexpr int MAX_DEPTH = 256;

			bool fail(std::string_view message)
			{
				if (!mError.empty())
					return false;
				int line = 1;
				int column = 1;
				for (size_t i = 0; i < mPosition && i < mText.size(); ++i)
				{
					if (mText[i] == '\n')
					{
						++line;
						column = 1;
					}
					else
					{
						++column;
					}
				}
				mError = std::format("line {}, column {}: {}", line, column, message);
				return false;
			}

			bool atEnd() const		{ return mPosition >= mText.size(); }
			char peek() const		{ return atEnd() ? '\0' : mText[mPosition]; }

			void skipWhitespace()
			{
				while (!atEnd())
				{
					const char ch = mText[mPosition];
					if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r')
					{
						++mPosition;
					}
					else if (ch == '/' && mPosition + 1 < mText.size() && mText[mPosition + 1] == '/')
					{
						while (!atEnd() && mText[mPosition] != '\n')
							++mPosition;
					}
					else
					{
						break;
					}
				}
			}

			bool consumeWord(std::string_view word)
			{
				if (mText.substr(mPosition, word.size()) != word)
					return false;
				mPosition += word.size();
				return true;
			}

			bool parseValue(JsonValue& outValue, int depth)
			{
				if (depth > MAX_DEPTH)
					return fail("nested too deeply");

				switch (peek())
				{
					case '{':	return parseObject(outValue, depth);
					case '[':	return parseArray(outValue, depth);
					case '"':
					{
						std::string text;
						if (!parseString(text))
							return false;
						outValue = JsonValue(std::move(text));
						return true;
					}
					case 't':
						if (!consumeWord("true"))
							return fail("expected 'true'");
						outValue = JsonValue(true);
						return true;
					case 'f':
						if (!consumeWord("false"))
							return fail("expected 'false'");
						outValue = JsonValue(false);
						return true;
					case 'n':
						if (!consumeWord("null"))
							return fail("expected 'null'");
						outValue = JsonValue();
						return true;
					default:
						return parseNumber(outValue);
				}
			}

			bool parseObject(JsonValue& outValue, int depth)
			{
				++mPosition;	// '{'
				outValue = JsonValue::makeObject();
				skipWhitespace();
				if (peek() == '}')
				{
					++mPosition;
					return true;
				}
				while (true)
				{
					skipWhitespace();
					if (peek() != '"')
						return fail("expected a key string");
					std::string key;
					if (!parseString(key))
						return false;
					skipWhitespace();
					if (peek() != ':')
						return fail("expected ':'");
					++mPosition;
					skipWhitespace();
					JsonValue member;
					if (!parseValue(member, depth + 1))
						return false;
					outValue[key] = std::move(member);		// a repeated key: the last one counts
					skipWhitespace();
					if (peek() == ',')
					{
						++mPosition;
						continue;
					}
					if (peek() == '}')
					{
						++mPosition;
						return true;
					}
					return fail("expected ',' or '}'");
				}
			}

			bool parseArray(JsonValue& outValue, int depth)
			{
				++mPosition;	// '['
				outValue = JsonValue::makeArray();
				skipWhitespace();
				if (peek() == ']')
				{
					++mPosition;
					return true;
				}
				while (true)
				{
					skipWhitespace();
					JsonValue element;
					if (!parseValue(element, depth + 1))
						return false;
					outValue.push(std::move(element));
					skipWhitespace();
					if (peek() == ',')
					{
						++mPosition;
						continue;
					}
					if (peek() == ']')
					{
						++mPosition;
						return true;
					}
					return fail("expected ',' or ']'");
				}
			}

			static void appendUtf8(std::string& text, uint32 codePoint)
			{
				if (codePoint < 0x80)
				{
					text += static_cast<char>(codePoint);
				}
				else if (codePoint < 0x800)
				{
					text += static_cast<char>(0xC0 | (codePoint >> 6));
					text += static_cast<char>(0x80 | (codePoint & 0x3F));
				}
				else if (codePoint < 0x10000)
				{
					text += static_cast<char>(0xE0 | (codePoint >> 12));
					text += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
					text += static_cast<char>(0x80 | (codePoint & 0x3F));
				}
				else
				{
					text += static_cast<char>(0xF0 | (codePoint >> 18));
					text += static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F));
					text += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
					text += static_cast<char>(0x80 | (codePoint & 0x3F));
				}
			}

			bool parseHex4(uint32& outValue)
			{
				if (mPosition + 4 > mText.size())
					return fail("incomplete \\u escape");
				uint32 value = 0;
				const auto [pointer, error] = std::from_chars(mText.data() + mPosition, mText.data() + mPosition + 4, value, 16);
				if (error != std::errc() || pointer != mText.data() + mPosition + 4)
					return fail("bad \\u escape");
				mPosition += 4;
				outValue = value;
				return true;
			}

			bool parseString(std::string& outText)
			{
				++mPosition;	// '"'
				outText.clear();
				while (true)
				{
					if (atEnd())
						return fail("unterminated string");
					const char ch = mText[mPosition++];
					if (ch == '"')
						return true;
					if (static_cast<uint8>(ch) < 0x20)
						return fail("control character in a string");
					if (ch != '\\')
					{
						outText += ch;
						continue;
					}

					if (atEnd())
						return fail("unterminated string");
					const char escape = mText[mPosition++];
					switch (escape)
					{
						case '"':	outText += '"';  break;
						case '\\':	outText += '\\'; break;
						case '/':	outText += '/';  break;
						case 'b':	outText += '\b'; break;
						case 'f':	outText += '\f'; break;
						case 'n':	outText += '\n'; break;
						case 'r':	outText += '\r'; break;
						case 't':	outText += '\t'; break;
						case 'u':
						{
							uint32 codePoint;
							if (!parseHex4(codePoint))
								return false;
							if (codePoint >= 0xD800 && codePoint < 0xDC00)
							{
								// Surrogate pair
								uint32 low;
								if (!consumeWord("\\u") || !parseHex4(low) || low < 0xDC00 || low >= 0xE000)
									return fail("bad surrogate pair");
								codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
							}
							appendUtf8(outText, codePoint);
							break;
						}
						default:
							return fail("bad escape sequence");
					}
				}
			}

			bool parseNumber(JsonValue& outValue)
			{
				const size_t start = mPosition;
				if (peek() == '-')
					++mPosition;
				while (!atEnd() && ((peek() >= '0' && peek() <= '9') || peek() == '.' || peek() == 'e' || peek() == 'E' || peek() == '+' || peek() == '-'))
					++mPosition;
				if (mPosition == start)
					return fail("expected a value");

				double value = 0.0;
				const auto [pointer, error] = std::from_chars(mText.data() + start, mText.data() + mPosition, value);
				if (error != std::errc() || pointer != mText.data() + mPosition)
				{
					mPosition = start;
					return fail("bad number");
				}
				outValue = JsonValue(value);
				return true;
			}

		private:
			std::string_view mText;
			size_t mPosition = 0;
			std::string mError;
		};


		void writeString(std::string& out, std::string_view text)
		{
			out += '"';
			for (const char ch : text)
			{
				switch (ch)
				{
					case '"':	out += "\\\""; break;
					case '\\':	out += "\\\\"; break;
					case '\b':	out += "\\b";  break;
					case '\f':	out += "\\f";  break;
					case '\n':	out += "\\n";  break;
					case '\r':	out += "\\r";  break;
					case '\t':	out += "\\t";  break;
					default:
						if (static_cast<uint8>(ch) < 0x20)
							out += std::format("\\u{:04x}", static_cast<int>(ch));
						else
							out += ch;		// UTF-8 passes through
				}
			}
			out += '"';
		}

		void writeNumber(std::string& out, double value)
		{
			if (!std::isfinite(value))
			{
				out += "null";		// JSON has no NaN / infinity
				return;
			}
			if (value == std::floor(value) && std::fabs(value) < 9007199254740992.0)
			{
				out += std::format("{}", static_cast<int64>(value));
				return;
			}
			char buffer[32];
			const auto [pointer, error] = std::to_chars(buffer, buffer + sizeof(buffer), value);		// shortest round-trip form
			out.append(buffer, pointer);
		}

		void writeValue(std::string& out, const JsonValue& value, bool indent, int depth)
		{
			auto newLine = [&](int level)
			{
				if (indent)
				{
					out += '\n';
					out.append(static_cast<size_t>(level), '\t');
				}
			};

			switch (value.getType())
			{
				case JsonValue::Type::Null:		out += "null"; break;
				case JsonValue::Type::Bool:		out += value.asBool() ? "true" : "false"; break;
				case JsonValue::Type::Number:	writeNumber(out, value.asNumber()); break;
				case JsonValue::Type::String:	writeString(out, value.asString()); break;

				case JsonValue::Type::Array:
				{
					const JsonValue::Array& array = value.getArray();
					if (array.empty())
					{
						out += "[]";
						break;
					}
					// Arrays of plain values stay on one line ("Up": ["Up", "W"])
					bool simple = true;
					for (const JsonValue& element : array)
						simple = simple && !element.isArray() && !element.isObject();
					out += '[';
					for (size_t i = 0; i < array.size(); ++i)
					{
						if (i > 0)
							out += simple ? ", " : ",";
						if (!simple)
							newLine(depth + 1);
						writeValue(out, array[i], indent, depth + 1);
					}
					if (!simple)
						newLine(depth);
					out += ']';
					break;
				}

				case JsonValue::Type::Object:
				{
					const JsonValue::Object& object = value.getObject();
					if (object.empty())
					{
						out += "{}";
						break;
					}
					out += '{';
					for (size_t i = 0; i < object.size(); ++i)
					{
						if (i > 0)
							out += ',';
						newLine(depth + 1);
						writeString(out, object[i].first);
						out += indent ? ": " : ":";
						writeValue(out, object[i].second, indent, depth + 1);
					}
					newLine(depth);
					out += '}';
					break;
				}
			}
		}
	}


	bool JsonValue::asBool(bool fallback) const
	{
		return (mType == Type::Bool) ? mBool : fallback;
	}

	double JsonValue::asNumber(double fallback) const
	{
		return (mType == Type::Number) ? mNumber : fallback;
	}

	int64 JsonValue::asInt(int64 fallback) const
	{
		return (mType == Type::Number) ? static_cast<int64>(std::llround(mNumber)) : fallback;
	}

	const std::string& JsonValue::asString() const
	{
		return (mType == Type::String) ? mString : EMPTY_STRING;
	}

	const JsonValue::Array& JsonValue::getArray() const
	{
		return (mType == Type::Array) ? mArray : EMPTY_ARRAY;
	}

	JsonValue::Array& JsonValue::getArray()
	{
		if (mType != Type::Array)
			*this = makeArray();
		return mArray;
	}

	void JsonValue::push(JsonValue value)
	{
		getArray().push_back(std::move(value));
	}

	const JsonValue::Object& JsonValue::getObject() const
	{
		return (mType == Type::Object) ? mObject : EMPTY_OBJECT;
	}

	const JsonValue* JsonValue::find(std::string_view key) const
	{
		if (mType != Type::Object)
			return nullptr;
		for (const auto& [name, value] : mObject)
		{
			if (name == key)
				return &value;
		}
		return nullptr;
	}

	JsonValue& JsonValue::operator[](std::string_view key)
	{
		if (mType != Type::Object)
			*this = makeObject();
		for (auto& [name, value] : mObject)
		{
			if (name == key)
				return value;
		}
		mObject.emplace_back(std::string(key), JsonValue());
		return mObject.back().second;
	}

	void JsonValue::remove(std::string_view key)
	{
		std::erase_if(mObject, [&](const auto& member) { return member.first == key; });
	}

	bool JsonValue::getBool(std::string_view key, bool fallback) const
	{
		const JsonValue* value = find(key);
		return (nullptr != value) ? value->asBool(fallback) : fallback;
	}

	double JsonValue::getNumber(std::string_view key, double fallback) const
	{
		const JsonValue* value = find(key);
		return (nullptr != value) ? value->asNumber(fallback) : fallback;
	}

	int64 JsonValue::getInt(std::string_view key, int64 fallback) const
	{
		const JsonValue* value = find(key);
		return (nullptr != value) ? value->asInt(fallback) : fallback;
	}

	std::string JsonValue::getString(std::string_view key, std::string_view fallback) const
	{
		const JsonValue* value = find(key);
		return (nullptr != value && value->isString()) ? value->mString : std::string(fallback);
	}

	bool JsonValue::operator==(const JsonValue& other) const
	{
		if (mType != other.mType)
			return false;
		switch (mType)
		{
			case Type::Null:	return true;
			case Type::Bool:	return mBool == other.mBool;
			case Type::Number:	return mNumber == other.mNumber;
			case Type::String:	return mString == other.mString;
			case Type::Array:	return mArray == other.mArray;
			case Type::Object:	return mObject == other.mObject;
		}
		return false;
	}


	namespace json
	{
		bool parse(std::string_view text, JsonValue& outValue, std::string* outError)
		{
			// A UTF-8 byte order mark (some editors write one)
			if (text.starts_with("\xEF\xBB\xBF"))
				text.remove_prefix(3);
			Parser parser(text);
			return parser.parseDocument(outValue, outError);
		}

		std::string write(const JsonValue& value, bool indent)
		{
			std::string out;
			writeValue(out, value, indent, 0);
			if (indent)
				out += '\n';
			return out;
		}
	}

}
