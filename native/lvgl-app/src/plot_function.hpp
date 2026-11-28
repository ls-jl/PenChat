#pragma once
#include "common.hpp"

namespace penchat {
// Evaluates only the bounded algebraic grammar used by the local plot tool.
double evaluatePlotExpression(const std::string &expression, double x);
std::string renderFunctionPlot(const Json &arguments, std::atomic<bool> &cancel,const std::string &fontPath={});
}
