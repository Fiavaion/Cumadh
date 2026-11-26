#pragma once

// A small JSON reader and writer for Cumadh's own settings files: navigation schemes,
// hotkey maps and, later, brush presets (ARCHITECTURE §4).
//
// It implements RFC 8259 with two deliberate limits, because every file it reads is
// small and written by Cumadh or a user: nesting is capped (kMaxDepth), and numbers are
// doubles. Objects keep their keys in file order, so a file written back is stable
// and diffs well. There is no DOM mutation API beyond building values directly.

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace cumadh::json {

class Value;

using Array = std::vector<Value>;
using Member = std::pair<std::string, Value>;
using Object = std::vector<Member>; // keys in insertion order; parse rejects duplicates

class Value {
  public:
    // Enumerators carry a suffix so they do not shadow the Array and Object aliases
    // (gcc -Wshadow).
    enum class Type { Null, Bool, Number, String, ArrayValue, ObjectValue };

    Value() = default; // null
    Value(std::nullptr_t) {}
    Value(bool b) : m_data(b) {}
    Value(double n) : m_data(n) {}
    Value(int n) : m_data(static_cast<double>(n)) {}
    Value(std::string s) : m_data(std::move(s)) {}
    Value(const char* s) : m_data(std::string(s)) {}
    Value(Array a) : m_data(std::move(a)) {}
    Value(Object o) : m_data(std::move(o)) {}

    Type type() const { return static_cast<Type>(m_data.index()); }
    bool isNull() const { return type() == Type::Null; }
    bool isBool() const { return type() == Type::Bool; }
    bool isNumber() const { return type() == Type::Number; }
    bool isString() const { return type() == Type::String; }
    bool isArray() const { return type() == Type::ArrayValue; }
    bool isObject() const { return type() == Type::ObjectValue; }

    // Accessors. Calling one for the wrong type is a programming error (it throws
    // std::bad_variant_access); check the type first.
    bool asBool() const { return std::get<bool>(m_data); }
    double asNumber() const { return std::get<double>(m_data); }
    const std::string& asString() const { return std::get<std::string>(m_data); }
    const Array& asArray() const { return std::get<Array>(m_data); }
    const Object& asObject() const { return std::get<Object>(m_data); }
    Array& asArray() { return std::get<Array>(m_data); }
    Object& asObject() { return std::get<Object>(m_data); }

    // For objects: the member called `key`, or nullptr (also for non-objects).
    const Value* find(std::string_view key) const;

    friend bool operator==(const Value&, const Value&) = default;

  private:
    // The order matches Type.
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> m_data;
};

inline constexpr int kMaxDepth = 64;

// Parses a whole document. On failure returns nothing and sets `error` to a message
// with the line and column, e.g. "line 3, column 7: expected ':'".
std::optional<Value> parse(std::string_view text, std::string& error);

// Writes `value` as UTF-8 JSON, indented by two spaces per level, ending in a newline.
// Integral numbers are written without a fraction ("3", not "3.0"). The output does
// not depend on the C locale.
std::string write(const Value& value);

// Settings files (hotkeys, navigation schemes) are a few kilobytes; anything larger is
// not one, and parsing it would stall the UI thread at start-up.
inline constexpr std::size_t kMaxSettingsFileBytes = 1024 * 1024;

// Reads a whole settings file into `text`. Fails with a user-readable `error` if the
// file cannot be opened or is larger than kMaxSettingsFileBytes.
bool readSettingsFile(const std::filesystem::path& path, std::string& text, std::string& error);

} // namespace cumadh::json
