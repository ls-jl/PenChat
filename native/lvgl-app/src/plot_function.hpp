#pragma once
#include "common.hpp"

struct _cairo;

namespace penchat {
// Evaluates only the bounded algebraic grammar used by the local plot tool.
constexpr size_t maximumPlotSpecBytes=4096;
struct PlotRange { double x0, x1, y0, y1; };
struct PlotCurve {
  std::string expression, name;
  std::function<double(double)> evaluate;
  std::vector<std::string> formula;
};
struct FunctionPlot {
  PlotRange range;
  std::vector<PlotCurve> curves;
};
FunctionPlot prepareFunctionPlot(const Json &arguments, const std::atomic<bool> &cancel);
void visitPlotSegments(const PlotCurve &curve, const PlotRange &range, int samples,
                       const std::function<void(double,double,double,double)> &visit,
                       double verticalTolerance = 0);
void selectPlotFont(_cairo *context, const std::string &path);
double plotTickStep(double span, int divisions);
double evaluatePlotExpression(const std::string &expression, double x);
std::string renderFunctionPlot(const Json &arguments, std::atomic<bool> &cancel,const std::string &fontPath={});
}
