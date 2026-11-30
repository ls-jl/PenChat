#include "plot_function.hpp"
#include <cairo.h>
#include <cairo-ft.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stb_image_write.h>
#include <cstring>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace penchat {
namespace {
constexpr double Pi = 3.14159265358979323846;
enum class Op { Number, X, Add, Subtract, Multiply, Divide, Power, Negate,
                Sin, Cos, Tan, Asin, Acos, Atan, Sqrt, Abs, Ln, Log, Exp };
struct Instruction { Op op; double number=0; std::string notation; };
struct Expression {
  std::vector<Instruction> code;
  std::vector<std::string> formula() const;
  double operator()(double x) const {
    std::array<double,256> stack;
    size_t n=0;
    for (const auto &i : code) {
      switch (i.op) {
        case Op::Number: stack[n++]=i.number; continue;
        case Op::X: stack[n++]=x; continue;
        case Op::Add: stack[n-2]+=stack[n-1]; --n; break;
        case Op::Subtract: stack[n-2]-=stack[n-1]; --n; break;
        case Op::Multiply: stack[n-2]*=stack[n-1]; --n; break;
        case Op::Divide: stack[n-2]/=stack[n-1]; --n; break;
        case Op::Power: stack[n-2]=std::pow(stack[n-2],stack[n-1]); --n; break;
        case Op::Negate: stack[n-1]=-stack[n-1]; break;
        case Op::Sin: stack[n-1]=std::sin(stack[n-1]); break;
        case Op::Cos: stack[n-1]=std::cos(stack[n-1]); break;
        case Op::Tan: stack[n-1]=std::tan(stack[n-1]); break;
        case Op::Asin: stack[n-1]=std::asin(stack[n-1]); break;
        case Op::Acos: stack[n-1]=std::acos(stack[n-1]); break;
        case Op::Atan: stack[n-1]=std::atan(stack[n-1]); break;
        case Op::Sqrt: stack[n-1]=std::sqrt(stack[n-1]); break;
        case Op::Abs: stack[n-1]=std::fabs(stack[n-1]); break;
        case Op::Ln: stack[n-1]=std::log(stack[n-1]); break;
        case Op::Log: stack[n-1]=std::log10(stack[n-1]); break;
        case Op::Exp: stack[n-1]=std::exp(stack[n-1]); break;
      }
      if (!std::isfinite(stack[n-1])) return std::numeric_limits<double>::quiet_NaN();
    }
    return stack[0];
  }
};

std::vector<std::string> Expression::formula() const {
  // Keep additive terms separate so the formula rail can wrap between terms
  // without breaking a fraction, radical or a parenthesized expression.
  enum Precedence { Sum, Product, Unary, Power, Atom };
  struct Term {
    std::vector<std::string> pieces;
    Precedence precedence=Atom;
    std::string text(Precedence minimum=Sum) const {
      std::string result;
      for(const auto &piece:pieces)result+=piece;
      return precedence<minimum?"\\left("+result+"\\right)":result;
    }
  };
  std::vector<Term> stack;
  const auto take=[&] {
    auto term=std::move(stack.back());
    stack.pop_back();
    return term;
  };
  const auto push=[&](std::string text,Precedence precedence=Atom) {
    stack.push_back({{std::move(text)},precedence});
  };
  for(const auto &i:code) {
    switch(i.op) {
      case Op::Number: push(i.notation); break;
      case Op::X: push("x"); break;
      case Op::Add:
      case Op::Subtract: {
        const auto rhs=take();
        auto &lhs=stack.back();
        lhs.pieces.push_back((i.op==Op::Add?"{}+":"{}-")+rhs.text(Product));
        lhs.precedence=Sum;
        break;
      }
      case Op::Multiply:
      case Op::Divide:
      case Op::Power: {
        const auto rhs=take(),lhs=take();
        if(i.op==Op::Multiply)push(lhs.text(Product)+"\\cdot "+rhs.text(Power),Product);
        else if(i.op==Op::Divide)push("\\frac{"+lhs.text()+"}{"+rhs.text()+"}");
        else push("{"+lhs.text(Atom)+"}^{"+rhs.text()+"}",Power);
        break;
      }
      case Op::Negate: push("-"+take().text(Power),Unary); break;
      case Op::Sqrt: push("\\sqrt{"+take().text()+"}"); break;
      case Op::Abs: push("\\left|"+take().text()+"\\right|"); break;
      default: {
        static const char *names[]={"\\sin","\\cos","\\tan","\\arcsin","\\arccos","\\arctan",
                                     nullptr,nullptr,"\\ln","\\log","\\exp"};
        push(std::string(names[int(i.op)-int(Op::Sin)])+"\\left("+take().text()+"\\right)");
        break;
      }
    }
  }
  auto terms=std::move(stack.back().pieces);
  terms.front().insert(0,"y=");
  return terms;
}

class Parser {
  const std::string &text_;
  size_t p_=0;
  Expression result_;
  char peek() {
    while (p_<text_.size()&&std::isspace(static_cast<unsigned char>(text_[p_]))) ++p_;
    return p_<text_.size()?text_[p_]:0;
  }
  bool take(char c) { if(peek()!=c)return false; ++p_;return true; }
  bool pi() const { return text_.compare(p_,2,"π")==0; }
  [[noreturn]] void error(const std::string &why) const {
    throw std::runtime_error("函数表达式第 "+std::to_string(p_+1)+" 字节："+why);
  }
  void emit(Op op, double value=0,std::string notation={}) {
    if(result_.code.size()>=256)error("表达式过于复杂");
    result_.code.push_back({op,value,std::move(notation)});
  }
  void sum(int depth) {
    if(depth>32)error("嵌套超过 32 层");
    product(depth);
    for(;;) {
      if(take('+')) {product(depth);emit(Op::Add);}
      else if(take('-')) {product(depth);emit(Op::Subtract);}
      else return;
    }
  }
  void product(int depth) {
    unary(depth);
    for(;;) {
      if(take('*')) {unary(depth);emit(Op::Multiply);}
      else if(take('/')) {unary(depth);emit(Op::Divide);}
      else if(peek()=='('||std::isalpha(static_cast<unsigned char>(peek()))||pi()) {
        unary(depth);emit(Op::Multiply);
      } else return;
    }
  }
  void unary(int depth) {
    if(depth>32)error("嵌套超过 32 层");
    if(take('+')) {unary(depth+1);return;}
    if(take('-')) {unary(depth+1);emit(Op::Negate);return;}
    atom(depth);
    if(take('^')) {unary(depth+1);emit(Op::Power);}
  }
  void atom(int depth) {
    if(take('(')) {sum(depth+1);if(!take(')'))error("缺少右括号");return;}
    if(pi()) {p_+=2;emit(Op::Number,Pi,"\\pi");return;}
    if(std::isdigit(static_cast<unsigned char>(peek()))||peek()=='.') {
      const auto start=p_;
      while(p_<text_.size()&&std::isdigit(static_cast<unsigned char>(text_[p_])))++p_;
      if(p_<text_.size()&&text_[p_]=='.') {
        ++p_;while(p_<text_.size()&&std::isdigit(static_cast<unsigned char>(text_[p_])))++p_;
      }
      if(p_+1<text_.size()&&(text_[p_]=='e'||text_[p_]=='E')&&
         (std::isdigit(static_cast<unsigned char>(text_[p_+1]))||text_[p_+1]=='+'||text_[p_+1]=='-')) {
        size_t end=p_+1;
        if(text_[end]=='+'||text_[end]=='-')++end;
        const auto digits=end;
        while(end<text_.size()&&std::isdigit(static_cast<unsigned char>(text_[end])))++end;
        if(digits!=end)p_=end;
      }
      const auto token=text_.substr(start,p_-start);
      char *end=nullptr;
      const double n=std::strtod(token.c_str(),&end);
      if(token=="."||!end||*end||!std::isfinite(n))error("数字无效");
      const auto exponent=token.find_first_of("eE");
      emit(Op::Number,n,exponent==std::string::npos?token:
           token.substr(0,exponent)+"\\times 10^{"+token.substr(exponent+1)+"}");return;
    }
    const auto start=p_;
    while(p_<text_.size()&&std::isalpha(static_cast<unsigned char>(text_[p_])))++p_;
    const auto name=text_.substr(start,p_-start);
    if(name=="x") {emit(Op::X);return;}
    if(name=="pi"||name=="e") {emit(Op::Number,name=="pi"?Pi:std::exp(1.),name=="pi"?"\\pi":"e");return;}
    static const std::map<std::string,Op> functions{
      {"sin",Op::Sin},{"cos",Op::Cos},{"tan",Op::Tan},{"asin",Op::Asin},{"acos",Op::Acos},
      {"atan",Op::Atan},{"sqrt",Op::Sqrt},{"abs",Op::Abs},{"ln",Op::Ln},{"log",Op::Log},{"exp",Op::Exp}};
    auto f=functions.find(name);
    if(f==functions.end())error("需要数字、x 或支持的函数");
    if(!take('('))error("函数参数须用括号");
    sum(depth+1);
    if(!take(')'))error("缺少右括号");
    emit(f->second);
  }
public:
  explicit Parser(const std::string &text):text_(text) {}
  Expression parse() {
    if(text_.empty()||text_.size()>384)error("长度无效或超过 384 字节");
    if(take('y')&&!take('='))error("仅支持 y=f(x)");
    sum(0);
    if(peek()||p_<text_.size())error("存在无法识别的字符");
    return std::move(result_);
  }
};
}
void selectPlotFont(cairo_t *cr,const std::string &path) {
  if(!path.empty()) {
    struct Font {
      FT_Library library=nullptr;
      FT_Face face=nullptr;
      ~Font(){if(face)FT_Done_Face(face);if(library)FT_Done_FreeType(library);}
    };
    auto font=std::unique_ptr<Font>(new Font);
    if(!FT_Init_FreeType(&font->library)&&!FT_New_Face(font->library,path.c_str(),0,&font->face)) {
      auto handle=cairo_ft_font_face_create_for_ft_face(font->face,0);
      static cairo_user_data_key_t key;
      if(cairo_font_face_set_user_data(handle,&key,font.get(),[](void *owner){
           delete static_cast<Font *>(owner);
         })==CAIRO_STATUS_SUCCESS) {
        font.release();
        cairo_set_font_face(cr,handle);
        cairo_font_face_destroy(handle);
        return;
      }
      cairo_font_face_destroy(handle);
    }
  }
  cairo_select_font_face(cr,"Sans",CAIRO_FONT_SLANT_NORMAL,CAIRO_FONT_WEIGHT_NORMAL);
}
double plotTickStep(double span, int divisions) {
  const double target=span/divisions, base=std::pow(10.,std::floor(std::log10(target)));
  const double ratio=target/base;
  return base*(ratio<=1?1:ratio<=2?2:ratio<=5?5:10);
}

void drawPlotAxisLabels(cairo_t *cr, const PlotRange &range, const PlotBounds &bounds,
                        double xStep, double yStep, double gap, uint32_t ink, uint32_t background) {
  const auto px=[&](double x){return bounds.left+(x-range.x0)/(range.x1-range.x0)*(bounds.right-bounds.left);};
  const auto py=[&](double y){return bounds.bottom-(y-range.y0)/(range.y1-range.y0)*(bounds.bottom-bounds.top);};
  // When zero is out of view, keep its labels at the nearest frame edge.
  const double axisX=px(std::max(range.x0,std::min(range.x1,0.)));
  const double axisY=py(std::max(range.y0,std::min(range.y1,0.)));
  const bool originVisible=range.x0<=0&&range.x1>=0&&range.y0<=0&&range.y1>=0;
  const PlotBounds safe{bounds.left+gap,bounds.top+gap,bounds.right-gap,bounds.bottom-gap};
  const double mask=gap/3;
  std::vector<PlotBounds> placed;
  placed.reserve(35);
  const auto color=[&](uint32_t rgb,double opacity) {
    cairo_set_source_rgba(cr,((rgb>>16)&255)/255.,((rgb>>8)&255)/255.,(rgb&255)/255.,opacity);
  };
  const auto measure=[&](const char *text) {
    cairo_text_extents_t extents{};
    cairo_text_extents(cr,text,&extents);
    return extents;
  };
  const auto draw=[&](const char *text,const cairo_text_extents_t &extents,double x,double y) {
    x=std::round(x);y=std::round(y);
    const PlotBounds box{x-mask,y-mask,x+extents.width+mask,y+extents.height+mask};
    if(box.left<safe.left||box.top<safe.top||box.right>safe.right||box.bottom>safe.bottom)return;
    for(const auto &prior:placed)
      if(box.left<prior.right&&box.right>prior.left&&box.top<prior.bottom&&box.bottom>prior.top)return;
    color(background,.84);
    cairo_rectangle(cr,box.left,box.top,box.right-box.left,box.bottom-box.top);
    cairo_fill(cr);
    color(ink,1);
    cairo_move_to(cr,x-extents.x_bearing,y-extents.y_bearing);
    cairo_show_text(cr,text);
    placed.push_back(box);
  };
  cairo_font_extents_t font{};
  cairo_font_extents(cr,&font);
  const bool below=axisY+gap+font.ascent+mask<=safe.bottom;
  const auto xRow=[&](double height) {
    return below?std::max(axisY+gap,safe.top+gap):std::min(axisY-gap,safe.bottom-gap)-height;
  };
  const auto yColumn=[&](double width) {
    const double left=std::min(axisX-gap,safe.right-gap)-width;
    return left>=safe.left+mask?left:std::max(axisX+gap,safe.left+gap);
  };
  if(originVisible) {
    const auto zero=measure("0");
    draw("0",zero,yColumn(zero.width),xRow(zero.height));
  }
  const auto xName=measure("x"),yName=measure("y");
  draw("x",xName,safe.right-gap-xName.width,xRow(xName.height));
  draw("y",yName,yColumn(yName.width),safe.top+gap);
  for(bool horizontal:{true,false}) {
    const auto low=horizontal?range.x0:range.y0,high=horizontal?range.x1:range.y1;
    const auto step=horizontal?xStep:yStep;
    const auto first=std::ceil(low/step);
    for(int i=0;i<16;++i) {
      const auto tick=(first+i)*step;
      if(tick>high)break;
      const bool zero=std::fabs(tick)<step*1e-6;
      if(zero&&originVisible)continue;
      char label[30];
      std::snprintf(label,sizeof(label),"%.6g",zero?0.:tick);
      const auto extents=measure(label);
      if(horizontal)draw(label,extents,px(tick)-extents.width/2,xRow(extents.height));
      else draw(label,extents,yColumn(extents.width),py(tick)-extents.height/2);
    }
  }
}

double evaluatePlotExpression(const std::string &expression,double x) {
  return Parser(expression).parse()(x);
}
FunctionPlot prepareFunctionPlot(const Json &args,const std::atomic<bool> &cancel) {
  const auto &lines=args.at("curves");
  if(!lines.is_array()||lines.empty()||lines.size()>3)throw std::runtime_error("请选择 1 至 3 条函数");
  FunctionPlot plot{};
  for(const auto &entry:lines) {
    if(!entry.is_object()||entry.size()>2||!entry.contains("expression")||
       (entry.size()==2&&!entry.contains("name")))
      throw std::runtime_error("每条曲线需要 expression，可选 name");
    const auto expression=entry.at("expression").get<std::string>();
    const auto name=entry.value("name",std::string());
    if(name.size()>96)throw std::runtime_error("曲线名称过长");
    auto code=Parser(expression).parse();
    auto formula=code.formula();
    plot.curves.push_back({expression,name,[code=std::move(code)](double x){return code(x);},std::move(formula)});
  }
  const auto valid=[](double low,double high) {
    return std::isfinite(low)&&std::isfinite(high)&&std::fabs(low)<=1e9&&std::fabs(high)<=1e9&&high-low>=1e-8;
  };
  const auto x0=args.value("x_min",-10.0),x1=args.value("x_max",10.0);
  if(!valid(x0,x1))throw std::runtime_error("横轴范围无效");
  constexpr int Samples=1536;
  std::vector<double> finite;
  for(const auto &curve:plot.curves) {
    for(int i=0;i<=Samples;++i) {
      if(i%64==0&&cancel)throw std::runtime_error("绘图已取消");
      const auto y=curve.evaluate(x0+(x1-x0)*i/Samples);
      if(std::isfinite(y)&&std::fabs(y)<=1e9)finite.push_back(y);
    }
  }
  if(finite.empty())throw std::runtime_error("指定范围内没有可绘制的函数值");
  std::sort(finite.begin(),finite.end());
  auto low=finite[finite.size()/50],high=finite[finite.size()-1-finite.size()/50];
  const double pad=std::max({(high-low)*.1,std::max(std::fabs(low),std::fabs(high))*1e-8,1e-6});
  if(high-low<1e-8){low-=1;high+=1;}
  const auto y0=args.value("y_min",std::max(-1e9,low-pad)),y1=args.value("y_max",std::min(1e9,high+pad));
  if(!valid(y0,y1))throw std::runtime_error("纵轴范围无效");
  plot.range={x0,x1,y0,y1};
  return plot;
}
void visitPlotSegments(const PlotCurve &curve,const PlotRange &range,int samples,
                       const std::function<void(double,double,double,double)> &visit,
                       double verticalTolerance) {
  const auto ymax=range.y1,ymin=range.y0,span=ymax-ymin;
  const auto step=(range.x1-range.x0)/samples;
  const auto emit=[&](double left,double a,double right,double b) {
    const auto clip=[&](double x,double y) {
      const auto edge=std::max(ymin,std::min(ymax,y));
      return y==edge?x:left+(right-left)*(edge-a)/(b-a);
    };
    visit(clip(left,a),std::max(ymin,std::min(ymax,a)),clip(right,b),std::max(ymin,std::min(ymax,b)));
  };
  // Refine curves in screen space. Bound extra evaluations so a function
  // oscillating about a singularity cannot monopolize the UI thread.
  int refinements=samples;
  const auto segment=[&](const auto &self,double left,double a,double right,double b,int depth)->void {
    const bool endpoints=std::isfinite(a)&&std::isfinite(b);
    const bool visible=endpoints&&std::max(a,b)>=ymin&&std::min(a,b)<=ymax;
    if(!verticalTolerance&&(!visible||std::fabs(b-a)>span*.7))return;
    const double midX=(left+right)/2,mid=curve.evaluate(midX);
    const bool middle=std::isfinite(mid);
    const auto error=std::fabs(mid-(a+b)/2);
    const bool continuous=endpoints&&middle&&std::fabs(b-a)<=span*.7;
    if(continuous&&error<=(verticalTolerance?verticalTolerance:span*.16)) {
      if(visible)emit(left,a,right,b);
      return;
    }
    const bool inFrame=middle&&mid>=ymin&&mid<=ymax;
    if(depth&&refinements>0&&(visible||inFrame||(!endpoints&&middle))) {
      --refinements;
      self(self,left,a,midX,mid,depth-1);
      self(self,midX,mid,right,b,depth-1);
    } else if(continuous&&visible&&error<=span*.16)emit(left,a,right,b);
  };
  auto left=range.x0,a=curve.evaluate(left);
  for(int i=1;i<=samples;++i) {
    const auto right=range.x0+step*i,b=curve.evaluate(right);
    segment(segment,left,a,right,b,verticalTolerance?3:0);
    left=right;a=b;
  }
}
std::string renderFunctionPlot(const Json &args,std::atomic<bool> &cancel,const std::string &fontPath) {
  const auto plot=prepareFunctionPlot(args,cancel);
  const auto x0=plot.range.x0,x1=plot.range.x1,y0=plot.range.y0,y1=plot.range.y1;
  constexpr int W=800,H=480,L=92,T=22,R=774,B=360;
  std::unique_ptr<cairo_surface_t,decltype(&cairo_surface_destroy)> surface(
    cairo_image_surface_create(CAIRO_FORMAT_RGB24,W,H),cairo_surface_destroy);
  std::unique_ptr<cairo_t,decltype(&cairo_destroy)> canvas(cairo_create(surface.get()),cairo_destroy);
  auto cr=canvas.get();
  if(cairo_status(cr)!=CAIRO_STATUS_SUCCESS)throw std::runtime_error("不能分配绘图画布");
  const auto px=[&](double x){return L+(x-x0)/(x1-x0)*(R-L);};
  const auto py=[&](double y){return B-(y-y0)/(y1-y0)*(B-T);};
  const auto color=[&](double r,double g,double b){cairo_set_source_rgb(cr,r,g,b);};
  const auto line=[&](double a,double b,double x,double y) {
    cairo_move_to(cr,a,b);cairo_line_to(cr,x,y);cairo_stroke(cr);
  };
  const auto caption=[&](double x,double y,const std::string &s) {
    cairo_move_to(cr,x,y);cairo_show_text(cr,s.c_str());
  };
  color(.98,.985,1);cairo_paint(cr);
  selectPlotFont(cr,fontPath);
  cairo_set_font_size(cr,15);cairo_set_line_width(cr,1);
  const double xStep=plotTickStep(x1-x0,7),yStep=plotTickStep(y1-y0,7);
  for(bool horizontal:{true,false}) {
    const auto lo=horizontal?x0:y0,hi=horizontal?x1:y1,step=horizontal?xStep:yStep;
    for(int i=0;i<12;++i) {
      const auto tick=(std::ceil(lo/step)+i)*step;
      if(tick>hi)break;
      const auto coordinate=horizontal?px(tick):py(tick);
      color(.85,.87,.91);
      if(horizontal)line(coordinate,T,coordinate,B);else line(L,coordinate,R,coordinate);
    }
  }
  color(.3,.36,.44);cairo_rectangle(cr,L,T,R-L,B-T);cairo_stroke(cr);
  if(x0<0&&x1>0)line(px(0),T,px(0),B);
  if(y0<0&&y1>0)line(L,py(0),R,py(0));
  const double shades[][3]={{.04,.31,.77},{.75,.08,.21},{.03,.47,.27}};
  for(size_t n=0;n<plot.curves.size();++n) {
    cairo_save(cr);cairo_rectangle(cr,L,T,R-L,B-T);cairo_clip(cr);
    color(shades[n][0],shades[n][1],shades[n][2]);cairo_set_line_width(cr,2.5);
    visitPlotSegments(plot.curves[n],plot.range,1536,[&](double xa,double ya,double xb,double yb){
      line(px(xa),py(ya),px(xb),py(yb));
    });
    cairo_restore(cr);
    color(shades[n][0],shades[n][1],shades[n][2]);
    const int y=B+52+int(n)*20;
    cairo_set_line_width(cr,3);line(L,y-5,L+20,y-5);
    cairo_save(cr);cairo_rectangle(cr,L+28,y-17,R-L-28,20);cairo_clip(cr);
    const auto &curve=plot.curves[n];
    caption(L+28,y,curve.name.empty()?curve.expression:curve.name+"  "+curve.expression);
    cairo_restore(cr);
  }
  drawPlotAxisLabels(cr,plot.range,{L,T,R,B},xStep,yStep,5,0x2e3b52,0xfafbff);
  if(cancel)throw std::runtime_error("绘图已取消");
  std::string png;
  cairo_surface_flush(surface.get());
  const auto surfaceData=cairo_image_surface_get_data(surface.get());
  const int stride=cairo_image_surface_get_stride(surface.get());
  std::vector<unsigned char> pixels(W*H*3);
  for(int y=0;y<H;++y)for(int x=0;x<W;++x) {
    uint32_t color=0;
    std::memcpy(&color,surfaceData+y*stride+x*4,4);
    const auto i=(y*W+x)*3;
    pixels[i]=uint8_t(color>>16);pixels[i+1]=uint8_t(color>>8);pixels[i+2]=uint8_t(color);
  }
  const auto append=[](void *context,void *data,int size) {
    static_cast<std::string *>(context)->append(static_cast<const char *>(data),size);
  };
  if(!stbi_write_png_to_func(append,&png,W,H,3,pixels.data(),W*3)||png.empty())
    throw std::runtime_error("函数图像编码失败");
  return png;
}
}
