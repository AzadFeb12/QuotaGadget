#include "Handles.h"

namespace qg {

SrwLockGuard::SrwLockGuard(SrwLock& lock) noexcept : owner(&lock) {
    AcquireSRWLockExclusive(&lock.lock);
}
SrwLockGuard::SrwLockGuard(SrwLock& lock, CancelToken stop) noexcept {
    while (!stop.stop_requested()) {
        if (TryAcquireSRWLockExclusive(&lock.lock)) {
            owner = &lock;
            break;
        }
        if (stop.wait(25)) break;
    }
}
SrwLockGuard::SrwLockGuard(SrwLock& lock, bool tryOnly) noexcept {
    if (tryOnly) {
        if (TryAcquireSRWLockExclusive(&lock.lock)) owner = &lock;
    } else {
        AcquireSRWLockExclusive(&lock.lock);
        owner = &lock;
    }
}
SrwLockGuard::~SrwLockGuard() {
    if (owner) ReleaseSRWLockExclusive(&owner->lock);
}

} // namespace qg
