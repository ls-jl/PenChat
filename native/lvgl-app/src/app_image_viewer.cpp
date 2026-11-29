#include "app.hpp"
#include "src/misc/cache/instance/lv_image_cache.h"
#include <cmath>
namespace penchat {
namespace {
void viewerTexture(lv_obj_t *image,const std::shared_ptr<ImageFrame> &frame) {
  struct Owned {lv_image_dsc_t descriptor{};std::shared_ptr<ImageFrame> frame;};
  auto owned=new Owned;owned->frame=frame;
  auto &d=owned->descriptor;d.header.magic=LV_IMAGE_HEADER_MAGIC;d.header.cf=LV_COLOR_FORMAT_ARGB8888;
  d.header.w=frame->width;d.header.h=frame->height;d.header.stride=frame->width*4;
  d.data_size=frame->pixels.size();d.data=frame->pixels.data();
  lv_obj_add_event_cb(image,[](lv_event_t *e) {
    auto owned=static_cast<Owned *>(lv_event_get_user_data(e));
    lv_image_set_src(lv_event_get_target_obj(e),nullptr);
    lv_image_cache_drop(&owned->descriptor);delete owned;
  },LV_EVENT_DELETE,owned);
  lv_image_set_src(image,&d);
}
}
void App::requestImageViewer(const std::string &path,const Json &plot) {
  events_.push("image_view_request",{{"session",view_=="archive_chat"?archiveReaderId_:session_},{"path",path},{"plot",plot}});
}
void App::openImageViewer(const std::string &path,bool scanResult,const Json &plot) {
  readReset();
  readDown_=readSuppressed_=false;
  if ((!scanResult && path.empty()) || imageViewer_) return;
  if(!scanResult&&plot.is_object()&&plot.dump().size()<=maximumPlotSpecBytes) {
    try {
      const std::atomic<bool> cancelled{false};
      viewerPlot_.reset(new FunctionPlot(prepareFunctionPlot(plot,cancelled)));
    } catch(const std::exception &) {
      // The stored PNG remains available if plotted source data is incomplete.
    }
  }
  viewerScanResult_=scanResult;
  closeAttachments();resetPull();input_.cancel();touchDown_=false;
  lv_obj_stop_scroll_anim(body_);
  viewerScroll_=std::max(0,int(lv_obj_get_scroll_y(body_)));
  if(view_=="chat")chatFollowing_=false;
  viewerLastTap_=0;
  imageGesture_={};imageTouchPeak_=imagePinchUpdates_=0;viewerReturnAt_=0;
  viewerFailed_=false;viewerZoom_=1;viewerPanX_=viewerPanY_=0;viewerFrame_.reset();
  imageViewer_=box(lv_screen_active(),0,0,screen_.width,screen_.height,theme::palette().sidebar);
  lv_obj_set_scrollable(imageViewer_,false);lv_obj_set_clickable(imageViewer_,true);
  if(viewerPlot_) {
    buildPlotViewer();
    lv_obj_update_layout(imageViewer_);lv_obj_move_foreground(imageViewer_);
    syncScanner();
    return;
  }
  viewerCanvas_=box(imageViewer_,0,0,screen_.width,screen_.height,theme::palette().sidebar);
  lv_obj_set_scrollable(viewerCanvas_,false);lv_obj_set_clickable(viewerCanvas_,false);
  viewerImage_=lv_image_create(viewerCanvas_);
  lv_obj_set_clickable(viewerImage_,false);lv_image_set_pivot(viewerImage_,0,0);
  viewerStatus_=label(viewerCanvas_,path.empty()?"正在准备原图…":"正在加载原图…",uiMetrics_.dp(12),0,screen_.width-uiMetrics_.dp(24),uiMetrics_.fontSize(UiFont::SettingsTitle),theme::palette().muted);
  lv_obj_set_style_text_align(viewerStatus_,LV_TEXT_ALIGN_CENTER,0);lv_obj_center(viewerStatus_);
  viewerClose_=icon(imageViewer_,"close",screen_.width-uiMetrics_.touchTarget()-(layout().portrait()?layout().navigationX():uiMetrics_.dp(16)),layout().portrait()?layout().safeTop():uiMetrics_.dp(8),uiMetrics_.touchTarget(),uiMetrics_.touchTarget(),[this]{events_.push("image_view_close");},theme::palette().surface);
  if(!path.empty())images_.retry(path); // Explicit reopen retries failures, keeps successful frames.
  viewerKey_=path.empty()?std::string():images_.request(path,32768,32768);
  if(scanResult&&!images_.get(viewerKey_))if(auto preview=scanner_.preview(scanId_)) {
    // Open immediately with the existing bounded preview, clearly labelled
    // while the full original prepares. It never counts as a loaded original.
    viewerTexture(viewerImage_,preview);
    const int scale=std::max(1,std::min(65535,std::min(screen_.width*256/preview->width,screen_.height*256/preview->height)));
    lv_image_set_scale(viewerImage_,scale);
    lv_obj_set_pos(viewerImage_,(screen_.width-preview->width*scale/256)/2,
                   (screen_.height-preview->height*scale/256)/2);
    lv_label_set_text(viewerStatus_,"正在加载原图…");
    lv_obj_align(viewerStatus_,LV_ALIGN_BOTTOM_MID,0,-uiMetrics_.dp(12));
  }
  lv_obj_update_layout(imageViewer_);lv_obj_move_foreground(imageViewer_);
  syncScanner();
  refreshImageViewer();
}
void App::closeImageViewer(bool restore) {
  if(!imageViewer_)return;
  if(viewerScanResult_ && scanViewRequest_)scanner_.cancelReview(scanId_);
  scanViewRequest_=0;viewerScanResult_=false;
  auto root=imageViewer_;imageViewer_=nullptr;
  viewerCanvas_=viewerImage_=viewerStatus_=viewerClose_=nullptr;
  imageGesture_={};viewerReturnAt_=0;
  viewerLastTap_=0;viewerKey_.clear();
  // The image owns its descriptor/frame until its DELETE event, independently
  // of chat rebuilds and the chat thumbnail texture map.
  lv_obj_delete(root);viewerFrame_.reset();viewerPlot_.reset();
  viewerPlotRows_.clear();viewerPlotReset_=nullptr;
  input_.cancel();composerTapAllowed_=false;
  if(restore&&view_=="archive_chat"&&body_){lv_obj_update_layout(body_);lv_obj_scroll_to_y(body_,viewerScroll_,LV_ANIM_OFF);paintVisible();}
  if(restore && view_=="chat" && body_) {
    const bool previous=chatLayout_;chatLayout_=true;
    lv_obj_update_layout(body_);lv_obj_scroll_to_y(body_,viewerScroll_,LV_ANIM_OFF);
    chatScroll_=std::max(0,int(lv_obj_get_scroll_y(body_)));
    chatFollowing_=messageOffset_==0 && lv_obj_get_scroll_bottom(body_)<=10;
    chatLayout_=previous;updateChatControls(false);paintVisible();
    syncScanner();
  }
  if(restore && view_=="scan")syncScanner();
}
void App::refreshImageViewer() {
  if(!imageViewer_ || viewerFrame_ || viewerKey_.empty())return;
  auto frame=images_.get(viewerKey_);
  if(!frame) {
    if(images_.failed(viewerKey_)) {viewerFailed_=true;lv_label_set_text(viewerStatus_,"图片无法读取\n文件可能已移动、损坏或超出大小限制");}
    return;
  }
  viewerFrame_=frame;
  if(viewerScanResult_)scanViewLoadedAt_=ticks();
  viewerTexture(viewerImage_,frame);lv_obj_set_hidden(viewerStatus_,true);
  zoomImageViewer(1);
}
double App::imageViewerFit() const {
  if(!viewerFrame_)return 1;
  return std::max(1.,std::floor(std::min(double(lv_obj_get_width(viewerCanvas_))/viewerFrame_->width,
       double(lv_obj_get_height(viewerCanvas_))/viewerFrame_->height)*256))/256;
}
void App::updateImageViewer() {
  if(!imageViewer_)return;
  if(viewerPlot_) {
    const auto limitX=double(lv_obj_get_width(viewerCanvas_))*1000;
    const auto limitY=double(lv_obj_get_height(viewerCanvas_))*1000;
    viewerPanX_=std::max(-limitX,std::min(limitX,viewerPanX_));
    viewerPanY_=std::max(-limitY,std::min(limitY,viewerPanY_));
    lv_obj_invalidate(viewerCanvas_);
    return;
  }
  if(!viewerFrame_)return;
  const int scale=std::max(1,std::min(65535,int(std::lround(imageViewerFit()*viewerZoom_*256))));
  const double width=viewerFrame_->width*double(scale)/256,height=viewerFrame_->height*double(scale)/256;
  const int vw=lv_obj_get_width(viewerCanvas_),vh=lv_obj_get_height(viewerCanvas_);
  viewerPanX_=width<=vw?(vw-width)/2:std::max(vw-width,std::min(0.,viewerPanX_));
  viewerPanY_=height<=vh?(vh-height)/2:std::max(vh-height,std::min(0.,viewerPanY_));
  lv_image_set_scale(viewerImage_,scale);lv_obj_set_pos(viewerImage_,std::lround(viewerPanX_),std::lround(viewerPanY_));
}
void App::zoomImageViewer(double zoom,int x,int y) {
  if(!imageViewer_ || (!viewerFrame_&&!viewerPlot_))return;
  const int vw=lv_obj_get_width(viewerCanvas_),vh=lv_obj_get_height(viewerCanvas_);
  const double fit=viewerPlot_?1.:std::max(1.,std::floor(std::min(double(vw)/viewerFrame_->width,double(vh)/viewerFrame_->height)*256))/256;
  viewerReturnAt_=0;
  zoom=viewerPlot_?std::max(.125,std::min(64.,zoom)):std::max(1.,std::min(std::max(1.,std::min(16.,255./fit)),zoom));
  const double ratio=zoom/viewerZoom_;
  if (x < 0) x = vw / 2;
  if (y < 0) y = vh / 2;
  viewerPanX_=x-(x-viewerPanX_)*ratio;viewerPanY_=y-(y-viewerPanY_)*ratio;
  viewerZoom_=zoom;viewerLastTap_=0;
  updateImageViewer();
}
Json App::imageViewerDiagnostic() const {
  Json state={{"open",imageViewer_!=nullptr}};
  if(!imageViewer_)return state;
  state["scan_result"]=viewerScanResult_;
  state["loaded"]=bool(viewerFrame_)||bool(viewerPlot_);state["failed"]=viewerFailed_;
  if(viewerPlot_) {
    auto bounds=[](lv_obj_t *object) {
      lv_area_t area;lv_obj_get_coords(object,&area);
      return Json::array({area.x1,area.y1,area.x2,area.y2});
    };
    const auto range=plotViewerRange();
    state["plot"]={{"range",{range.x0,range.x1,range.y0,range.y1}},
      {"reset",bounds(viewerPlotReset_)},
      {"close",bounds(viewerClose_)},{"canvas",bounds(viewerCanvas_)},{"curves",Json::array()}};
    if(!viewerPlotRows_.empty())state["plot"]["equation_list"]=bounds(lv_obj_get_parent(viewerPlotRows_[0]));
    for(size_t i=0;i<viewerPlotRows_.size();++i)
      state["plot"]["curves"].push_back({{"visible",viewerPlotVisible_[i]},
        {"expression",viewerPlot_->curves[i].expression},{"latex",viewerPlot_->curves[i].formula},
        {"bounds",bounds(viewerPlotRows_[i])}});
  }
  state["preview_visible"]=!viewerFrame_&&viewerImage_&&lv_image_get_src(viewerImage_);
  state["zoom"]=viewerZoom_;state["pan"]={viewerPanX_,viewerPanY_};
  state["frame"]=viewerFrame_?Json::array({viewerFrame_->width,viewerFrame_->height}):Json::array({0,0});
  state["viewport"]={0,0,screen_.width,screen_.height};
  state["returning"]=viewerReturnAt_!=0;
  state["touch_peak"]=imageTouchPeak_;state["pinch_updates"]=imagePinchUpdates_;
  return state;
}
} // namespace penchat
