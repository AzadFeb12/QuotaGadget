#pragma once
#include <windows.h>

struct WinHandle {
    HANDLE value;
    explicit WinHandle(HANDLE handle = nullptr) noexcept : value(handle) {}
    void close() noexcept { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); value=nullptr; }
    ~WinHandle() { close(); }
    WinHandle(const WinHandle&) = delete;
    WinHandle& operator=(const WinHandle&) = delete;
};
