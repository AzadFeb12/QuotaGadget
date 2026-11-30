#pragma once
#include "core/Scheduler.h"
#include "platform/Process.h"

namespace qg {

namespace cliUpdate {
Results run(const Targets&, CancelToken, bool (*busy)(ProviderKind) = qg::isProviderCliInUse);
}

} // namespace qg
