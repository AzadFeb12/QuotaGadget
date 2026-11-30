#include "Config.h"

#include <chrono>

#ifdef _WINDOWS_
#error "core must not include Win32 headers"
#endif

namespace qg {

int64_t parseIsoTimestamp(std::string_view text) {
    using namespace std::chrono;
    if (text.size() < 19 || text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' ||
        text[16] != ':')
        return 0;
    const auto decimal = [&](size_t start, size_t count) {
        int value = 0;
        for (const char ch : text.substr(start, count)) {
            if (ch < '0' || ch > '9') return -1;
            value = value * 10 + ch - '0';
        }
        return value;
    };
    const int yearValue = decimal(0, 4);
    const year_month_day date{year(yearValue), month(static_cast<unsigned>(decimal(5, 2))),
                              day(static_cast<unsigned>(decimal(8, 2)))};
    const auto hour = decimal(11, 2);
    const auto minute = decimal(14, 2);
    const auto second = decimal(17, 2);
    if (yearValue < 1601 || !date.ok() || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 ||
        second > 59)
        return 0;
    size_t pos = 19;
    if (pos < text.size() && text[pos] == '.') {
        const auto first = ++pos;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
        if (pos == first) return 0;
    }
    int offset = 0;
    const auto zone = text.substr(pos);
    if (!zone.empty() && zone != "Z") {
        if (zone.size() != 6 || (zone[0] != '+' && zone[0] != '-') || zone[3] != ':') return 0;
        const auto hours = decimal(pos + 1, 2);
        const auto minutes = decimal(pos + 4, 2);
        if (hours < 0 || hours > 23 || minutes < 0 || minutes > 59) return 0;
        offset = (hours * 3600 + minutes * 60) * (zone[0] == '+' ? 1 : -1);
    }
    return duration_cast<seconds>(sys_days(date).time_since_epoch()).count() + hour * 3600 + minute * 60 + second -
           offset;
}

std::string formatIsoTimestamp(int64_t epoch) {
    using namespace std::chrono;
    if (epoch < -11644473600LL || epoch > 253402300799LL) return {};
    const sys_seconds instant{seconds(epoch)};
    const auto midnight = floor<days>(instant);
    const year_month_day date{midnight};
    const hh_mm_ss time{instant - midnight};
    std::string result = "0000-00-00T00:00:00Z";
    const auto digits = [&](size_t pos, int64_t value, size_t count) {
        while (count) {
            result[pos + --count] = static_cast<char>('0' + value % 10);
            value /= 10;
        }
    };
    digits(0, static_cast<int>(date.year()), 4);
    digits(5, static_cast<unsigned>(date.month()), 2);
    digits(8, static_cast<unsigned>(date.day()), 2);
    digits(11, time.hours().count(), 2);
    digits(14, time.minutes().count(), 2);
    digits(17, time.seconds().count(), 2);
    return result;
}

} // namespace qg
