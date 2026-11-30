#pragma once

#include "Handles.h"
#include "core/Json.h"

namespace qg {

struct HttpReply {
    unsigned long status{};
    Json data;
};

HttpReply httpsRequest(const wchar_t* host, const std::wstring& path, const std::wstring& headers,
                       const std::string& body, CancelToken stop);
HttpReply loopbackRequest(unsigned short port, bool tls, const std::wstring& path, const std::wstring& headers,
                          const std::string& body, CancelToken stop);

} // namespace qg
