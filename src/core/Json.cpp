#include "Json.h"
#include "Decimal.h"
#include <charconv>
#include <cmath>
#include <stdexcept>

#ifdef _WINDOWS_
#error "core must not include Win32 headers"
#endif

namespace qg {

namespace {
[[noreturn]] void invalid() {
    throw std::runtime_error("Invalid JSON");
}

class Reader {
    std::string_view input;
    size_t pos = 0;
    char peek() const { return pos < input.size() ? input[pos] : '\0'; }
    bool take(char c) {
        if (peek() != c) return false;
        ++pos;
        return true;
    }
    void space() {
        while (pos < input.size() && std::string_view(" \t\r\n").find(peek()) != std::string_view::npos) ++pos;
    }
    unsigned hex() {
        unsigned code = 0;
        for (int i = 0; i < 4; ++i) {
            char c = peek();
            if (c >= '0' && c <= '9')
                code = code * 16 + c - '0';
            else if (c >= 'a' && c <= 'f')
                code = code * 16 + c - 'a' + 10;
            else if (c >= 'A' && c <= 'F')
                code = code * 16 + c - 'A' + 10;
            else
                invalid();
            ++pos;
        }
        return code;
    }
    static void encode(std::string& out, unsigned u) {
        if (u < 128)
            out += static_cast<char>(u);
        else {
            unsigned tails = u < 0x800 ? 1 : u < 0x10000 ? 2 : 3;
            unsigned lead = tails == 1 ? 0xc0 : tails == 2 ? 0xe0 : 0xf0;
            out += static_cast<char>(lead | (u >> (6 * tails)));
            while (tails) out += static_cast<char>(0x80 | ((u >> (6 * --tails)) & 63));
        }
    }
    std::string string() {
        if (!take('"')) invalid();
        std::string out;
        while (!take('"')) {
            unsigned c = static_cast<unsigned char>(peek());
            if (c < 32) invalid();
            ++pos;
            if (c >= 128) {
                unsigned tails = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
                if (c < 0xc2 || c > 0xf4) invalid();
                unsigned u = c & (0x7f >> (tails + 1));
                for (unsigned i = 0; i < tails; ++i) {
                    unsigned b = static_cast<unsigned char>(peek());
                    if ((b & 0xc0) != 0x80) invalid();
                    ++pos;
                    u = (u << 6) | (b & 63);
                }
                if ((tails == 2 && u < 0x800) || (tails == 3 && u < 0x10000) || (u >= 0xd800 && u <= 0xdfff) ||
                    u > 0x10ffff)
                    invalid();
                encode(out, u);
            } else if (c != '\\')
                out += static_cast<char>(c);
            else {
                char e = peek();
                if (!e) invalid();
                ++pos;
                if (e == 'u') {
                    unsigned u = hex();
                    if (u >= 0xd800 && u <= 0xdbff) {
                        if (!take('\\') || !take('u')) invalid();
                        unsigned low = hex();
                        if (low < 0xdc00 || low > 0xdfff) invalid();
                        u = 0x10000 + ((u - 0xd800) << 10) + low - 0xdc00;
                    } else if (u >= 0xdc00 && u <= 0xdfff)
                        invalid();
                    encode(out, u);
                } else {
                    constexpr std::string_view escapes = "\"\\/bfnrt";
                    auto index = escapes.find(e);
                    if (index == escapes.npos) invalid();
                    out += "\"\\/\b\f\n\r\t"[index];
                }
            }
        }
        return out;
    }
    bool digit() const { return peek() >= '0' && peek() <= '9'; }
    void digits() {
        if (!digit()) invalid();
        while (digit()) ++pos;
    }
    Json node(unsigned depth) {
        space();
        if (depth > 128) invalid();
        if (take('{')) {
            Json result = Json::object();
            space();
            if (!take('}')) {
                do {
                    space();
                    auto name = string();
                    space();
                    if (!take(':')) invalid();
                    result.fields.emplace_back(std::move(name), node(depth + 1));
                    space();
                } while (take(','));
                if (!take('}')) invalid();
            }
            return result;
        }
        if (take('[')) {
            Json result = Json::array();
            space();
            if (!take(']')) {
                do {
                    result.items.push_back(node(depth + 1));
                    space();
                } while (take(','));
                if (!take(']')) invalid();
            }
            return result;
        }
        if (peek() == '"') return Json::str(string());
        for (auto word : {std::string_view("null"), std::string_view("false"), std::string_view("true")}) {
            if (input.substr(pos, word.size()) == word) {
                pos += word.size();
                return word == "null" ? Json{} : Json::boolean(word == "true");
            }
        }
        size_t start = pos;
        take('-');
        if (!take('0')) digits();
        if (take('.')) digits();
        if (take('e') || take('E')) {
            if (!take('-')) take('+');
            digits();
        }
        Json n;
        n.kind = Json::Number;
        n.value = input.substr(start, pos - start);
        return n;
    }

public:
    explicit Reader(std::string_view s) : input(s) {}
    Json read() {
        Json result = node(0);
        space();
        if (pos != input.size()) invalid();
        return result;
    }
};

void quote(std::string& out, std::string_view value) {
    constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (unsigned char c : value) {
        if (c < 32) {
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else {
            if (c == '"' || c == '\\') out += '\\';
            out += static_cast<char>(c);
        }
    }
    out += '"';
}
void append(std::string& out, const Json& j) {
    switch (j.kind) {
    case Json::Null:
        out += "null";
        break;
    case Json::Boolean:
    case Json::Number:
        out += j.value;
        break;
    case Json::String:
        quote(out, j.value);
        break;
    case Json::Object:
        out += '{';
        for (auto& field : j.fields) {
            if (&field != &j.fields.front()) out += ',';
            quote(out, field.first);
            out += ':';
            append(out, field.second);
        }
        out += '}';
        break;
    case Json::Array:
        out += '[';
        for (auto& item : j.items) {
            if (&item != &j.items.front()) out += ',';
            append(out, item);
        }
        out += ']';
        break;
    }
}
} // namespace
Json Json::parse(std::string_view s) {
    return Reader(s).read();
}
Json Json::str(std::string s) {
    Json j;
    j.kind = String;
    j.value = std::move(s);
    return j;
}
Json Json::num(double n) {
    if (!std::isfinite(n)) invalid();
    Json j;
    j.kind = Number;
    j.value = decimalFromBinary64(n);
    return j;
}
Json Json::boolean(bool b) {
    Json j;
    j.kind = Boolean;
    j.value = b ? "true" : "false";
    return j;
}
Json Json::array() {
    Json j;
    j.kind = Array;
    return j;
}
Json Json::object() {
    Json j;
    j.kind = Object;
    return j;
}
const Json& Json::operator[](std::string_view key) const {
    for (auto i = fields.rbegin(); i != fields.rend(); ++i)
        if (i->first == key) return i->second;
    static const Json missing;
    return missing;
}
Json& Json::set(std::string key, Json j) {
    if (kind != Object) invalid();
    for (auto i = fields.rbegin(); i != fields.rend(); ++i)
        if (i->first == key) return i->second = std::move(j);
    return fields.emplace_back(std::move(key), std::move(j)).second;
}
std::string Json::text(std::string fallback) const {
    return kind == String ? value : fallback;
}
double Json::number(double fallback) const {
    double n;
    if (kind != Number || std::from_chars(value.data(), value.data() + value.size(), n).ec != std::errc{})
        return fallback;
    return n;
}
bool Json::flag(bool fallback) const {
    return kind == Boolean ? value == "true" : fallback;
}
std::string Json::dump() const {
    std::string s;
    append(s, *this);
    return s;
}

} // namespace qg
