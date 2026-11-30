#include "Decimal.h"

#include <array>
#include <bit>
#include <charconv>
#include <limits>

#ifdef _WINDOWS_
#error "core must not include Win32 headers"
#endif

namespace qg {
namespace {

constexpr unsigned base = 1'000'000'000;
constexpr unsigned digitsForRoundTrip = std::numeric_limits<double>::max_digits10;

class DecimalInteger {
public:
    explicit DecimalInteger(uint64_t value) {
        words[0] = static_cast<unsigned>(value % base);
        words[1] = static_cast<unsigned>(value / base);
        count = words[1] ? 2 : 1;
    }

    void multiply(unsigned factor) {
        uint64_t carry = 0;
        for (size_t i = 0; i < count; ++i) {
            const uint64_t product = uint64_t(words[i]) * factor + carry;
            words[i] = static_cast<unsigned>(product % base);
            carry = product / base;
        }
        if (carry) words[count++] = static_cast<unsigned>(carry);
    }

    char* write(char* out, char* end) const {
        out = std::to_chars(out, end, words[count - 1]).ptr;
        for (auto i = count - 1; i != 0; --i) {
            auto value = words[i - 1];
            out += 9;
            for (unsigned digit = 0; digit < 9; ++digit) {
                out[-1 - static_cast<int>(digit)] = static_cast<char>('0' + value % 10);
                value /= 10;
            }
        }
        return out;
    }

private:
    // A 53-bit significand times 5^1074 needs at most 767 decimal digits.
    std::array<unsigned, 86> words{};
    size_t count{};
};

} // namespace

std::string decimalFromBinary64(double value) {
    static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double) == sizeof(uint64_t));
    if (value == 0) return std::bit_cast<uint64_t>(value) >> 63 ? "-0" : "0";

    const auto bits = std::bit_cast<uint64_t>(value);
    const auto biased = static_cast<int>((bits >> 52) & 0x7ff);
    const uint64_t mantissa = (bits & ((uint64_t{1} << 52) - 1)) | (biased ? uint64_t{1} << 52 : 0);
    const int exponent = (biased ? biased : 1) - 1075;

    DecimalInteger decimal(mantissa);
    int scale = 0;
    if (exponent >= 0) {
        int shift = exponent;
        for (; shift >= 29; shift -= 29) decimal.multiply(1u << 29);
        if (shift) decimal.multiply(1u << shift);
    } else {
        // m / 2^n is exactly (m * 5^n) / 10^n.
        scale = exponent;
        int power = -exponent;
        for (; power >= 12; power -= 12) decimal.multiply(244'140'625);
        unsigned factor = 1;
        for (; power > 0; --power) factor *= 5;
        if (factor != 1) decimal.multiply(factor);
    }

    char exact[774];
    auto* end = decimal.write(exact, exact + sizeof(exact));
    int scientificExponent = static_cast<int>(end - exact) + scale - 1;
    if (end - exact > digitsForRoundTrip) {
        char* round = exact + digitsForRoundTrip;
        bool moreDigits = false;
        for (auto* p = round + 1; p != end; ++p) moreDigits |= *p != '0';
        if (*round > '5' || (*round == '5' && (moreDigits || (round[-1] - '0') % 2))) {
            auto* p = round;
            while (p != exact && p[-1] == '9') *--p = '0';
            if (p == exact) {
                *p = '1';
                ++scientificExponent;
            } else
                ++p[-1];
        }
        end = round;
    }
    while (end - exact > 1 && end[-1] == '0') --end;

    std::string result = bits >> 63 ? "-" : "";
    const auto digits = static_cast<int>(end - exact);
    const auto integerDigits = scientificExponent + 1;
    if (integerDigits >= 1 && integerDigits <= 17) {
        const auto prefix = integerDigits < digits ? integerDigits : digits;
        result.append(exact, static_cast<size_t>(prefix));
        if (integerDigits > digits)
            result.append(static_cast<size_t>(integerDigits - digits), '0');
        else if (integerDigits < digits) {
            result += '.';
            result.append(exact + integerDigits, end);
        }
    } else {
        result += exact[0];
        if (digits > 1) {
            result += '.';
            result.append(exact + 1, end);
        }
        result += 'e';
        char power[8];
        const auto written = std::to_chars(power, power + sizeof(power), scientificExponent);
        result.append(power, written.ptr);
    }
    return result;
}

} // namespace qg
