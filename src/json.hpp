#pragma once
#include <string>
#include <vector>
#include <map>
#include <cctype>
#include <cstdlib>
#include <cmath>

namespace minijson {

struct Value {
    enum Type { Null, Bool, Number, String, Array, Object };
    Type type = Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<Value> arr;
    std::map<std::string, Value> obj;

    bool is_null() const { return type == Null; }
    bool is_bool() const { return type == Bool; }
    bool is_number() const { return type == Number; }
    bool is_string() const { return type == String; }
    bool is_array() const { return type == Array; }
    bool is_object() const { return type == Object; }

    const Value* get(const std::string& key) const {
        if (type != Object) return nullptr;
        auto it = obj.find(key);
        return it == obj.end() ? nullptr : &it->second;
    }

    std::string str(const std::string& key, const std::string& def = "") const {
        auto v = get(key);
        return (v && v->is_string()) ? v->s : def;
    }

    double num(const std::string& key, double def = 0.0) const {
        auto v = get(key);
        return (v && v->is_number()) ? v->n : def;
    }

    bool has_num(const std::string& key) const {
        auto v = get(key);
        return v && v->is_number();
    }

    bool boolean(const std::string& key, bool def = false) const {
        auto v = get(key);
        return (v && v->is_bool()) ? v->b : def;
    }
};

class Parser {
    const std::string& src_;
    size_t pos_ = 0;

    void skip_ws() {
        while (pos_ < src_.size() && (unsigned char)src_[pos_] <= 32) ++pos_;
    }

    static void append_utf8(std::string& out, unsigned int cp) {
        if (cp <= 0x7F) {
            out.push_back((char)cp);
        } else if (cp <= 0x7FF) {
            out.push_back((char)(0xC0 | (cp >> 6)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back((char)(0xE0 | (cp >> 12)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else {
            out.push_back((char)(0xF0 | (cp >> 18)));
            out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        }
    }

    bool parse_hex4(unsigned int& out) {
        if (pos_ + 4 > src_.size()) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            char c = src_[pos_++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= (unsigned int)(c - '0');
            else if (c >= 'a' && c <= 'f') out |= (unsigned int)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= (unsigned int)(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    bool parse_string(std::string& out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                char e = src_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        unsigned int cp = 0;
                        if (!parse_hex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 2 <= src_.size() &&
                            src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            unsigned int low = 0;
                            if (parse_hex4(low) && low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_value(Value& v, int depth = 0) {
        if (depth > 48) return false;
        skip_ws();
        if (pos_ >= src_.size()) return false;
        char c = src_[pos_];
        if (c == 'n') {
            if (src_.compare(pos_, 4, "null") == 0) { pos_ += 4; v.type = Value::Null; return true; }
            return false;
        }
        if (c == 't') {
            if (src_.compare(pos_, 4, "true") == 0) { pos_ += 4; v.type = Value::Bool; v.b = true; return true; }
            return false;
        }
        if (c == 'f') {
            if (src_.compare(pos_, 5, "false") == 0) { pos_ += 5; v.type = Value::Bool; v.b = false; return true; }
            return false;
        }
        if (c == '"') {
            v.type = Value::String;
            return parse_string(v.s);
        }
        if (c == '[') {
            ++pos_;
            v.type = Value::Array;
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == ']') { ++pos_; return true; }
            while (pos_ < src_.size()) {
                Value elem;
                if (!parse_value(elem, depth + 1)) return false;
                v.arr.push_back(std::move(elem));
                skip_ws();
                if (pos_ < src_.size() && src_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < src_.size() && src_[pos_] == ']') { ++pos_; return true; }
                return false;
            }
            return false;
        }
        if (c == '{') {
            ++pos_;
            v.type = Value::Object;
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == '}') { ++pos_; return true; }
            while (pos_ < src_.size()) {
                skip_ws();
                std::string key;
                if (!parse_string(key)) return false;
                skip_ws();
                if (pos_ >= src_.size() || src_[pos_] != ':') return false;
                ++pos_;
                Value val;
                if (!parse_value(val, depth + 1)) return false;
                v.obj[std::move(key)] = std::move(val);
                skip_ws();
                if (pos_ < src_.size() && src_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < src_.size() && src_[pos_] == '}') { ++pos_; return true; }
                return false;
            }
            return false;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const char* start = src_.c_str() + pos_;
            char* end = nullptr;
            double num = std::strtod(start, &end);
            if (end == start) return false;
            pos_ = (size_t)(end - src_.c_str());
            v.type = Value::Number;
            v.n = num;
            return true;
        }
        return false;
    }

public:
    explicit Parser(const std::string& s) : src_(s) {}
    bool parse(Value& out) { return parse_value(out); }
};

inline bool parse(const std::string& text, Value& out) {
    Parser p(text);
    return p.parse(out);
}

inline std::string escape_json_string(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back((char)c); break;
        }
    }
    return out;
}

} // namespace minijson
