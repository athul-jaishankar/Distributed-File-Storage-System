#include "common/json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace dfs {
namespace json {

Value Value::Bool(bool b) { Value v; v.type_ = Type::kBool; v.bool_ = b; return v; }
Value Value::Number(double d) { Value v; v.type_ = Type::kNumber; v.number_ = d; return v; }
Value Value::String(std::string s) { Value v; v.type_ = Type::kString; v.string_ = std::move(s); return v; }
Value Value::Array() { Value v; v.type_ = Type::kArray; return v; }
Value Value::Object() { Value v; v.type_ = Type::kObject; return v; }

const Value* Value::get(const std::string& k) const {
  auto it = object_.find(k);
  return it == object_.end() ? nullptr : &it->second;
}
void Value::set(const std::string& k, Value v) { type_ = Type::kObject; object_[k] = std::move(v); }
void Value::push(Value v) { type_ = Type::kArray; array_.push_back(std::move(v)); }

bool Value::is_uint() const {
  if (type_ != Type::kNumber) return false;
  if (number_ < 0 || number_ > 9007199254740992.0) return false;
  return std::floor(number_) == number_;
}

namespace {

class Parser {
 public:
  explicit Parser(const std::string& t) : t_(t) {}

  bool ParseDocument(Value* out, std::string* err) {
    SkipWs();
    if (!ParseValue(out, 0)) { *err = Err(); return false; }
    SkipWs();
    if (pos_ != t_.size()) { error_ = "trailing characters"; *err = Err(); return false; }
    return true;
  }

 private:
  static constexpr int kMaxDepth = 64;

  std::string Err() const {
    std::ostringstream o;
    o << error_ << " at offset " << pos_;
    return o.str();
  }
  void SkipWs() {
    while (pos_ < t_.size() &&
           (t_[pos_] == ' ' || t_[pos_] == '\t' || t_[pos_] == '\n' || t_[pos_] == '\r')) {
      ++pos_;
    }
  }
  bool Literal(const char* lit) {
    size_t n = std::char_traits<char>::length(lit);
    if (t_.compare(pos_, n, lit) == 0) { pos_ += n; return true; }
    return false;
  }

  bool ParseValue(Value* out, int depth) {
    if (depth > kMaxDepth) { error_ = "nesting too deep"; return false; }
    if (pos_ >= t_.size()) { error_ = "unexpected end"; return false; }
    char c = t_[pos_];
    if (c == '{') return ParseObject(out, depth);
    if (c == '[') return ParseArray(out, depth);
    if (c == '"') { std::string s; if (!ParseString(&s)) return false; *out = Value::String(std::move(s)); return true; }
    if (Literal("true")) { *out = Value::Bool(true); return true; }
    if (Literal("false")) { *out = Value::Bool(false); return true; }
    if (Literal("null")) { *out = Value::Null(); return true; }
    if (c == '-' || (c >= '0' && c <= '9')) return ParseNumber(out);
    error_ = "unexpected character";
    return false;
  }

  bool ParseObject(Value* out, int depth) {
    ++pos_;  // '{'
    Value obj = Value::Object();
    SkipWs();
    if (pos_ < t_.size() && t_[pos_] == '}') { ++pos_; *out = std::move(obj); return true; }
    while (true) {
      SkipWs();
      if (pos_ >= t_.size() || t_[pos_] != '"') { error_ = "expected object key"; return false; }
      std::string key;
      if (!ParseString(&key)) return false;
      if (obj.has(key)) { error_ = "duplicate object key '" + key + "'"; return false; }
      SkipWs();
      if (pos_ >= t_.size() || t_[pos_] != ':') { error_ = "expected ':'"; return false; }
      ++pos_;
      SkipWs();
      Value v;
      if (!ParseValue(&v, depth + 1)) return false;
      obj.set(key, std::move(v));
      SkipWs();
      if (pos_ < t_.size() && t_[pos_] == ',') { ++pos_; continue; }
      if (pos_ < t_.size() && t_[pos_] == '}') { ++pos_; break; }
      error_ = "expected ',' or '}'";
      return false;
    }
    *out = std::move(obj);
    return true;
  }

  bool ParseArray(Value* out, int depth) {
    ++pos_;  // '['
    Value arr = Value::Array();
    SkipWs();
    if (pos_ < t_.size() && t_[pos_] == ']') { ++pos_; *out = std::move(arr); return true; }
    while (true) {
      SkipWs();
      Value v;
      if (!ParseValue(&v, depth + 1)) return false;
      arr.push(std::move(v));
      SkipWs();
      if (pos_ < t_.size() && t_[pos_] == ',') { ++pos_; continue; }
      if (pos_ < t_.size() && t_[pos_] == ']') { ++pos_; break; }
      error_ = "expected ',' or ']'";
      return false;
    }
    *out = std::move(arr);
    return true;
  }

  static void AppendUtf8(std::string* s, uint32_t cp) {
    if (cp < 0x80) {
      s->push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      s->push_back(static_cast<char>(0xC0 | (cp >> 6)));
      s->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      s->push_back(static_cast<char>(0xE0 | (cp >> 12)));
      s->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      s->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      s->push_back(static_cast<char>(0xF0 | (cp >> 18)));
      s->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      s->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      s->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }

  bool ParseHex4(uint32_t* out) {
    if (pos_ + 4 > t_.size()) { error_ = "short \\u escape"; return false; }
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      char c = t_[pos_++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
      else { error_ = "bad \\u escape"; return false; }
    }
    *out = v;
    return true;
  }

  bool ParseString(std::string* out) {
    ++pos_;  // opening quote
    std::string s;
    while (true) {
      if (pos_ >= t_.size()) { error_ = "unterminated string"; return false; }
      unsigned char c = static_cast<unsigned char>(t_[pos_++]);
      if (c == '"') break;
      if (c < 0x20) { error_ = "control character in string"; return false; }
      if (c != '\\') { s.push_back(static_cast<char>(c)); continue; }
      if (pos_ >= t_.size()) { error_ = "bad escape"; return false; }
      char e = t_[pos_++];
      switch (e) {
        case '"': s.push_back('"'); break;
        case '\\': s.push_back('\\'); break;
        case '/': s.push_back('/'); break;
        case 'b': s.push_back('\b'); break;
        case 'f': s.push_back('\f'); break;
        case 'n': s.push_back('\n'); break;
        case 'r': s.push_back('\r'); break;
        case 't': s.push_back('\t'); break;
        case 'u': {
          uint32_t cp;
          if (!ParseHex4(&cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (pos_ + 2 > t_.size() || t_[pos_] != '\\' || t_[pos_ + 1] != 'u') {
              error_ = "lone high surrogate"; return false;
            }
            pos_ += 2;
            uint32_t lo;
            if (!ParseHex4(&lo)) return false;
            if (lo < 0xDC00 || lo > 0xDFFF) { error_ = "bad low surrogate"; return false; }
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            error_ = "lone low surrogate"; return false;
          }
          AppendUtf8(&s, cp);
          break;
        }
        default: error_ = "bad escape"; return false;
      }
    }
    *out = std::move(s);
    return true;
  }

  bool ParseNumber(Value* out) {
    size_t start = pos_;
    if (t_[pos_] == '-') ++pos_;
    auto digits = [&]() { size_t b = pos_; while (pos_ < t_.size() && t_[pos_] >= '0' && t_[pos_] <= '9') ++pos_; return pos_ > b; };
    if (!digits()) { error_ = "bad number"; return false; }
    if (pos_ < t_.size() && t_[pos_] == '.') { ++pos_; if (!digits()) { error_ = "bad number"; return false; } }
    if (pos_ < t_.size() && (t_[pos_] == 'e' || t_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < t_.size() && (t_[pos_] == '+' || t_[pos_] == '-')) ++pos_;
      if (!digits()) { error_ = "bad number"; return false; }
    }
    std::string num = t_.substr(start, pos_ - start);
    *out = Value::Number(std::strtod(num.c_str(), nullptr));
    return true;
  }

  const std::string& t_;
  size_t pos_ = 0;
  std::string error_;
};

void EscapeString(const std::string& s, std::string* out) {
  out->push_back('"');
  for (unsigned char c : s) {
    switch (c) {
      case '"': *out += "\\\""; break;
      case '\\': *out += "\\\\"; break;
      case '\n': *out += "\\n"; break;
      case '\r': *out += "\\r"; break;
      case '\t': *out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          *out += buf;
        } else {
          out->push_back(static_cast<char>(c));
        }
    }
  }
  out->push_back('"');
}

void SerializeImpl(const Value& v, int indent, int level, std::string* out) {
  std::string pad(static_cast<size_t>(indent * (level + 1)), ' ');
  std::string close_pad(static_cast<size_t>(indent * level), ' ');
  switch (v.type()) {
    case Value::Type::kNull: *out += "null"; break;
    case Value::Type::kBool: *out += v.as_bool() ? "true" : "false"; break;
    case Value::Type::kNumber: {
      char buf[64];
      if (v.is_uint()) std::snprintf(buf, sizeof(buf), "%.0f", v.as_number());
      else std::snprintf(buf, sizeof(buf), "%.17g", v.as_number());
      *out += buf;
      break;
    }
    case Value::Type::kString: EscapeString(v.as_string(), out); break;
    case Value::Type::kArray: {
      if (v.as_array().empty()) { *out += "[]"; break; }
      *out += "[\n";
      bool first = true;
      for (const auto& e : v.as_array()) {
        if (!first) *out += ",\n";
        first = false;
        *out += pad;
        SerializeImpl(e, indent, level + 1, out);
      }
      *out += "\n" + close_pad + "]";
      break;
    }
    case Value::Type::kObject: {
      if (v.as_object().empty()) { *out += "{}"; break; }
      *out += "{\n";
      bool first = true;
      for (const auto& kv : v.as_object()) {
        if (!first) *out += ",\n";
        first = false;
        *out += pad;
        EscapeString(kv.first, out);
        *out += ": ";
        SerializeImpl(kv.second, indent, level + 1, out);
      }
      *out += "\n" + close_pad + "}";
      break;
    }
  }
}

}  // namespace

bool Parse(const std::string& text, Value* out, std::string* error) {
  Parser p(text);
  return p.ParseDocument(out, error);
}

std::string Serialize(const Value& v, int indent) {
  std::string out;
  SerializeImpl(v, indent, 0, &out);
  out.push_back('\n');
  return out;
}

}  // namespace json
}  // namespace dfs
