#include "json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace json {

namespace {

const Value kNull;

struct Parser {
    const std::string& t;
    size_t i = 0;
    int depth = 0;

    void ws() {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n')) ++i;
    }
    bool lit(const char* w) {
        const size_t n = strlen(w);
        if (t.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }
    static void utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    bool hex4(uint32_t& v) {
        if (i + 4 > t.size()) return false;
        v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = t[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool string(std::string& out) {
        if (i >= t.size() || t[i] != '"') return false;
        ++i;
        while (i < t.size()) {
            const char c = t[i++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i >= t.size()) return false;
            const char e = t[i++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= t.size() && t[i] == '\\' && t[i + 1] == 'u') {
                        i += 2;
                        uint32_t lo = 0;
                        if (!hex4(lo)) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    utf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool value(Value& v) {
        if (++depth > 64) return false;
        ws();
        if (i >= t.size()) return false;
        const char c = t[i];
        bool ok = true;
        if (c == '{') {
            v.type = Value::Type::Object;
            ++i;
            ws();
            if (i < t.size() && t[i] == '}') {
                ++i;
            } else {
                while (true) {
                    ws();
                    std::string k;
                    if (!string(k)) return false;
                    ws();
                    if (i >= t.size() || t[i] != ':') return false;
                    ++i;
                    Value item;
                    if (!value(item)) return false;
                    v.fields.emplace_back(std::move(k), std::move(item));
                    ws();
                    if (i < t.size() && t[i] == ',') {
                        ++i;
                        continue;
                    }
                    if (i < t.size() && t[i] == '}') {
                        ++i;
                        break;
                    }
                    return false;
                }
            }
        } else if (c == '[') {
            v.type = Value::Type::Array;
            ++i;
            ws();
            if (i < t.size() && t[i] == ']') {
                ++i;
            } else {
                while (true) {
                    Value item;
                    if (!value(item)) return false;
                    v.items.push_back(std::move(item));
                    ws();
                    if (i < t.size() && t[i] == ',') {
                        ++i;
                        continue;
                    }
                    if (i < t.size() && t[i] == ']') {
                        ++i;
                        break;
                    }
                    return false;
                }
            }
        } else if (c == '"') {
            v.type = Value::Type::String;
            ok = string(v.s);
        } else if (lit("true")) {
            v.type = Value::Type::Bool;
            v.b = true;
        } else if (lit("false")) {
            v.type = Value::Type::Bool;
        } else if (lit("null")) {
            v.type = Value::Type::Null;
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            const char* begin = t.c_str() + i;
            char* end = nullptr;
            v.type = Value::Type::Number;
            v.n = strtod(begin, &end);
            if (end == begin) return false;
            i += static_cast<size_t>(end - begin);
        } else {
            ok = false;
        }
        --depth;
        return ok;
    }
};

void escapeInto(std::string& out, const std::string& s) {
    out += '"';
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out += ch;
                }
        }
    }
    out += '"';
}

}  // namespace

const Value& Value::operator[](const char* key) const {
    if (type != Type::Object) return kNull;
    for (const auto& f : fields)
        if (f.first == key) return f.second;
    return kNull;
}

const Value& Value::at(size_t i) const { return type == Type::Array && i < items.size() ? items[i] : kNull; }

bool parse(const std::string& text, Value& out) {
    out = Value{};
    Parser p{text};
    if (!p.value(out)) return false;
    p.ws();
    return p.i == text.size();
}

std::string quote(const std::string& utf8) {
    std::string out;
    out.reserve(utf8.size() + 2);
    escapeInto(out, utf8);
    return out;
}

void Obj::key(const char* k) {
    if (out_.size() > 1) out_ += ',';
    escapeInto(out_, k);
    out_ += ':';
}

Obj& Obj::str(const char* k, const std::string& utf8) {
    key(k);
    escapeInto(out_, utf8);
    return *this;
}

Obj& Obj::num(const char* k, double v) {
    key(k);
    if (!std::isfinite(v)) v = 0;
    char buf[48];
    snprintf(buf, sizeof buf, "%.6g", v);
    out_ += buf;
    return *this;
}

Obj& Obj::num(const char* k, int64_t v) {
    key(k);
    out_ += std::to_string(v);
    return *this;
}

Obj& Obj::boolean(const char* k, bool v) {
    key(k);
    out_ += v ? "true" : "false";
    return *this;
}

Obj& Obj::raw(const char* k, const std::string& json) {
    key(k);
    out_ += json;
    return *this;
}

Arr& Arr::raw(const std::string& json) {
    if (out_.size() > 1) out_ += ',';
    out_ += json;
    return *this;
}

}  // namespace json
