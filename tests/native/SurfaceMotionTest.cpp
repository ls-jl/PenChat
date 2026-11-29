#include "surface_motion.hpp"
#include <cassert>
#include <iostream>
using namespace penchat;
static uint32_t now=1000;
int main(){
  lv_init();lv_tick_set_cb([](){return now;});
  auto display=lv_display_create(240,160);
  std::vector<uint8_t> pixels(240*160*4);
  lv_display_set_color_format(display,LV_COLOR_FORMAT_ARGB8888);
  lv_display_set_buffers(display,pixels.data(),nullptr,pixels.size(),LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display,[](lv_display_t *d,const lv_area_t *,uint8_t *){lv_display_flush_ready(d);});
  auto screen=lv_screen_active();lv_obj_set_scrollable(screen,false);
  const auto count=lv_obj_get_child_count(screen);
  for(int i=0;i<8;++i){
    auto object=lv_obj_create(screen);lv_obj_remove_style_all(object);
    lv_obj_set_size(object,240,160);lv_obj_set_style_bg_opa(object,255,0);
    lv_obj_set_style_bg_color(object,lv_color_hex(0x303030),0);
    lv_obj_set_style_transform_pivot_x(object,0,0);lv_obj_set_style_transform_pivot_y(object,0,0);
    lv_obj_set_style_transform_scale_x(object,i%2?128:256,0);
    lv_obj_set_style_transform_scale_y(object,i%2?128:256,0);
    slideSurfaceIn(object,i<4?-240:0,i<4?0:160);now+=70;lv_timer_handler();lv_refr_now(display);
    const auto before=pixels;
    const auto opacity=lv_obj_get_style_opa(object,LV_PART_MAIN);
    assert(opacity==255);
    const int shift=i<4?lv_obj_get_style_translate_x(object,LV_PART_MAIN):lv_obj_get_style_translate_y(object,LV_PART_MAIN);
    assert(i<4?(shift<0&&shift>-240):(shift>0&&shift<160));
    SurfaceSnapshot snapshot(object);lv_obj_delete(object);
    // A page rebuild can happen before the detached raster is shown.
    motion::finishAll();snapshot.show(i<4?-240:0,i<4?0:160);
    lv_refr_now(display);
    // LVGL's raster opacity path rounds one channel step differently from
    // direct rectangle blending; geometry and all other pixels must agree.
    for(size_t byte=0;byte<pixels.size();++byte) {
      assert(std::abs(int(pixels[byte])-int(before[byte]))<=1);
    }
    assert(motion::retiring());
    assert(lv_obj_get_child_count(screen)==count+1);
    auto picture=lv_obj_get_child(lv_obj_get_child(screen,-1),0);
    assert(lv_obj_get_style_opa(picture,LV_PART_MAIN)==opacity);
    now+=200;lv_timer_handler();motion::finishAll();
    assert(!motion::retiring());assert(lv_obj_get_child_count(screen)==count);
  }
  // A keyboard rebuild must resume its current entry position, not reveal it
  // at rest or replay the full off-screen distance.
  auto old=lv_obj_create(screen);slideSurfaceIn(old,0,160);
  now+=70;lv_timer_handler();
  const int remaining=lv_obj_get_style_translate_y(old,LV_PART_MAIN);
  assert(surfaceEntering(old)&&remaining>0&&remaining<160);
  auto replacement=lv_obj_create(screen);lv_obj_delete(old);
  slideSurfaceIn(replacement,0,remaining,std::max(1,180*remaining/160));
  assert(lv_obj_get_style_translate_y(replacement,LV_PART_MAIN)==remaining);
  now+=20;lv_timer_handler();
  assert(lv_obj_get_style_translate_y(replacement,LV_PART_MAIN)<=remaining);
  now+=180;lv_timer_handler();
  assert(!surfaceEntering(replacement));
  assert(lv_obj_get_style_translate_y(replacement,LV_PART_MAIN)==0);
  lv_obj_delete(replacement);
  // Popups share the visible shade when replaced, even during entrance.
  auto popup=lv_obj_create(screen);
  lv_obj_set_style_bg_opa(popup,0,0);
  auto panel=lv_obj_create(popup);
  motion::present(panel,1,UiMetrics(),128);
  assert(lv_obj_get_style_bg_opa(popup,LV_PART_MAIN)==0);
  now+=45;lv_timer_handler();
  const int shade=lv_obj_get_style_bg_opa(popup,LV_PART_MAIN);
  assert(shade>0&&shade<128);
  motion::dismiss(popup,panel);
  assert(lv_obj_get_style_bg_opa(popup,LV_PART_MAIN)==shade);
  auto next=lv_obj_create(screen);
  lv_obj_set_style_bg_opa(next,0,0);
  motion::present(lv_obj_create(next),1,UiMetrics(),153);
  assert(lv_obj_get_child_count(screen)==count+1);
  assert(lv_obj_get_style_bg_opa(next,LV_PART_MAIN)==shade);
  now+=200;lv_timer_handler();
  assert(lv_obj_get_style_bg_opa(next,LV_PART_MAIN)==153);
  lv_obj_delete(next);

  auto drawer=lv_obj_create(screen);
  lv_obj_remove_style_all(drawer);
  lv_obj_set_size(drawer,160,160);
  lv_obj_set_style_bg_opa(drawer,0,0);
  motion::backdrop(drawer,120,180);
  now+=45;lv_timer_handler();
  const int drawerShade=lv_obj_get_style_bg_opa(drawer,LV_PART_MAIN);
  assert(drawerShade>0&&drawerShade<120);
  SurfaceSnapshot exit(drawer);lv_obj_delete(drawer);
  const auto neutralShade=lv_color_hex(0x20242d);
  exit.show(-160,0,drawerShade,160,{},lv_anim_path_ease_in_out,300,neutralShade);
  auto exitLayer=lv_obj_get_child(screen,-1);
  assert(lv_obj_get_style_bg_opa(exitLayer,LV_PART_MAIN)==drawerShade);
  assert(lv_color_eq(lv_obj_get_style_bg_color(exitLayer,LV_PART_MAIN),neutralShade));
  now+=170;lv_timer_handler();
  const int leavingShade=lv_obj_get_style_bg_opa(exitLayer,LV_PART_MAIN);
  const int remainingX=lv_obj_get_style_translate_x(lv_obj_get_child(exitLayer,0),LV_PART_MAIN);
  assert(remainingX==-160&&leavingShade<drawerShade&&leavingShade>0);
  now+=140;lv_timer_handler();motion::finishAll();
  assert(!motion::retiring()&&lv_obj_get_child_count(screen)==count);
  lv_display_delete(display);lv_deinit();
  std::cout<<"SURFACE_MOTION_REVERSE_SNAPSHOT_REBUILD_AND_CLEANUP_OK\n";
}
