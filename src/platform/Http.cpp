#include "Http.h"
#include <stdexcept>

namespace qg {

namespace {
HttpReply request(const wchar_t* host, const std::wstring& path, const std::wstring& headers,
                  const std::string& body, CancelToken stop, INTERNET_PORT port = 443, bool tls = true) {
    const bool local = wcscmp(host, L"127.0.0.1") == 0;
    const int timeout = local ? 1500 : 8000;
    const auto deadline = GetTickCount64() + (local ? 4000 : 20000);
    if (stop.stop_requested() || (!local && !tls)) return {};
    WinHttpHandle session{WinHttpOpen(L"QuotaGadget/1",
                                      local ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.value || !WinHttpSetTimeouts(session.value, timeout, timeout, timeout, timeout)) return {};
    WinHttpHandle conn{WinHttpConnect(session.value, host, port, 0)};
    if (!conn.value) return {};
    WinHttpHandle req{WinHttpOpenRequest(conn.value, body.empty() ? L"GET" : L"POST", path.c_str(), nullptr,
                                         nullptr, nullptr, tls ? WINHTTP_FLAG_SECURE : 0)};
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!req.value || !WinHttpSetOption(req.value, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off))) return {};
    if (local && tls) {
        // The loopback daemon signs its own certificate. Keep expiry and hostname validation.
        DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA;
        if (!WinHttpSetOption(req.value, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags))) return {};
    }
    auto size = static_cast<DWORD>(body.size());
    if (!WinHttpSendRequest(req.value, headers.c_str(), static_cast<DWORD>(headers.size()),
                            body.empty() ? nullptr : const_cast<char*>(body.data()), size, size, 0) ||
        stop.stop_requested() || !WinHttpReceiveResponse(req.value, nullptr))
        return {};
    HttpReply r;
    DWORD bytes = sizeof(r.status);
    if (!WinHttpQueryHeaders(req.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &r.status,
                             &bytes, nullptr) ||
        r.status < 200 || r.status >= 300)
        return r;
    std::string output;
    char chunk[8192];
    do {
        if (stop.stop_requested() || GetTickCount64() >= deadline ||
            !WinHttpReadData(req.value, chunk, sizeof(chunk), &bytes) || output.size() + bytes > 4 * 1024 * 1024)
            return {};
        output.append(chunk, bytes);
    } while (bytes);
    try {
        r.data = Json::parse(output);
    } catch (const std::exception&) {
        return {};
    }
    return r;
}
} // namespace

HttpReply httpsRequest(const wchar_t* host, const std::wstring& path, const std::wstring& headers,
                       const std::string& body, CancelToken stop) {
    return request(host, path, headers, body, stop);
}

HttpReply loopbackRequest(unsigned short port, bool tls, const std::wstring& path, const std::wstring& headers,
                          const std::string& body, CancelToken stop) {
    return request(L"127.0.0.1", path, headers, body, stop, port, tls);
}

} // namespace qg
