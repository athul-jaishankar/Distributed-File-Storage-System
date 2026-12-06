// Minimal JSON reader/writer, sufficient for cluster.json and metadata.json.
// Kept in-tree so the project has no extra third-party dependency.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace dfs {
namespace json {

class Value {
 public:
  enum class Type { kNull, kBool, kNumber, kString, kArray, kObject };

  Value() = default;
  static Value Null() { return Value(); }
  static Value Bool(bool b);
  static Value Number(double d);
  static Value String(std::string s);
  static Value Array();
  static Value Object();

  Type type() const { return type_; }
  bool is_null() const { return type_ == Type::kNull; }
  bool is_bool() const { return type_ == Type::kBool; }
  bool is_number() const { return type_ == Type::kNumber; }
  bool is_string() const { return type_ == Type::kString; }
  bool is_array() const { return type_ == Type::kArray; }
  bool is_object() const { return type_ == Type::kObject; }

  bool as_bool() const { return bool_; }
  double as_number() const { return number_; }
  const std::string& as_string() const { return string_; }
  const std::vector<Value>& as_array() const { return array_; }
  const std::map<std::string, Value>& as_object() const { return object_; }

  // Object helpers.
  bool has(const std::string& k) const { return object_.count(k) != 0; }
  const Value* get(const std::string& k) const;
  void set(const std::string& k, Value v);
  // Array helper.
  void push(Value v);

  // True if the number is a non-negative integer that fits in uint64 exactly
  // (up to 2^53, the double-precision limit).
  bool is_uint() const;

 private:
  Type type_ = Type::kNull;
  bool bool_ = false;
  double number_ = 0;
  std::string string_;
  std::vector<Value> array_;
  std::map<std::string, Value> object_;
};

// Parses text. On failure returns false and sets *error.
bool Parse(const std::string& text, Value* out, std::string* error);

// Serialises with sorted keys (std::map order) and two-space indentation.
std::string Serialize(const Value& v, int indent = 2);

}  // namespace json
}  // namespace dfs
