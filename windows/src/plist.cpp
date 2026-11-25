#include "plist.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

namespace plist {

const Value* Value::get(const std::string& key) const {
    if (type != Type::Dict) return nullptr;
    for (size_t i = 0; i < keys.size(); ++i)
        if (keys[i] == key) return &values[i];
    return nullptr;
}

int64_t Value::asInt(int64_t def) const {
    if (type == Type::Integer) return integer;
    if (type == Type::Real) return static_cast<int64_t>(real);
    if (type == Type::String) return std::strtoll(str.c_str(), nullptr, 10);
    return def;
}

std::string Value::asString() const {
    if (type == Type::String || type == Type::Data || type == Type::Date) return str;
    if (type == Type::Integer) return std::to_string(integer);
    return {};
}

namespace {

std::string unescape(const std::string& t) {
    if (t.find('&') == std::string::npos) return t;
    std::string out;
    out.reserve(t.size());
    for (size_t i = 0; i < t.size();) {
        if (t[i] != '&') {
            out += t[i++];
            continue;
        }
        size_t semi = t.find(';', i);
        if (semi == std::string::npos) {
            out += t[i++];
            continue;
        }
        std::string ent = t.substr(i + 1, semi - i - 1);
        if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "amp") out += '&';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (!ent.empty() && ent[0] == '#') {
            unsigned long cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')
                                   ? std::strtoul(ent.c_str() + 2, nullptr, 16)
                                   : std::strtoul(ent.c_str() + 1, nullptr, 10);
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
        } else {
            out += t.substr(i, semi - i + 1);  // неизвестная сущность — оставляем как есть
        }
        i = semi + 1;
    }
    return out;
}

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    bool parseDocument(Value& out, std::string& err) {
        skipMisc();
        std::string name;
        bool closing = false, selfClose = false;
        if (!readTag(name, closing, selfClose) || closing || name != "plist") return fail(err, "нет <plist>");
        if (selfClose) {
            out = Value{};
            return true;
        }
        if (!parseValue(out, 0)) return fail(err, err_.empty() ? "ошибка разбора" : err_);
        skipMisc();
        if (!readTag(name, closing, selfClose) || !closing || name != "plist") return fail(err, "нет </plist>");
        return true;
    }

private:
    static constexpr size_t npos = std::string::npos;

    bool fail(std::string& err, const std::string& m) {
        err = m + " (позиция " + std::to_string(i_) + ")";
        return false;
    }

    bool startsWith(const char* t) const { return s_.compare(i_, std::strlen(t), t) == 0; }

    void skipWs() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }

    void skipTo(const char* end) {
        size_t e = s_.find(end, i_);
        i_ = e == npos ? s_.size() : e + std::strlen(end);
    }

    // Пропускает пробелы, <?xml ...?>, <!DOCTYPE ...> и комментарии.
    void skipMisc() {
        for (;;) {
            skipWs();
            if (startsWith("<?")) skipTo("?>");
            else if (startsWith("<!--")) skipTo("-->");
            else if (startsWith("<!")) skipTo(">");
            else return;
        }
    }

    bool readTag(std::string& name, bool& closing, bool& selfClose) {
        skipWs();
        closing = selfClose = false;
        if (i_ >= s_.size() || s_[i_] != '<') return false;
        ++i_;
        if (i_ < s_.size() && s_[i_] == '/') {
            closing = true;
            ++i_;
        }
        size_t start = i_;
        while (i_ < s_.size() &&
               (std::isalnum(static_cast<unsigned char>(s_[i_])) || s_[i_] == '_' || s_[i_] == '-'))
            ++i_;
        name = s_.substr(start, i_ - start);
        size_t e = s_.find('>', i_);
        if (e == npos) return false;
        if (e > i_ && s_[e - 1] == '/') selfClose = true;
        i_ = e + 1;
        return !name.empty();
    }

    bool readText(const std::string& tag, std::string& out) {
        std::string endTag = "</" + tag + ">";
        size_t e = s_.find(endTag, i_);
        if (e == npos) {
            err_ = "нет " + endTag;
            return false;
        }
        out = unescape(s_.substr(i_, e - i_));
        i_ = e + endTag.size();
        return true;
    }

    bool consumeClosing(const char* tag) {
        skipMisc();
        std::string t = std::string("</") + tag;
        if (!startsWith(t.c_str())) return false;
        skipTo(">");
        return true;
    }

    bool parseValue(Value& v, int depth) {
        if (depth > 32) {
            err_ = "слишком глубокая вложенность";
            return false;
        }
        skipMisc();
        std::string name;
        bool closing = false, selfClose = false;
        if (!readTag(name, closing, selfClose) || closing) {
            err_ = "ожидалось значение";
            return false;
        }

        if (name == "dict") {
            v.type = Value::Type::Dict;
            if (selfClose) return true;
            for (;;) {
                if (consumeClosing("dict")) return true;
                std::string keyTag;
                bool kc = false, ks = false;
                skipMisc();
                if (!readTag(keyTag, kc, ks) || kc || keyTag != "key") {
                    err_ = "ожидался <key>";
                    return false;
                }
                std::string key;
                if (!ks && !readText("key", key)) return false;
                Value child;
                if (!parseValue(child, depth + 1)) return false;
                v.keys.push_back(std::move(key));
                v.values.push_back(std::move(child));
            }
        }
        if (name == "array") {
            v.type = Value::Type::Array;
            if (selfClose) return true;
            for (;;) {
                if (consumeClosing("array")) return true;
                Value child;
                if (!parseValue(child, depth + 1)) return false;
                v.array.push_back(std::move(child));
            }
        }
        if (name == "true" || name == "false") {
            v.type = Value::Type::Bool;
            v.boolean = name == "true";
            if (!selfClose) {
                std::string dummy;
                return readText(name, dummy);
            }
            return true;
        }

        std::string text;
        if (!selfClose && !readText(name, text)) return false;
        if (name == "string") {
            v.type = Value::Type::String;
            v.str = std::move(text);
        } else if (name == "integer") {
            v.type = Value::Type::Integer;
            v.integer = std::strtoll(text.c_str(), nullptr, 10);
        } else if (name == "real") {
            v.type = Value::Type::Real;
            v.real = std::strtod(text.c_str(), nullptr);
        } else if (name == "data") {
            v.type = Value::Type::Data;
            v.str = std::move(text);
        } else if (name == "date") {
            v.type = Value::Type::Date;
            v.str = std::move(text);
        } else {
            err_ = "неизвестный тег <" + name + ">";
            return false;
        }
        return true;
    }

    const std::string& s_;
    size_t i_ = 0;
    std::string err_;
};

}  // namespace

bool parseXml(const std::string& xml, Value& out, std::string& err) {
    Parser p(xml);
    return p.parseDocument(out, err);
}

std::string escape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '&': out += "&amp;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

DictWriter& DictWriter::str(const std::string& key, const std::string& value) {
    body_ += "\t<key>" + escape(key) + "</key>\n\t<string>" + escape(value) + "</string>\n";
    return *this;
}

DictWriter& DictWriter::integer(const std::string& key, int64_t value) {
    body_ += "\t<key>" + escape(key) + "</key>\n\t<integer>" + std::to_string(value) + "</integer>\n";
    return *this;
}

std::string DictWriter::finish() const {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
           "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
           "<plist version=\"1.0\">\n<dict>\n" +
           body_ + "</dict>\n</plist>\n";
}

}  // namespace plist
