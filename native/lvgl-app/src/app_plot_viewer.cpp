#include "app.hpp"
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
  std::snprintf(label,sizeof(label),"%.5g",std::fabs(value)<step*1e-6?0.:value);
  return label;
}
}

void App::buildPlotViewer() {
  const auto &palette=theme::palette();
  const bool portrait=layout().portrait();
  const int touch=uiMetrics_.touchTarget(),gap=uiMetrics_.dp(4);
  const int top=std::max(uiMetrics_.dp(6),layout().safeTop());
  const int edge=std::max(uiMetrics_.dp(8),layout().edgeSide(top,touch));
  const bool stacked=screen_.width-2*edge<4*touch+uiMetrics_.dp(104);
  const int controlY=top+(stacked?touch+gap:0), headerEnd=controlY+touch+uiMetrics_.dp(7);
  const int right=screen_.width-edge;
  const int bottom=screen_.height-layout().safeBottom();
  const int railWidth=std::min(uiMetrics_.dp(206),(screen_.width-2*edge)/3);
  const auto *curveFont=font(uiMetrics_.fontSize(UiFont::FieldValue));
  const int curveHeight=std::max(touch,int(curveFont->line_height)+2*gap);
  const int rowHeight=curveHeight+gap;
  const int railHeight=portrait?int(viewerPlot_->curves.size())*rowHeight:bottom-headerEnd;
  const int railY=portrait?bottom-railHeight:headerEnd;
  const int chartX=portrait?edge:edge+railWidth+uiMetrics_.dp(10);
  const int chartBottom=portrait?railY-uiMetrics_.dp(8):bottom;

  viewerClose_=icon(imageViewer_,"back",edge,top,touch,touch,
    [this]{events_.push("image_view_close");},palette.surface);
  auto title=label(imageViewer_,"函数图像",edge+touch+uiMetrics_.dp(10),
    top+(touch-int(font(uiMetrics_.fontSize(UiFont::SettingsTitle))->line_height))/2,
    std::max(1,right-edge-touch-uiMetrics_.dp(14)-(stacked?0:3*(touch+gap))),UiFont::SettingsTitle);
  lv_label_set_long_mode(title,LV_LABEL_LONG_MODE_DOTS);

  viewerPlotOut_=icon(imageViewer_,"minus",right-3*touch-2*gap,controlY,touch,touch,
    [this]{zoomImageViewer(viewerZoom_/1.4);},palette.surface);
  viewerPlotIn_=icon(imageViewer_,"plus",right-2*touch-gap,controlY,touch,touch,
    [this]{zoomImageViewer(viewerZoom_*1.4);},palette.surface);
  viewerPlotReset_=icon(imageViewer_,"retry",right-touch,controlY,touch,touch,[this]{
    viewerZoom_=1;viewerPanX_=viewerPanY_=0;viewerLastTap_=0;
    updateImageViewer();
  },palette.surface);

  viewerCanvas_=box(imageViewer_,chartX,headerEnd,std::max(1,right-chartX),std::max(1,chartBottom-headerEnd),
    palette.background);
  lv_obj_set_scrollable(viewerCanvas_,false);lv_obj_set_clickable(viewerCanvas_,false);
  lv_obj_add_event_cb(viewerCanvas_,[](lv_event_t *event){
    static_cast<App *>(lv_event_get_user_data(event))->paintPlotViewer(event);
  },LV_EVENT_DRAW_MAIN,this);
  const int listWidth=portrait?right-edge:railWidth;
  auto rail=box(imageViewer_,edge,railY,listWidth,std::max(1,railHeight),palette.sidebar);
  lv_obj_set_scroll_dir(rail,LV_DIR_VER);
  lv_obj_set_scrollable(rail,int(viewerPlot_->curves.size())*rowHeight-gap>railHeight);
  viewerPlotVisible_={{true,true,true}};
  for(size_t i=0;i<viewerPlot_->curves.size();++i) {
    const auto &curve=viewerPlot_->curves[i];
    const int dot=uiMetrics_.dp(10), labelX=uiMetrics_.dp(25);
    auto row=box(rail,0,int(i)*rowHeight,listWidth,curveHeight,palette.surface);
    lv_obj_set_scrollable(row,false);lv_obj_set_clickable(row,true);
    lv_obj_set_style_radius(row,uiMetrics_.dp(8),0);
    auto mark=box(row,uiMetrics_.dp(9),(curveHeight-dot)/2,dot,dot,curveInk(i));
    lv_obj_set_clickable(mark,false);lv_obj_set_scrollable(mark,false);
    lv_obj_set_style_radius(mark,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_border_width(mark,uiMetrics_.dp(2),0);
    lv_obj_set_style_border_color(mark,lv_color_hex(curveInk(i)),0);
    const auto equal=curve.expression.find('=');
    const auto heading=curve.name.empty()&&equal!=std::string::npos?curve.expression:
      (curve.name.empty()?"y":curve.name)+" = "+curve.expression.substr(equal==std::string::npos?0:equal+1);
    auto formula=label(row,heading,labelX,(curveHeight-int(curveFont->line_height))/2,
      std::max(1,listWidth-labelX-uiMetrics_.dp(6)),UiFont::FieldValue);
    lv_label_set_long_mode(formula,LV_LABEL_LONG_MODE_DOTS);
    auto owner=new std::pair<App *,size_t>(this,i);
    lv_obj_add_event_cb(row,[](lv_event_t *event){
      auto data=static_cast<std::pair<App *,size_t> *>(lv_event_get_user_data(event));
      if(lv_event_get_code(event)==LV_EVENT_DELETE){delete data;return;}
      if(lv_event_get_code(event)!=LV_EVENT_CLICKED)return;
      auto app=data->first;
      auto row=lv_event_get_target_obj(event);
      auto dot=lv_obj_get_child(row,0),formula=lv_obj_get_child(row,1);
      const auto i=data->second;
      const bool show=!app->viewerPlotVisible_[i];
      app->viewerPlotVisible_[i]=show;
      lv_obj_set_style_bg_opa(dot,show?LV_OPA_COVER:LV_OPA_TRANSP,0);
      lv_obj_set_style_text_color(formula,lv_color_hex(show?theme::palette().text:theme::palette().muted),0);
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
  if(!viewerPlot_||!viewerCanvas_)return;
  lv_area_t area;lv_obj_get_coords(viewerCanvas_,&area);
  const int w=area.x2-area.x1,h=area.y2-area.y1;
  if(w<2||h<2)return;
  auto layer=lv_event_get_layer(event);
  const auto range=plotViewerRange();
  auto px=[&](double x){return area.x1+int(std::lround((x-range.x0)/(range.x1-range.x0)*w));};
  auto py=[&](double y){return area.y1+int(std::lround((range.y1-y)/(range.y1-range.y0)*h));};
  const auto &palette=theme::palette();
  auto line=[&](int x,int y,int dx,int dy,uint32_t color,int width,lv_opa_t opacity=LV_OPA_COVER){
    lv_draw_line_dsc_t d;lv_draw_line_dsc_init(&d);
    d.p1={x,y};d.p2={dx,dy};d.color=lv_color_hex(color);d.width=width;d.opa=opacity;
    lv_draw_line(layer,&d);
  };
  const auto axisFont=font(uiMetrics_.sp(13));
  auto text=[&](int x,int y,const std::string &value) {
    const int limit=uiMetrics_.dp(90),height=axisFont->line_height;
    if(y+height-1>area.y2||y<area.y1||x>=area.x2)return;
    lv_draw_label_dsc_t d;lv_draw_label_dsc_init(&d);
    d.font=axisFont;d.color=lv_color_hex(palette.text);d.text=value.c_str();d.text_local=true;
    const lv_area_t bounds{x,y,std::min(area.x2,x+limit),y+height-1};
    lv_draw_label(layer,&d,&bounds);
  };
  constexpr lv_opa_t MinorGrid=LV_OPA_40;
  const int axisX=std::max(area.x1,std::min(area.x2,px(0)));
  const int axisY=std::max(area.y1,std::min(area.y2,py(0)));
  const int pads=uiMetrics_.dp(6);
  for(bool horizontal:{true,false}) {
    const auto low=horizontal?range.x0:range.y0,high=horizontal?range.x1:range.y1;
    const int divisions=std::max(2,std::min(10,(horizontal?w:h)/std::max(1,uiMetrics_.dp(horizontal?73:44))));
    const auto major=plotTickStep(high-low,divisions), minor=major/2.;
    const auto first=std::ceil(low/minor);
    for(int i=0;i<28;++i) {
      const double index=first+i,tick=index*minor;
      if(tick>high)break;
      const bool majorLine=std::fmod(std::fabs(index),2.)<.5;
      const int pos=horizontal?px(tick):py(tick);
      if(horizontal)line(pos,area.y1,pos,area.y2,palette.border,1,majorLine?LV_OPA_COVER:MinorGrid);
      else line(area.x1,pos,area.x2,pos,palette.border,1,majorLine?LV_OPA_COVER:MinorGrid);
      if(majorLine&&std::fabs(tick)>minor*1e-6) {
        if(horizontal&&pos<area.x2-uiMetrics_.dp(30))
          text(pos+pads,std::min(area.y2-axisFont->line_height,axisY+pads),tickLabel(tick,major));
        if(!horizontal&&pos>=area.y1+pads&&std::abs(pos-axisY)>axisFont->line_height)
          text(std::max(area.x1+pads,std::min(area.x2-uiMetrics_.dp(52),axisX+pads)),
               pos-axisFont->line_height,tickLabel(tick,major));
      }
    }
  }
  if(range.x0<=0&&range.x1>=0)line(axisX,area.y1,axisX,area.y2,palette.muted,1);
  if(range.y0<=0&&range.y1>=0)line(area.x1,axisY,area.x2,axisY,palette.muted,1);
  text(area.x2-uiMetrics_.dp(15),std::max(area.y1,axisY-axisFont->line_height),"x");
  text(std::min(area.x2-uiMetrics_.dp(16),axisX+pads),area.y1+uiMetrics_.dp(2),"y");
  if(range.x0<=0&&range.x1>=0&&range.y0<=0&&range.y1>=0)
    text(axisX+pads,std::min(area.y2-axisFont->line_height,axisY+pads),"0");
  const int samples=std::max(132,std::min(400,w/2));
  const int stroke=std::max(2,uiMetrics_.dp(2));
  for(size_t i=0;i<viewerPlot_->curves.size();++i) if(viewerPlotVisible_[i])
    visitPlotSegments(viewerPlot_->curves[i],range,samples,[&](double x,double y,double dx,double dy) {
      line(px(x),py(y),px(dx),py(dy),curveInk(i),stroke);
    });
}
}
