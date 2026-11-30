#pragma once
#include <string>
#include <vector>
#include <utility>
#include <string_view>

namespace qg {

struct Json {
    enum Kind { Null, Boolean, Number, String, Array, Object } kind = Null;
    std::string value;
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> fields;
    static Json parse(std::string_view);
    static Json str(std::string);
    static Json num(double);
    static Json boolean(bool);
    static Json array();
    static Json object();
    const Json& operator[](std::string_view) const;
    Json& set(std::string, Json);
    std::string text(std::string fallback = {}) const;
    double number(double fallback = 0) const;
    bool flag(bool fallback = false) const;
    std::string dump() const;
};

} // namespace qg
