#pragma once
#include "Rescue.hpp"

namespace penchat { namespace rescue {
// Called by the isolated sender. The spool contains only sanitized envelopes.
int sendFieldReports(const std::string &folder, const Config &config,int inherited=-1);
} }
