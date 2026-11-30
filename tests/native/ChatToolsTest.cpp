#include "chat_memory.hpp"
#include "generated_image.hpp"
#include "plot_function.hpp"
#include "tools.hpp"
#include <cairo.h>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace penchat;
namespace {
void check(bool ok,const char *message) { if(!ok)throw std::runtime_error(message); }
template<class Work> void rejects(Work work) {
  bool failed=false;
  try {work();}catch(const std::exception &){failed=true;}
  check(failed,"invalid input accepted");
}

void checkPlotLabels(const std::string &fontPath, const PlotRange &range, int xLabelY, int yLabelX) {
  std::unique_ptr<cairo_surface_t,decltype(&cairo_surface_destroy)> surface(
      cairo_image_surface_create(CAIRO_FORMAT_RGB24,200,120),cairo_surface_destroy);
  std::unique_ptr<cairo_t,decltype(&cairo_destroy)> drawing(cairo_create(surface.get()),cairo_destroy);
  selectPlotFont(drawing.get(),fontPath);
  cairo_set_font_size(drawing.get(),13);
  drawPlotAxisLabels(drawing.get(),range,{0,0,200,120},5,5,5,0xffffff,0);
  cairo_surface_flush(surface.get());
  const auto *pixels=cairo_image_surface_get_data(surface.get());
  const int stride=cairo_image_surface_get_stride(surface.get());
  const auto inkIn=[&](int left,int top,int right,int bottom) {
    for(int y=top;y<bottom;++y)for(int x=left;x<right;++x)
      if(pixels[y*stride+x*4]>64)return true;
    return false;
  };
  check(inkIn(137,xLabelY,163,xLabelY+16),"X tick is not next to its axis");
  check(inkIn(yLabelX,23,yLabelX+25,37),"Y tick is not next to its axis");
}
}
int main(int argc,char **argv) {
  check(argc==2,"plot test needs a fixture font");
  checkPlotLabels(argv[1],{-10,10,-10,10},62,72);
  checkPlotLabels(argv[1],{10,30,10,30},98,3);
  checkPlotLabels(argv[1],{-30,-10,-30,-10},7,168);
  check(evaluatePlotExpression("y=-x^2+2x+2(1+x)",3)==5,"implicit multiplication or precedence");
  check(evaluatePlotExpression("2^3^2",0)==512,"right associative power");
  check(std::fabs(evaluatePlotExpression("sin(π/2)+ln(e)+log(100)",0)-4)<1e-8,"functions");
  check(std::isnan(evaluatePlotExpression("sqrt(x)",-1)),"out of domain");
  rejects([]{evaluatePlotExpression("x;print(7)",0);});
  rejects([]{evaluatePlotExpression(std::string(34,'(')+"x"+std::string(34,')'),0);});
  std::atomic<bool> cancel{false};
  const Json detailed={{"curves",Json::array({{{"expression","x*sin(1/x)-sqrt(x^2+1)+2e-3"}},
                                              {{"expression","1/(x-.13)"}}})}};
  const auto formatted=prepareFunctionPlot(detailed,cancel);
  const auto &notation=formatted.curves[0].formula;
  check(notation.size()==3&&notation[0]=="y=x\\cdot \\sin\\left(\\frac{1}{x}\\right)"
      &&notation[1].find("\\sqrt")!=std::string::npos
      &&notation[2].find("\\times 10^{-3}")!=std::string::npos,"display notation and additive wrap points");
  int segments=0;
  visitPlotSegments(formatted.curves[1],{-1,1,-6,6},24,[&](double x,double y,double nextX,double nextY){
    check((x<.13)==(nextX<.13)&&std::fabs(y)<=6&&std::fabs(nextY)<=6,"refinement crossed a pole or clipped range");
    ++segments;
  },.002);
  check(segments>24&&segments<=48,"adaptive refinement and bounded segment count");
  const Json graph={{"curves",Json::array({{{"expression","tan(x)"}},{{"expression","sqrt(x)"}},{{"expression","x^2"}}})}};
  const auto png=renderFunctionPlot(graph,cancel,argv[1]);
  const auto shape=validateGeneratedImage(png);
  check(shape["width"]==800&&shape["height"]==480,"plot png geometry");
  auto invalid=graph;invalid["x_min"]=30;
  rejects([&]{renderFunctionPlot(invalid,cancel);});
  cancel=true;
  rejects([&]{renderFunctionPlot(graph,cancel);});

  check(chatMemoryEnabled(Json::object()),"memory should default to on");
  check(!chatMemoryEnabled({{ChatMemoryEnabledKey,false}}),"explicit opt-out must persist");
  check(chatMemoryEnabled({{ChatMemoryEnabledKey,"invalid"}}),"invalid setting should use default");
  Json entries=Json::array();
  changeMemory(entries,"add","","I prefer short answers",false,"message_fixture");
  changeMemory(entries,"add","","Use kilometres",true);
  const auto id=entries[0]["id"].get<std::string>();
  check(entries[0]["source_message"]=="message_fixture","origin");
  rejects([&]{changeMemory(entries,"add","","My API key is xyz",false);});
  const auto baseline=entries;
  auto proposed=entries;
  changeMemory(proposed,"update",id,"I prefer detailed answers",false);
  changeMemory(entries,"update",id,"I prefer bullet points",true);
  check(!mergeMemoryChanges(entries,baseline,proposed),"manual edit conflict");
  check(entries[0]["text"]=="I prefer bullet points","conflict mutated records");
  auto other=baseline;
  changeMemory(other,"add","","Use metric units",true);
  check(mergeMemoryChanges(other,baseline,proposed)&&other.size()==3,"merge independent edit");
  check(memoryMatches(other,"kilometres").front()["text"]=="Use kilometres","relevance");
  changeMemory(other,"forget",id,"",true);
  check(other.size()==2,"forget");

  Json cfg={{"protocol","openai"},{"base_url","https://example.org/custom/v1"},
    {"api_key","test-only"},{"model","image-fixture"},{"shape","wide"}};
  check(imageApiBase("","https://example.org/custom/v1/chat/completions/")=="https://example.org/custom/v1",
        "inherited chat endpoint should resolve to the shared API base");
  check(imageApiBase("https://example.org/image/v1beta","https://example.org/chat/v1")=="https://example.org/image/v1beta",
        "explicit image API base should win");
  auto openai=generatedImageRequest(cfg,"A test image");
  check(openai.url=="https://example.org/custom/v1/images/generations"&&
    openai.body["size"]=="1536x1024"&&openai.headers["Authorization"]=="Bearer test-only","OpenAI wire");
  cfg["protocol"]="gemini";cfg["base_url"]="https://example.org/gemini/v1beta";
  auto gemini=generatedImageRequest(cfg,"A test image");
  check(gemini.url=="https://example.org/gemini/v1beta/models/image-fixture:generateContent"&&
    gemini.headers["x-goog-api-key"]=="test-only"&&!gemini.headers.contains("Authorization")&&
    gemini.body["generationConfig"]["imageConfig"]["aspectRatio"]=="3:2","Gemini wire");
  rejects([&]{decodeGeneratedImageResponse(cfg,{{"promptFeedback",{{"blockReason","SAFETY"}}}});});
  cfg["protocol"]="openai";
  rejects([&]{decodeGeneratedImageResponse(cfg,{{"data",Json::array({{{"url","http://example.org/img.png"}}})}});});
  rejects([&]{decodeGeneratedImageResponse(cfg,{{"data",Json::array({{{"b64_json","A==="}}})}});});
  cfg["base_url"]="https://test-only@example.org/v1";
  rejects([&]{generatedImageRequest(cfg,"A test image");});

  auto defs=wireToolDefinitions({{"web_enabled",false},{"plot_enabled",true},{"memory_enabled",true}});
  check(defs.size()==2&&defs[0]["name"]=="plot_function"&&defs[1]["name"]=="memory_search","per-tool gates");
  std::cout<<"Plot, memory, image adapters and independent registration passed\n";
}
