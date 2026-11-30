#pragma once

#include <string>

namespace qg {

// The caller validates that the value is finite.
std::string decimalFromBinary64(double value);

} // namespace qg
