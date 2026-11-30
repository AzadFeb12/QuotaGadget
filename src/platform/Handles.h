#pragma once

#include <windows.h>
#include <winhttp.h>
#include <atomic>
#include <system_error>
#include <utility>

namespace qg {

template <class T, auto Close, bool HasInvalidSentinel = false> class UniqueHandle {
public:
    T value{};

    UniqueHandle() noexcept = default;
    explicit UniqueHandle(T handle) noexcept : value(handle) {}
    ~UniqueHandle() { close(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;
    UniqueHandle(UniqueHandle&& other) noexcept : value(std::exchange(other.value, T{})) {}
    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            close();
            value = std::exchange(other.value, T{});
        }
        return *this;
    }

    explicit operator bool() const noexcept {
        if constexpr (HasInvalidSentinel)
            return value && value != INVALID_HANDLE_VALUE;
        else
            return value != T{};
    }

    void close() noexcept {
        if (*this) Close(value);
        value = T{};
    }
};

using KernelHandle = UniqueHandle<HANDLE, CloseHandle, true>;
using RegKeyHandle = UniqueHandle<HKEY, RegCloseKey>;
using WinHttpHandle = UniqueHandle<HINTERNET, WinHttpCloseHandle>;
using IconHandle = UniqueHandle<HICON, DestroyIcon>;
using MenuHandle = UniqueHandle<HMENU, DestroyMenu>;
using FindHandle = UniqueHandle<HANDLE, FindClose, true>;

class CancelSource;

class CancelToken {
public:
    CancelToken() = default;
    bool stop_requested() const noexcept { return cancelled && cancelled->load(std::memory_order_acquire); }
    HANDLE event() const noexcept { return signal; }
    bool wait(DWORD milliseconds) const noexcept {
        if (signal) return WaitForSingleObject(signal, milliseconds) == WAIT_OBJECT_0;
        Sleep(milliseconds);
        return false;
    }

private:
    friend class CancelSource;
    CancelToken(const std::atomic<bool>* flag, HANDLE handle) : cancelled(flag), signal(handle) {}
    const std::atomic<bool>* cancelled{};
    HANDLE signal{};
};

class CancelSource {
    std::atomic<bool> cancelled{};
    KernelHandle signal{CreateEventW(nullptr, TRUE, FALSE, nullptr)};

public:
    CancelSource() {
        if (!signal) throw std::system_error(static_cast<int>(GetLastError()), std::system_category());
    }
    CancelToken token() const noexcept { return CancelToken(&cancelled, signal.value); }
    void requestStop() noexcept {
        cancelled.store(true, std::memory_order_release);
        SetEvent(signal.value);
    }
};

class SrwLock {
    friend class SrwLockGuard;
    SRWLOCK lock = SRWLOCK_INIT;
};

class SrwLockGuard {
    SrwLock* owner{};

public:
    explicit SrwLockGuard(SrwLock& lock) noexcept : owner(&lock) { AcquireSRWLockExclusive(&lock.lock); }
    SrwLockGuard(SrwLock& lock, CancelToken stop) noexcept {
        while (!stop.stop_requested()) {
            if (TryAcquireSRWLockExclusive(&lock.lock)) {
                owner = &lock;
                break;
            }
            if (stop.wait(25)) break;
        }
    }
    SrwLockGuard(SrwLock& lock, bool tryOnly) noexcept {
        if (tryOnly) {
            if (TryAcquireSRWLockExclusive(&lock.lock)) owner = &lock;
        } else {
            AcquireSRWLockExclusive(&lock.lock);
            owner = &lock;
        }
    }
    ~SrwLockGuard() {
        if (owner) ReleaseSRWLockExclusive(&owner->lock);
    }
    SrwLockGuard(const SrwLockGuard&) = delete;
    SrwLockGuard& operator=(const SrwLockGuard&) = delete;
    explicit operator bool() const noexcept { return owner != nullptr; }
};

} // namespace qg
