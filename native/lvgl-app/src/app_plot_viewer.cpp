#include "app.hpp"
#include "src/misc/cache/instance/lv_image_cache.h"
#include <cmath>
#include <cstdio>

namespace penchat {
namespace {
uint32_t curveInk(size_t curve) {
  static const uint32_t Dark[]={0x74aeff,0xff879c,0x67d6ad};
  static const uint32_t Light[]={0x215cc2,0xb62b50,0x087858};
  return (theme::mode()==theme::Mode::Light?Light:Dark)[curve];
}
std::string tickLabel(double value,double step) {
  char label[30];
  std::snprintf(label,sizeof(label),"%.6g",std::fabs(value)<step*1e-6?0.:value);
  return label;
}
void plotColor(cairo_t *drawing,uint32_t rgb,double alpha=1.) {
  cairo_set_source_rgba(drawing,((rgb>>16)&255)/255.,((rgb>>8)&255)/255.,(rgb&255)/255.,alpha);
}
struct PlotCanvas {
  App *app;
  // Reuse one surface at the actual canvas size. LVGL consumes it on the UI
  // thread, so both axes and the curves reach a flush together.
  std::unique_ptr<cairo_surface_t,decltype(&cairo_surface_destroy)> surface;
  std::unique_ptr<cairo_t,decltype(&cairo_destroy)> context;
  lv_image_dsc_t image{};
  PlotRange range{};
  std::array<bool,3> visible{};
  bool drawn=false;

  PlotCanvas(App *owner,int width,int height,const std::string &fontPath)
      : app(owner),surface(cairo_image_surface_create(CAIRO_FORMAT_RGB24,width,height),cairo_surface_destroy),
        context(cairo_create(surface.get()),cairo_destroy) {
    if(cairo_status(context.get())!=CAIRO_STATUS_SUCCESS)return;
    selectPlotFont(context.get(),fontPath);
    image.header.magic=LV_IMAGE_HEADER_MAGIC;
    image.header.cf=LV_COLOR_FORMAT_XRGB8888;
    image.header.w=width;
    image.header.h=height;
    image.header.stride=cairo_image_surface_get_stride(surface.get());
    image.data_size=image.header.stride*height;
    image.data=cairo_image_surface_get_data(surface.get());
  }
  ~PlotCanvas() {lv_image_cache_drop(&image);}
};
}

void App::buildPlotViewer() {
  const auto &palette=theme::palette();
  const bool portrait=layout().portrait();
  const int touch=uiMetrics_.touchTarget(),gap=uiMetrics_.dp(4);
  const int top=std::max(uiMetrics_.dp(6),layout().safeTop());
  const int edge=std::max(uiMetrics_.dp(8),layout().edgeSide(top,touch));
  const int available=screen_.width-2*edge,right=screen_.width-edge;
  const int bottom=screen_.height-layout().safeBottom();
  const auto *titleFont=font(uiMetrics_.fontSize(UiFont::SettingsTitle));
  const char *titleText="函数图形";
  lv_point_t titleSize{};
  lv_text_get_size(&titleSize,titleText,titleFont,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
  const int titleWidth=titleSize.x;
  const int headerWidth=2*touch+titleWidth+2*gap;
  const int railWidth=portrait?available:std::min(available*45/100,std::max(uiMetrics_.dp(206),headerWidth));
  const bool stacked=railWidth<headerWidth;
  const int titleX=stacked?edge:edge+touch+gap;
  const int titleY=top+(stacked?touch+gap:0);
  const int captionWidth=std::max(1,std::min(titleWidth,railWidth-(titleX-edge)-touch-gap));
  const int headerEnd=titleY+touch+uiMetrics_.dp(7);

  viewerClose_=icon(imageViewer_,"back",edge,top,touch,touch,
    [this]{events_.push("image_view_close");},palette.surface);
  auto title=label(imageViewer_,titleText,titleX,titleY+(touch-int(titleFont->line_height))/2,
    captionWidth,UiFont::SettingsTitle);
  lv_label_set_long_mode(title,LV_LABEL_LONG_MODE_DOTS);
  viewerPlotReset_=icon(imageViewer_,"retry",titleX+captionWidth+gap,titleY,touch,touch,[this]{
    viewerZoom_=1;viewerPanX_=viewerPanY_=0;
    updateImageViewer();
  },palette.surface);

  // Measure and rasterize each equation once, even when it spans rows. The
  // rail scrolls existing objects and never reflows equations during redraw.
  struct Caption {
    std::shared_ptr<ImageFrame> frame;
    int nameHeight;
    int height;
  };
  const int formulaX=uiMetrics_.dp(21),inset=uiMetrics_.dp(6);
  const int formulaWidth=std::max(1,railWidth-formulaX-inset);
  const int formulaSize=uiMetrics_.sp(14);
  const auto nameFont=font(uiMetrics_.fontSize(UiFont::FormHint));
  std::vector<Caption> captions;
  int contentHeight=0;
  for(const auto &curve:viewerPlot_->curves) {
    Block formula;
    for(const auto &part:curve.formula)formula.runs.push_back({part,"",Math});
    const auto measured=rich_.layout(formula,formulaWidth,formulaSize);
    auto pixels=rich_.paint(formula,formulaWidth,0,measured.height,formulaSize);
    auto frame=std::make_shared<ImageFrame>();
    frame->width=pixels.width;frame->height=pixels.height;
    frame->pixels=std::move(pixels.pixels);
    const int nameHeight=curve.name.empty()?0:nameFont->line_height;
    const int height=std::max(touch,frame->height+nameHeight+2*gap);
    captions.push_back({std::move(frame),nameHeight,height});
    contentHeight+=height+gap;
  }
  const int railHeight=portrait?std::min(contentHeight-gap,(bottom-headerEnd)/3):bottom-headerEnd;
  const int railY=portrait?bottom-railHeight:headerEnd;
  const int chartX=portrait?edge:edge+railWidth+uiMetrics_.dp(10);
  const int chartY=portrait?headerEnd:top;
  const int chartBottom=portrait?railY-uiMetrics_.dp(8):bottom;
  const int chartWidth=std::max(1,right-chartX),chartHeight=std::max(1,chartBottom-chartY);

  viewerCanvas_=box(imageViewer_,chartX,chartY,chartWidth,chartHeight,palette.background);
  lv_obj_set_style_bg_opa(viewerCanvas_,LV_OPA_TRANSP,0);
  lv_obj_set_scrollable(viewerCanvas_,false);lv_obj_set_clickable(viewerCanvas_,false);
  auto canvas=new PlotCanvas(this,chartWidth,chartHeight,plotFontPath_);
  lv_obj_add_event_cb(viewerCanvas_,[](lv_event_t *event){
    auto cache=static_cast<PlotCanvas *>(lv_event_get_user_data(event));
    cache->app->paintPlotViewer(event);
  },LV_EVENT_DRAW_MAIN,canvas);
  lv_obj_add_event_cb(viewerCanvas_,[](lv_event_t *event){
    delete static_cast<PlotCanvas *>(lv_event_get_user_data(event));
  },LV_EVENT_DELETE,canvas);

  auto rail=box(imageViewer_,edge,railY,railWidth,std::max(1,railHeight),palette.sidebar);
  lv_obj_set_scroll_dir(rail,LV_DIR_VER);
  lv_obj_set_scrollable(rail,contentHeight-gap>railHeight);
  lv_obj_set_scroll_elastic(rail,false);lv_obj_set_scroll_chain_ver(rail,false);
  lv_obj_set_scrollbar_mode(rail,LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_style_width(rail,uiMetrics_.dp(3),LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_color(rail,lv_color_hex(palette.muted),LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(rail,LV_OPA_70,LV_PART_SCROLLBAR);

  viewerPlotVisible_={{true,true,true}};
  int rowY=0;
  for(size_t i=0;i<captions.size();++i) {
    const auto &caption=captions[i];
    const int dot=uiMetrics_.dp(9);
    const int contentTop=(caption.height-caption.frame->height-caption.nameHeight)/2;
    auto row=box(rail,0,rowY,railWidth-inset/2,caption.height,palette.surface);
    rowY+=caption.height+gap;
    lv_obj_set_scrollable(row,false);lv_obj_set_clickable(row,true);
    lv_obj_set_style_radius(row,uiMetrics_.dp(8),0);
    auto mark=box(row,uiMetrics_.dp(8),(caption.height-dot)/2,dot,dot,curveInk(i));
    lv_obj_set_clickable(mark,false);lv_obj_set_scrollable(mark,false);
    lv_obj_set_style_radius(mark,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_border_width(mark,uiMetrics_.dp(2),0);
    lv_obj_set_style_border_color(mark,lv_color_hex(curveInk(i)),0);
    auto equation=box(row,formulaX,contentTop,formulaWidth,caption.frame->height+caption.nameHeight,palette.surface);
    lv_obj_set_style_bg_opa(equation,LV_OPA_TRANSP,0);
    const bool overflow=caption.frame->width>formulaWidth;
    lv_obj_set_scroll_dir(equation,LV_DIR_HOR);
    lv_obj_set_scroll_elastic(equation,false);
    lv_obj_set_scrollable(equation,overflow);lv_obj_set_clickable(equation,overflow);
    if(overflow)lv_obj_add_flag(equation,LV_OBJ_FLAG_EVENT_BUBBLE);
    if(caption.nameHeight) {
      auto name=label(equation,viewerPlot_->curves[i].name,inset,0,std::max(1,formulaWidth-inset),
        UiFont::FormHint,palette.muted);
      lv_obj_set_clickable(name,false);
      lv_label_set_long_mode(name,LV_LABEL_LONG_MODE_DOTS);
    }
    auto formula=imageWidget(equation);
    lv_obj_set_pos(formula,0,caption.nameHeight);
    lv_obj_set_clickable(formula,false);
    texture(formula,caption.frame,true);
    auto owner=new std::pair<App *,size_t>(this,i);
    lv_obj_add_event_cb(row,[](lv_event_t *event){
      auto data=static_cast<std::pair<App *,size_t> *>(lv_event_get_user_data(event));
      if(lv_event_get_code(event)==LV_EVENT_DELETE) {
        if(lv_event_get_target_obj(event)==lv_event_get_current_target_obj(event))delete data;
        return;
      }
      if(lv_event_get_code(event)!=LV_EVENT_CLICKED)return;
      auto app=data->first;
      auto row=lv_event_get_current_target_obj(event);
      auto dot=lv_obj_get_child(row,0),formula=lv_obj_get_child(row,1);
      const auto i=data->second;
      const bool show=!app->viewerPlotVisible_[i];
      app->viewerPlotVisible_[i]=show;
      lv_obj_set_style_bg_opa(dot,show?LV_OPA_COVER:LV_OPA_TRANSP,0);
      lv_obj_set_style_opa(formula,show?LV_OPA_COVER:LV_OPA_50,0);
      app->updateImageViewer();
    },LV_EVENT_ALL,owner);
    viewerPlotRows_.push_back(row);
  }
}

PlotRange App::plotViewerRange() const {
  const auto source=viewerPlot_->range;
  const int w=std::max(1,int(lv_obj_get_width(viewerCanvas_))-1);
  const int h=std::max(1,int(lv_obj_get_height(viewerCanvas_))-1);
  // Equal units on both axes. Expand the shorter axis to fit the supplied
  // range, then transform the mathematical viewport around the touch anchor.
  const double units=std::max((source.x1-source.x0)/w,(source.y1-source.y0)/h);
  const double x=(source.x0+source.x1-units*w)/2-viewerPanX_*units/viewerZoom_;
  const double y=(source.y0+source.y1+units*h)/2+viewerPanY_*units/viewerZoom_;
  return {x,x+w*units/viewerZoom_,y-h*units/viewerZoom_,y};
}

void App::paintPlotViewer(lv_event_t *event) {
  auto &cache=*static_cast<PlotCanvas *>(lv_event_get_user_data(event));
  lv_area_t area;lv_obj_get_coords(viewerCanvas_,&area);
  const int w=lv_area_get_width(&area)-1,h=lv_area_get_height(&area)-1;
  if(w<2||h<2||!cache.image.data)return;
  const auto range=plotViewerRange();
  const auto &previous=cache.range;
  if(!cache.drawn||range.x0!=previous.x0||range.x1!=previous.x1||range.y0!=previous.y0||
     range.y1!=previous.y1||cache.visible!=viewerPlotVisible_) {
    cache.range=range;cache.visible=viewerPlotVisible_;cache.drawn=true;
    auto cr=cache.context.get();
    const auto &palette=theme::palette();
    plotColor(cr,palette.background);cairo_paint(cr);
    const auto px=[&](double x){return (x-range.x0)/(range.x1-range.x0)*w;};
    const auto py=[&](double y){return (range.y1-y)/(range.y1-range.y0)*h;};
    const auto line=[&](double x,double y,double right,double bottom) {
      cairo_move_to(cr,x,y);cairo_line_to(cr,right,bottom);
    };
    cairo_set_line_width(cr,1);
    cairo_set_line_cap(cr,CAIRO_LINE_CAP_BUTT);
    for(bool horizontal:{true,false}) {
      const auto low=horizontal?range.x0:range.y0,high=horizontal?range.x1:range.y1;
      const int divisions=std::max(2,std::min(10,(horizontal?w:h)/std::max(1,uiMetrics_.dp(horizontal?73:44))));
      const double major=plotTickStep(high-low,divisions),minor=major/2;
      const auto first=std::ceil(low/minor);
      for(int i=0;i<28;++i) {
        const double index=first+i,tick=index*minor;
        if(tick>high)break;
        if(std::fabs(tick)<minor*1e-6)continue;
        const auto at=std::floor(horizontal?px(tick):py(tick))+.5;
        plotColor(cr,palette.border,std::fmod(std::fabs(index),2.)<.5?1.:.44);
        if(horizontal)line(at,0,at,h+1);else line(0,at,w+1,at);
        cairo_stroke(cr);
      }
    }
    plotColor(cr,palette.muted);
    if(range.x0<=0&&range.x1>=0) {
      const auto x=std::floor(px(0))+.5;
      line(x,0,x,h+1);
    }
    if(range.y0<=0&&range.y1>=0) {
      const auto y=std::floor(py(0))+.5;
      line(0,y,w+1,y);
    }
    cairo_stroke(cr);

    const int samples=std::max(128,std::min(1100,w));
    cairo_set_line_width(cr,std::max(1.5,uiMetrics_.dp(2)*.9));
    cairo_set_line_cap(cr,CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr,CAIRO_LINE_JOIN_ROUND);
    for(size_t i=0;i<viewerPlot_->curves.size();++i)if(viewerPlotVisible_[i]) {
      plotColor(cr,curveInk(i));
      double lastX=0,lastY=0;
      bool connected=false;
      visitPlotSegments(viewerPlot_->curves[i],range,samples,[&](double x,double y,double nextX,double nextY) {
        if(!connected||lastX!=x||lastY!=y)cairo_move_to(cr,px(x),py(y));
        cairo_line_to(cr,px(nextX),py(nextY));
        lastX=nextX;lastY=nextY;connected=true;
      },(range.y1-range.y0)/h*.25);
      cairo_stroke(cr);
    }

    // Tick labels have fixed edge positions. An axis entering or leaving the
    // viewport cannot move its numeric labels onto other labels or controls.
    const double size=uiMetrics_.sp(12),pad=uiMetrics_.dp(6);
    cairo_set_font_size(cr,size);
    const auto text=[&](double x,double y,const std::string &value) {
      plotColor(cr,palette.background,.84);
      cairo_text_extents_t extents;
      cairo_text_extents(cr,value.c_str(),&extents);
      cairo_rectangle(cr,x-1,y-size,extents.x_advance+2,size+2);
      cairo_fill(cr);
      plotColor(cr,palette.text);
      cairo_move_to(cr,x,y);cairo_show_text(cr,value.c_str());
    };
    text(pad,pad+size,"y");
    text(w-pad-size,h-pad,"x");
    for(bool horizontal:{true,false}) {
      const auto low=horizontal?range.x0:range.y0,high=horizontal?range.x1:range.y1;
      const int divisions=std::max(2,std::min(10,(horizontal?w:h)/std::max(1,uiMetrics_.dp(horizontal?73:44))));
      const double major=plotTickStep(high-low,divisions);
      const double first=std::ceil(low/major);
      double rightEdge=pad;
      for(int i=0;i<16;++i) {
        const double tick=(first+i)*major;
        if(tick>high)break;
        const auto value=tickLabel(tick,major);
        if(horizontal) {
          cairo_text_extents_t extents;
          cairo_text_extents(cr,value.c_str(),&extents);
          const auto x=std::round(px(tick)-extents.x_advance/2);
          if(x<rightEdge||x+extents.x_advance>w-pad-2*size)continue;
          text(x,h-pad,value);
          rightEdge=x+extents.x_advance+pad;
        } else {
          const auto y=std::round(py(tick)+size*.35);
          if(y>=pad+2*size&&y<=h-pad-size)text(pad,y,value);
        }
      }
    }
    cairo_surface_flush(cache.surface.get());
  }
  lv_draw_image_dsc_t descriptor;
  lv_draw_image_dsc_init(&descriptor);
  descriptor.src=&cache.image;
  lv_draw_image(lv_event_get_layer(event),&descriptor,&area);
}
}
