#include "core/json/json.h"

#include <fast_float/fast_float.h>

#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <unordered_set>

namespace cumadh::json {

const Value* Value::find(std::string_view key) const {
    if (!isObject()) {
        return nullptr;
    }
    for (const Member& member : asObject()) {
        if (member.first == key) {
            return &member.second;
        }
    }
    return nullptr;
}

namespace {

// ---- Reading -------------------------------------------------------------------

class Parser {
  public:
    explicit Parser(std::string_view text) : m_text(text) {}

    std::optional<Value> document(std::string& error) {
        std::optional<Value> value = parseValue(0);
        if (value) {
            skipSpace();
            if (m_pos != m_text.size()) {
                fail("unexpected text after the document");
                value.reset();
            }
        }
        if (!value) {
            error = m_error;
        }
        return value;
    }

  private:
    void fail(std::string_view message) {
        if (!m_error.empty()) {
            return; // keep the first, innermost error
        }
        int line = 1;
        int column = 1;
        for (std::size_t i = 0; i < m_pos && i < m_text.size(); ++i) {
            if (m_text[i] == '\n') {
                ++line;
                column = 1;
            } else {
                ++column;
            }
        }
        m_error = "line " + std::to_string(line) + ", column " + std::to_string(column) + ": " +
                  std::string(message);
    }

    void skipSpace() {
        while (m_pos < m_text.size() && (m_text[m_pos] == ' ' || m_text[m_pos] == '\t' ||
                                         m_text[m_pos] == '\n' || m_text[m_pos] == '\r')) {
            ++m_pos;
        }
    }

    bool consume(char c) {
        skipSpace();
        if (m_pos < m_text.size() && m_text[m_pos] == c) {
            ++m_pos;
            return true;
        }
        return false;
    }

    bool consumeWord(std::string_view word) {
        if (m_text.substr(m_pos, word.size()) == word) {
            m_pos += word.size();
            return true;
        }
        return false;
    }

    std::optional<Value> parseValue(int depth) {
        if (depth > kMaxDepth) {
            fail("nesting is too deep");
            return std::nullopt;
        }
        skipSpace();
        if (m_pos >= m_text.size()) {
            fail("unexpected end of text, expected a value");
            return std::nullopt;
        }
        const char c = m_text[m_pos];
        if (c == '{') {
            return parseObject(depth);
        }
        if (c == '[') {
            return parseArray(depth);
        }
        if (c == '"') {
            std::optional<std::string> s = parseString();
            return s ? std::optional<Value>(Value(std::move(*s))) : std::nullopt;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return parseNumber();
        }
        if (consumeWord("true")) {
            return Value(true);
        }
        if (consumeWord("false")) {
            return Value(false);
        }
        if (consumeWord("null")) {
            return Value(nullptr);
        }
        fail("expected a value");
        return std::nullopt;
    }

    std::optional<Value> parseObject(int depth) {
        ++m_pos; // '{'
        Object object;
        if (consume('}')) {
            return Value(std::move(object));
        }
        // Keys seen so far, for the duplicate check: a linear scan of `object` would make
        // a large object quadratic (60 000 keys took seconds on the UI thread).
        std::unordered_set<std::string> seen;
        do {
            skipSpace();
            if (m_pos >= m_text.size() || m_text[m_pos] != '"') {
                fail("expected a member name in quotes");
                return std::nullopt;
            }
            std::optional<std::string> key = parseString();
            if (!key) {
                return std::nullopt;
            }
            if (!seen.insert(*key).second) {
                fail("duplicate member \"" + *key + "\"");
                return std::nullopt;
            }
            if (!consume(':')) {
                fail("expected ':'");
                return std::nullopt;
            }
            std::optional<Value> value = parseValue(depth + 1);
            if (!value) {
                return std::nullopt;
            }
            object.emplace_back(std::move(*key), std::move(*value));
        } while (consume(','));
        if (!consume('}')) {
            fail("expected ',' or '}'");
            return std::nullopt;
        }
        return Value(std::move(object));
    }

    std::optional<Value> parseArray(int depth) {
        ++m_pos; // '['
        Array array;
        if (consume(']')) {
            return Value(std::move(array));
        }
        do {
            std::optional<Value> value = parseValue(depth + 1);
            if (!value) {
                return std::nullopt;
            }
            array.push_back(std::move(*value));
        } while (consume(','));
        if (!consume(']')) {
            fail("expected ',' or ']'");
            return std::nullopt;
        }
        return Value(std::move(array));
    }

    // Validates the RFC 8259 number grammar, then converts with fast_float (bit-exact,
    // and available on every standard library; LESSON-BUG-001).
    std::optional<Value> parseNumber() {
        const std::size_t start = m_pos;
        const auto digits = [this] {
            const std::size_t first = m_pos;
            while (m_pos < m_text.size() && m_text[m_pos] >= '0' && m_text[m_pos] <= '9') {
                ++m_pos;
            }
            return m_pos - first;
        };
        if (m_text[m_pos] == '-') {
            ++m_pos;
        }
        const std::size_t intStart = m_pos;
        const std::size_t intDigits = digits();
        if (intDigits == 0 || (intDigits > 1 && m_text[intStart] == '0')) {
            fail("malformed number");
            return std::nullopt;
        }
        if (m_pos < m_text.size() && m_text[m_pos] == '.') {
            ++m_pos;
            if (digits() == 0) {
                fail("malformed number");
                return std::nullopt;
            }
        }
        if (m_pos < m_text.size() && (m_text[m_pos] == 'e' || m_text[m_pos] == 'E')) {
            ++m_pos;
            if (m_pos < m_text.size() && (m_text[m_pos] == '+' || m_text[m_pos] == '-')) {
                ++m_pos;
            }
            if (digits() == 0) {
                fail("malformed number");
                return std::nullopt;
            }
        }
        double number = 0.0;
        const char* first = m_text.data() + start;
        const char* last = m_text.data() + m_pos;
        const fast_float::from_chars_result result = fast_float::from_chars(first, last, number);
        if (result.ptr != last || !std::isfinite(number)) {
            m_pos = start;
            fail("number out of range");
            return std::nullopt;
        }
        return Value(number);
    }

    static void appendUtf8(std::string& out, uint32_t codePoint) {
        if (codePoint < 0x80) {
            out += static_cast<char>(codePoint);
        } else if (codePoint < 0x800) {
            out += static_cast<char>(0xC0 | (codePoint >> 6));
            out += static_cast<char>(0x80 | (codePoint & 0x3F));
        } else if (codePoint < 0x10000) {
            out += static_cast<char>(0xE0 | (codePoint >> 12));
            out += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (codePoint & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (codePoint >> 18));
            out += static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (codePoint & 0x3F));
        }
    }

    std::optional<uint32_t> parseHex4() {
        if (m_pos + 4 > m_text.size()) {
            fail("incomplete \\u escape");
            return std::nullopt;
        }
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = m_text[m_pos++];
            value <<= 4;
            if (c >= '0' && c <= '9') {
                value |= static_cast<uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                value |= static_cast<uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                value |= static_cast<uint32_t>(c - 'A' + 10);
            } else {
                fail("invalid hex digit in \\u escape");
                return std::nullopt;
            }
        }
        return value;
    }

    // Reads a string; m_pos is at the opening quote. Text is passed through as UTF-8.
    std::optional<std::string> parseString() {
        ++m_pos; // '"'
        std::string out;
        while (m_pos < m_text.size()) {
            const char c = m_text[m_pos++];
            if (c == '"') {
                return out;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                fail("control character in string");
                return std::nullopt;
            }
            if (c != '\\') {
                out += c;
                continue;
            }
            if (m_pos >= m_text.size()) {
                break;
            }
            const char escape = m_text[m_pos++];
            switch (escape) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                std::optional<uint32_t> unit = parseHex4();
                if (!unit) {
                    return std::nullopt;
                }
                uint32_t codePoint = *unit;
                if (codePoint >= 0xD800 && codePoint <= 0xDBFF) { // high surrogate: needs a low one
                    if (!consumeWord("\\u")) {
                        fail("unpaired surrogate in \\u escape");
                        return std::nullopt;
                    }
                    std::optional<uint32_t> low = parseHex4();
                    if (!low || *low < 0xDC00 || *low > 0xDFFF) {
                        fail("unpaired surrogate in \\u escape");
                        return std::nullopt;
                    }
                    codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (*low - 0xDC00);
                } else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF) {
                    fail("unpaired surrogate in \\u escape");
                    return std::nullopt;
                }
                appendUtf8(out, codePoint);
                break;
            }
            default: fail("unknown escape in string"); return std::nullopt;
            }
        }
        fail("unterminated string");
        return std::nullopt;
    }

    std::string_view m_text;
    std::size_t m_pos = 0;
    std::string m_error;
};

// ---- Writing -------------------------------------------------------------------

void writeString(std::string& out, const std::string& s) {
    out += '"';
    for (const char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof buffer, "\\u%04x", static_cast<unsigned>(c));
                out += buffer;
            } else {
                out += c;
            }
        }
    }
    out += '"';
}

void writeNumber(std::string& out, double n) {
    if (!std::isfinite(n)) {
        out += "null"; // JSON has no infinities or NaN
        return;
    }
    // std::to_chars ignores the C locale (Qt sets it to the user's, where the decimal
    // separator may be ','), and without a precision it writes the fewest digits that
    // read back as the same double ("0.1", not "0.10000000000000001").
    char buffer[32];
    std::to_chars_result result{};
    if (n == std::floor(n) && std::fabs(n) < 1e15) {
        result = std::to_chars(buffer, buffer + sizeof buffer, static_cast<long long>(n));
    } else {
        result = std::to_chars(buffer, buffer + sizeof buffer, n);
    }
    out.append(buffer, result.ptr);
}

void writeValue(std::string& out, const Value& value, int indent) {
    const auto newline = [&out](int level) {
        out += '\n';
        out.append(static_cast<std::size_t>(level) * 2, ' ');
    };
    switch (value.type()) {
    case Value::Type::Null: out += "null"; break;
    case Value::Type::Bool: out += value.asBool() ? "true" : "false"; break;
    case Value::Type::Number: writeNumber(out, value.asNumber()); break;
    case Value::Type::String: writeString(out, value.asString()); break;
    case Value::Type::ArrayValue: {
        const Array& array = value.asArray();
        if (array.empty()) {
            out += "[]";
            break;
        }
        out += '[';
        for (std::size_t i = 0; i < array.size(); ++i) {
            newline(indent + 1);
            writeValue(out, array[i], indent + 1);
            if (i + 1 < array.size()) {
                out += ',';
            }
        }
        newline(indent);
        out += ']';
        break;
    }
    case Value::Type::ObjectValue: {
        const Object& object = value.asObject();
        if (object.empty()) {
            out += "{}";
            break;
        }
        out += '{';
        for (std::size_t i = 0; i < object.size(); ++i) {
            newline(indent + 1);
            writeString(out, object[i].first);
            out += ": ";
            writeValue(out, object[i].second, indent + 1);
            if (i + 1 < object.size()) {
                out += ',';
            }
        }
        newline(indent);
        out += '}';
        break;
    }
    }
}

} // namespace

std::optional<Value> parse(std::string_view text, std::string& error) { return Parser(text).document(error); }

std::string write(const Value& value) {
    std::string out;
    writeValue(out, value, 0);
    out += '\n';
    return out;
}

bool readSettingsFile(const std::filesystem::path& path, std::string& text, std::string& error) {
    // The name without the narrow code page, so non-Latin names survive in messages.
    const std::u8string utf8Name = path.filename().u8string();
    const std::string name(utf8Name.begin(), utf8Name.end());
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "could not open " + name;
        return false;
    }
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec) {
        error = "could not read " + name;
        return false;
    }
    if (size > kMaxSettingsFileBytes) {
        error = name + " is too large for a settings file (" + std::to_string(size) +
                " bytes; the limit is 1 MiB)";
        return false;
    }
    text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return true;
}

} // namespace cumadh::json
