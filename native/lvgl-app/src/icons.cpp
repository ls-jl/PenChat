#include "icons.hpp"
#include <algorithm>
#include <cmath>
#include <vector>
#include <memory>
namespace penchat {
namespace {
struct GearMask;
struct Icon {
  std::string name;
  uint32_t ink;
  float scale = 1.f;
  UiMetrics metrics = UiMetrics();
  std::shared_ptr<GearMask> gear;
  float gearScale=0;
  float gaugePosition=.5f;
  int disclosure=0;
  int stemTop = 0;
  int cornerY = 0,cornerX = 0;
  int diameterX=24,diameterY=24,side=0;
  bool customStem = false;
  std::vector<uint8_t> gripAlpha;
  lv_image_dsc_t gripImage{};
  int maskWidth=0,maskHeight=0,maskSide=0;
};
// Rasterize the native geometry once, then mirror pixel coverage. Snapping
// separate line endpoints and a circle to even-sized button centers gives
// different half-pixel phases, making a mathematically regular gear look tilted.
struct GearMask {
  std::vector<uint8_t> alpha;
  lv_image_dsc_t image{};
  GearMask(int size, double scale, double stroke = 2.) : alpha(size * size) {
    struct Point { double x, y; } points[36];
    const double angles[] = {-30, -19, -10, 10, 19, 30};
    const double radii[] = {8, 8, 11, 11, 8, 8};
    for (int i = 0; i < 36; ++i) {
      const double a = (-90 + i / 6 * 60 + angles[i % 6]) * .0174532925199433;
      points[i] = {std::cos(a) * radii[i % 6] * scale,
                   std::sin(a) * radii[i % 6] * scale};
    }
    const double inner = 3.5 * scale;
    const double center = size * .5;
    constexpr int samples = 8;
    for (int y = 0; y < size / 2; ++y) {
      for (int x = 0; x < size / 2; ++x) {
        int covered = 0;
        for (int sy = 0; sy < samples; ++sy) {
          for (int sx = 0; sx < samples; ++sx) {
            const double px = x + (sx + .5) / samples - center;
            const double py = y + (sy + .5) / samples - center;
            const double r2 = px * px + py * py;
            bool hit = r2 >= (inner - stroke/2) * (inner - stroke/2) &&
                       r2 <= (inner + stroke/2) * (inner + stroke/2);
            for (int i = 0; !hit && i < 36; ++i) {
              const auto a = points[i], b = points[(i + 1) % 36];
              const double dx = b.x - a.x, dy = b.y - a.y;
              const double length2 = dx * dx + dy * dy;
              if (length2 < 1e-10) continue;
              const double t = std::max(0., std::min(1.,
                  ((px - a.x) * dx + (py - a.y) * dy) / length2));
              const double ex = px - a.x - t * dx, ey = py - a.y - t * dy;
              hit = ex * ex + ey * ey <= stroke*stroke/4.; // 2px stroke at both icon sizes
            }
            covered += hit;
          }
        }
        const auto value = uint8_t((covered * 255 + samples * samples / 2) /
                                   (samples * samples));
        for (int my : {y, size - 1 - y})
          for (int mx : {x, size - 1 - x}) alpha[my * size + mx] = value;
      }
    }
    image.header.magic = LV_IMAGE_HEADER_MAGIC;
    image.header.cf = LV_COLOR_FORMAT_A8;
    image.header.w = image.header.h = size;
    image.header.stride = size;
    image.data_size = alpha.size();
    image.data = alpha.data();
  }
};
void paint(lv_event_t *event) {
  auto icon = static_cast<Icon *>(lv_event_get_user_data(event));
  auto object = static_cast<lv_obj_t *>(lv_event_get_target(event));
  auto layer = lv_event_get_layer(event);
  lv_area_t bounds;
  lv_obj_get_coords(object, &bounds);
  const float cx = icon->customStem?bounds.x1+icon->cornerX:(bounds.x1+bounds.x2)*.5f;
  const float cy = icon->customStem?bounds.y1+icon->cornerY:(bounds.y1+bounds.y2)*.5f;
  const float scale =
      (std::min(lv_obj_get_width(object), lv_obj_get_height(object)) <= icon->metrics.dp(30) ? 0.75f : 1.f) *
      (icon->name=="globe-large"?1.5f:1.f) * icon->scale * icon->metrics.factor();
  const auto ink = lv_color_hex(icon->ink);
  lv_draw_line_dsc_t visual;
  lv_draw_line_dsc_init(&visual);
  lv_obj_init_draw_line_dsc(object, LV_PART_MAIN, &visual);
  const auto opacity = visual.opa;
  auto line = [&](float x, float y, float u, float v) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = ink;
    d.opa = opacity;
    d.width = icon->metrics.dp(2);
    d.round_start = d.round_end = 1;
    d.p1 = {int32_t(std::lround(cx + x * scale)), int32_t(std::lround(cy + y * scale))};
    d.p2 = {int32_t(std::lround(cx + u * scale)), int32_t(std::lround(cy + v * scale))};
    lv_draw_line(layer, &d);
  };
  auto rect = [&](float x, float y, float w, float h, int radius, bool fill = false) {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = radius==LV_RADIUS_CIRCLE?radius:icon->metrics.dp(radius);
    d.bg_color = d.border_color = ink;
    d.bg_opa = fill ? opacity : lv_opa_t(LV_OPA_TRANSP);
    d.border_opa = fill ? lv_opa_t(LV_OPA_TRANSP) : opacity;
    d.border_width = icon->metrics.dp(2);
    lv_area_t a{int32_t(std::lround(cx + x * scale)),
                int32_t(std::lround(cy + y * scale)),
                int32_t(std::lround(cx + (x + w) * scale)),
                int32_t(std::lround(cy + (y + h) * scale))};
    lv_draw_rect(layer, &d, &a);
  };
  auto circle = [&](float x, float y, float r) {
    rect(x - r, y - r, 2 * r, 2 * r, LV_RADIUS_CIRCLE);
  };
  auto arc = [&](int start, int end, int radius, int x = 0, int y = 0) {
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.base.obj = object;
    d.color = ink;
    d.opa = opacity;
    d.width = icon->metrics.dp(2);
    d.rounded = 1;
    d.center = {int32_t(std::lround(cx + x * scale)), int32_t(std::lround(cy + y * scale))};
    d.radius = std::lround(radius * scale);
    d.start_angle = start;
    d.end_angle = end;
    lv_draw_arc(layer, &d);
  };
  const auto &k = icon->name;
  if (k == "microphone") {
    rect(-4,-10,8,13,4);
    arc(0,180,8,0,0);
    line(0,8,0,11);line(-4,11,4,11);
  } else if (k == "wallet") {
    rect(-10,-7,20,16,3);line(-7,-7,-7,-10);line(-7,-10,7,-10);
    rect(2,-2,9,6,2);rect(5,0,2,2,LV_RADIUS_CIRCLE,true);
  } else if (k == "context-summary") {
    // Open document corners, paired endpoints and two text strokes.
    rect(-10,-10,4,4,LV_RADIUS_CIRCLE,true);
    line(-8,-6,-8,5);arc(90,180,4,-4,5);line(-4,9,1,9);
    line(-1,-9,4,-9);arc(270,360,4,4,-5);line(8,-5,8,6);
    rect(6,6,4,4,LV_RADIUS_CIRCLE,true);
    line(-3,-3,4,-3);line(-3,2,2,2);
  } else if(k=="check") {
    line(-8,0,-2,6);line(-2,6,9,-7);
  } else if(k=="keyboard") {
    rect(-11,-8,22,16,3);
    for(int y:{-4,0})for(int x:{-7,-2,3,7})rect(x,y,1.5,1.5,.5,true);
    line(-5,5,5,5);
  } else if(k=="keyboard-done") {
    // Compact native chevron: its two equal diagonals meet at 90 degrees.
    line(-8,-4,0,4);line(0,4,8,-4);
  } else if(k=="info") {
    circle(0,0,10);line(0,-1,0,6);rect(-1,-7,2,2,LV_RADIUS_CIRCLE,true);
  } else if(k=="copy") {
    rect(-4,-5,13,15,2);line(-8,5,-8,-9);line(-8,-9,4,-9);
  } else if(k=="retry") {
    // Continue the arc tangent into the arrow tip, within the same optical box.
    arc(35,315,9);line(6,-6,8,-4);
    line(8,-4,8,-9);line(8,-4,3,-4);
  } else if(k=="branch") {
    line(-6,-5,-6,5);line(-6,2,0,2);arc(0,90,6,0,-4);line(6,-4,6,-5);
    circle(-6,-8,2.5);circle(-6,8,2.5);circle(6,-8,2.5);
  } else if(k=="globe"||k=="globe-large") {
    // Join the existing grid into the outer stroke centre, rather than merely
    // touching its inner edge. Round caps stay inside the circular outline.
    const float join=10.f-1.f/scale;
    const float parallel=std::sqrt(join*join-25.f);
    line(-join,0,join,0);
    line(-parallel,-5,parallel,-5);line(-parallel,5,parallel,5);
    // Keep the same capsule-shaped meridians, reaching both original poles.
    rect(-4,-10,8,20,LV_RADIUS_CIRCLE);
    circle(0,0,10);
  } else if(k=="clipboard") {
    rect(-8,-8,16,18,2);rect(-4,-11,8,5,2);line(-4,0,4,0);line(-4,5,2,5);
  } else if(k=="selection-start"||k=="selection-end") {
    const int side=icon->side?icon->side:(k=="selection-start"?-1:1);
    const float dx=icon->diameterX,dy=icon->diameterY;
    const float stem=icon->customStem?(bounds.y1+icon->stemTop-cy)/scale:-10.f;
    line(0,stem,0,0);
    const int width=icon->diameterX+1,height=icon->diameterY+1;
    if(icon->maskWidth!=width||icon->maskHeight!=height||icon->maskSide!=side) {
      // Rasterize the whole silhouette together: antialiased triangle fans leave
      // seams after the compact editor's unequal axis transform.
      icon->gripAlpha.resize(width*height);
      constexpr int samples=4;
      for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
        int covered=0;
        for(int sy=0;sy<samples;++sy)for(int sx=0;sx<samples;++sx) {
          const double u=(x+(sx+.5)/samples)/width,v=(y+(sy+.5)/samples)/height;
          const bool corner=(side<0?u>=.5:u<=.5)&&(side<0?v>=.5:v<=.5);
          covered+=corner||(2*u-1)*(2*u-1)+(2*v-1)*(2*v-1)<=1.;
        }
        icon->gripAlpha[y*width+x]=uint8_t((covered*255+samples*samples/2)/(samples*samples));
      }
      auto &image=icon->gripImage;image={};image.header.magic=LV_IMAGE_HEADER_MAGIC;
      image.header.cf=LV_COLOR_FORMAT_A8;image.header.w=width;image.header.h=height;
      image.header.stride=width;image.data_size=icon->gripAlpha.size();image.data=icon->gripAlpha.data();
      icon->maskWidth=width;icon->maskHeight=height;icon->maskSide=side;
    }
    lv_draw_image_dsc_t disk;lv_draw_image_dsc_init(&disk);
    disk.src=&icon->gripImage;disk.recolor=ink;disk.recolor_opa=LV_OPA_COVER;disk.opa=opacity;
    const lv_area_t area{int32_t(std::lround(cx+(side<0?-dx:0))),int32_t(std::lround(side<0?cy-dy:cy)),
      int32_t(std::lround(cx+(side>0?dx:0))),int32_t(std::lround(side<0?cy:cy+dy))};
    lv_draw_image(layer,&disk,&area);
  } else if(k=="selection-handle") {line(0,-10,0,0);circle(0,4,4);}
  else if(k=="eye"||k=="eye-off") {rect(-10,-6,20,12,LV_RADIUS_CIRCLE);circle(0,0,3);if(k=="eye-off")line(-10,10,10,-10);}
  else if (k == "menu") {
    line(-9, -4, 9, -4);
    line(-9, 4, 3, 4);
  } else if (k == "close") {
    line(-6, -6, 6, 6);
    line(-6, 6, 6, -6);
  } else if (k == "minus") {
    line(-8, 0, 8, 0);
  } else if (k == "editor-expand" || k == "editor-collapse") {
    if(k=="editor-expand") {
      line(-3,-9,-9,-9);line(-9,-9,-9,-3);line(3,9,9,9);line(9,9,9,3);
      line(-8,-8,-2,-2);line(8,8,2,2);
    } else {
      line(-9,-3,-3,-3);line(-3,-3,-3,-9);line(9,3,3,3);line(3,3,3,9);
      line(-9,-9,-3,-3);line(9,9,3,3);
    }
  } else if (k == "more-horizontal") {
    circle(-7,0,1);circle(0,0,1);circle(7,0,1);
  } else if (k == "chevron-up") {
    line(-5,2,0,-3);line(0,-3,5,2);
  } else if (k == "plus") {
    line(-8, 0, 8, 0);
    line(0, -8, 0, 8);
  } else if (k == "back" || k == "left" || k == "right") {
    const int s = k == "right" ? 1 : -1;
    line(-s * 8, 0, s * 8, 0);
    line(s * 2, -6, s * 8, 0);
    line(s * 8, 0, s * 2, 6);
  } else if (k == "up" || k == "down") {
    const int s = k == "up" ? -1 : 1;
    line(0, -s * 8, 0, s * 8);
    line(-6, s * 2, 0, s * 8);
    line(0, s * 8, 6, s * 2);
  } else if(k=="candidate-up"||k=="candidate-down") {
    const int direction=k=="candidate-up"?-1:1;
    line(-7,-direction*3,0,direction*4);
    line(0,direction*4,7,-direction*3);
  } else if (k == "chevron-right" || k == "chevron-left") {
    const int direction=k=="chevron-right"?1:-1;
    const float angle=icon->disclosure*.001f*1.5707963267948966f;
    auto turn=[&](float x,float y,float u,float v){
      line(x*std::cos(angle)-y*std::sin(angle),x*std::sin(angle)+y*std::cos(angle),
           u*std::cos(angle)-v*std::sin(angle),u*std::sin(angle)+v*std::cos(angle));
    };
    turn(-2*direction, -5, 3*direction, 0);
    turn(3*direction, 0, -2*direction, 5);
  } else if (k == "chevron-down") {
    line(-5, -2, 0, 3);
    line(0, 3, 5, -2);
  } else if (k == "stop")
    rect(-6, -6, 12, 12, 3, true);
  else if (k == "gauge") {
    arc(140, 400, 11);
    const lv_point_t center{int32_t(std::lround(cx)), int32_t(std::lround(cy))};
    const int radius = std::max(1, int(std::lround(2 * scale)));
    lv_draw_rect_dsc_t hub; lv_draw_rect_dsc_init(&hub);
    hub.base.obj = object;
    hub.radius = LV_RADIUS_CIRCLE; hub.bg_opa = LV_OPA_TRANSP;
    hub.border_color = ink; hub.border_opa = opacity; hub.border_width = icon->metrics.dp(2);
    const lv_area_t area{center.x-radius, center.y-radius, center.x+radius, center.y+radius};
    lv_draw_rect(layer, &hub, &area);
    const float angle=(140.f+260.f*icon->gaugePosition)*.0174532925199433f;
    // The frame, hub and every needle angle share the same center. Draw from
    // one snapped pixel origin, including fractional UI scale and odd bounds.
    lv_draw_line_dsc_t needle; lv_draw_line_dsc_init(&needle);
    needle.base.obj = object;
    needle.color = ink; needle.opa = opacity; needle.width = icon->metrics.dp(2);
    needle.round_start = needle.round_end = 1; needle.p1 = {center.x, center.y};
    needle.p2 = {center.x + int32_t(std::lround(std::cos(angle)*8*scale)),
                 center.y + int32_t(std::lround(std::sin(angle)*8*scale))};
    lv_draw_line(layer, &needle);
  } else if (k == "history") {
    arc(215, 535, 10);
    line(-9, -6, -9, 0);
    line(-9, 0, -3, 0);
    line(0, -5, 0, 0);
    line(0, 0, 4, 3);
  } else if (k == "settings") {
    static const GearMask regular(26, 1.), small(20, .75);
    if(!icon->metrics.identity() && (!icon->gear || icon->gearScale!=scale)) {
      icon->gear=std::make_shared<GearMask>(std::max(1,int(std::ceil(26*scale))),scale,icon->metrics.dp(2));
      icon->gearScale=scale;
    }
    const auto &mask = !icon->metrics.identity()?icon->gear->image:scale < 1 ? small.image : regular.image;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = &mask;
    d.recolor = ink;
    d.recolor_opa = LV_OPA_COVER;
    d.opa = opacity;
    const int x = bounds.x1 + (lv_obj_get_width(object) - mask.header.w) / 2;
    const int y = bounds.y1 + (lv_obj_get_height(object) - mask.header.h) / 2;
    lv_area_t area{x, y, x + int(mask.header.w) - 1, y + int(mask.header.h) - 1};
    lv_draw_image(layer, &d, &area);
  } else if (k == "autofill") {
    rect(-9, -7, 14, 16, 2);
    line(-6, -2, 0, -2); line(-6, 3, -1, 3);
    line(7, -10, 7, -2); line(3, -6, 11, -6);
    line(5, -8, 9, -4); line(5, -4, 9, -8);
  } else if (k == "orientation-lock" || k == "orientation-auto") {
    rect(-7,-1,14,11,2);
    const int offset=k=="orientation-auto"?3:0;
    arc(180,360,5,offset,-4);
    line(-5+offset,-4,-5+offset,-1);
    if(!offset)line(5,-4,5,-1);
    line(0,3,0,6);
  } else if (k == "rotate90") {
    rect(-5,-3,10,12,2);
    arc(185,345,11);
    line(11,-3,6,-3);line(11,-3,11,-8);
  } else if (k == "camera") {
    rect(-10, -6, 20, 15, 3);
    line(-5, -6, -3, -9);
    line(-3, -9, 3, -9);
    line(3, -9, 5, -6);
    circle(0, 1, 4);
  } else if (k == "album") {
    rect(-10, -9, 20, 18, 3);
    circle(4, -3, 2);
    line(-8, 6, -3, 0);
    line(-3, 0, 2, 5);
    line(2, 5, 5, 2);
    line(5, 2, 8, 5);
  } else if (k == "trash") {
    line(-9, -6, 9, -6);
    rect(-3, -10, 6, 4, 2);
    line(-6, -3, -5, 9);
    line(-5, 9, 5, 9);
    line(5, 9, 6, -3);
    line(-2, -2, -2, 5);
    line(2, -2, 2, 5);
  } else if (k == "pin") {
    line(-5, -8, 5, -8);
    line(-4, -8, -4, -1);
    line(4, -8, 4, -1);
    line(-4, -1, -7, 3);
    line(4, -1, 7, 3);
    line(-7, 3, 7, 3);
    line(0, 3, 0, 10);
  } else if (k == "newchat") {
    line(-8, -8, -1, -8);
    line(-8, -8, -8, 8);
    line(-8, 8, 8, 8);
    line(8, 8, 8, 1);
    line(-2, 3, -1, -1);
    line(-1, -1, 7, -9);
    line(7, -9, 10, -6);
    line(10, -6, 2, 2);
    line(2, 2, -2, 3);
    line(5, -7, 8, -4);
  } else if (k == "shift" || k == "shift-lock" || k == "shift-filled" || k == "shift-lock-filled") {
    if(k=="shift-filled"||k=="shift-lock-filled") {
      lv_draw_triangle_dsc_t fill;lv_draw_triangle_dsc_init(&fill);
      fill.color=ink;fill.opa=opacity;
      fill.p[0]={int32_t(std::lround(cx-9*scale)),int32_t(std::lround(cy))};
      fill.p[1]={int32_t(std::lround(cx)),int32_t(std::lround(cy-9*scale))};
      fill.p[2]={int32_t(std::lround(cx+9*scale)),int32_t(std::lround(cy))};
      lv_draw_triangle(layer,&fill);
      rect(-4,-1,8,7,0,true);
    }
    line(-9, 0, 0, -9);
    line(0, -9, 9, 0);
    line(9, 0, 4, 0);
    line(4, 0, 4, 6);
    line(4, 6, -4, 6);
    line(-4, 6, -4, 0);
    line(-4, 0, -9, 0);
    if (k == "shift-lock" || k == "shift-lock-filled")
      line(-4, 10, 4, 10);
  } else if (k == "delete") {
    line(-10, 0, -4, -7);
    line(-4, -7, 10, -7);
    line(10, -7, 10, 7);
    line(10, 7, -4, 7);
    line(-4, 7, -10, 0);
    line(0, -3, 6, 3);
    line(0, 3, 6, -3);
  } else if (k == "enter") {
    line(8, -7, 8, 2);
    line(8, 2, -8, 2);
    line(-3, -3, -8, 2);
    line(-8, 2, -3, 7);
  }
}
} // namespace
void attachIcon(lv_obj_t *object, const std::string &name, uint32_t ink, float scale, const UiMetrics &metrics) {
  auto data = new Icon{name, ink};data->scale=scale;data->metrics=metrics;
  lv_obj_add_event_cb(object, paint, LV_EVENT_DRAW_MAIN, data);
  if (name=="selection-start" || name=="selection-end")
    lv_obj_add_event_cb(object, [](lv_event_t *event) {
      const auto icon=static_cast<Icon *>(lv_event_get_user_data(event));
      auto size=static_cast<int32_t *>(lv_event_get_param(event));
      if(icon->customStem) {
        auto object=lv_event_get_target_obj(event);
        *size=std::max(*size,std::max({0,2-icon->stemTop,
          2-icon->cornerY+(icon->name=="selection-start"?icon->diameterY:0),
          icon->stemTop+2-lv_obj_get_height(object),icon->diameterX+2-icon->cornerX,
          icon->cornerX+icon->diameterX+2-lv_obj_get_width(object),
          icon->cornerY+icon->diameterY+2-lv_obj_get_height(object)}));
      }
    }, LV_EVENT_REFR_EXT_DRAW_SIZE, data);
  lv_obj_add_event_cb(
      object,
      [](lv_event_t *e) { delete static_cast<Icon *>(lv_event_get_user_data(e)); },
      LV_EVENT_DELETE, data);
}
void setIcon(lv_obj_t *object, const std::string &name, uint32_t ink, float scale, const UiMetrics &metrics) {
  for(uint32_t i=0;i<lv_obj_get_event_count(object);++i) {
    auto event=lv_obj_get_event_dsc(object,i);
    if(lv_event_dsc_get_cb(event)!=paint)continue;
    auto data=static_cast<Icon *>(lv_event_dsc_get_user_data(event));
    if(data->name!=name||data->ink!=ink||data->scale!=scale||data->metrics.factor()!=metrics.factor()) {
      data->name=name;data->ink=ink;data->scale=scale;data->metrics=metrics;lv_obj_invalidate(object);
    }
    return;
  }
  attachIcon(object,name,ink,scale,metrics);lv_obj_invalidate(object);
}
namespace {
Icon *iconData(lv_obj_t *object) {
  if(!object)return nullptr;
  for(uint32_t i=0;i<lv_obj_get_event_count(object);++i) {
    auto event=lv_obj_get_event_dsc(object,i);
    if(lv_event_dsc_get_cb(event)==paint)
      return static_cast<Icon *>(lv_event_dsc_get_user_data(event));
  }
  return nullptr;
}
}
void setGaugePosition(lv_obj_t *object,int index,int count) {
  auto data=iconData(object);if(!data||data->name!="gauge")return;
  const float position=count<=1?.5f:float(std::max(0,std::min(count-1,index)))/float(count-1);
  if(data->gaugePosition==position)return;
  data->gaugePosition=position;lv_obj_invalidate(object);
}
float gaugePosition(lv_obj_t *object) {
  auto data=iconData(object);return data?data->gaugePosition:.5f;
}
void setDisclosureProgress(lv_obj_t *object,int progress) {
  auto data=iconData(object);if(!data)return;
  const int value=std::max(0,std::min(1000,progress));
  if(data->disclosure==value&&data->name=="chevron-right")return;
  data->name="chevron-right";data->disclosure=value;lv_obj_invalidate(object);
}
int disclosureProgress(lv_obj_t *object) {
  auto data=iconData(object);if(!data)return 0;
  return data->name=="chevron-down"?1000:data->disclosure;
}
void setSelectionHandleTop(lv_obj_t *object, int top, int corner, int x, int diameterX, int diameterY) {
  for (uint32_t i=0;i<lv_obj_get_event_count(object);++i) {
    auto event=lv_obj_get_event_dsc(object,i);
    if (lv_event_dsc_get_cb(event)!=paint) continue;
    auto icon=static_cast<Icon *>(lv_event_dsc_get_user_data(event));
    if (icon->name!="selection-start" && icon->name!="selection-end") return;
    // Keep the reference silhouette at the edge. The screen clips the drawing;
    // the independent in-screen hit box remains available for dragging.
    const int side=icon->name=="selection-start"?-1:1;
    if(side<0)std::swap(top,corner);
    if(icon->customStem && icon->stemTop==top && icon->cornerY==corner && icon->cornerX==x && icon->diameterX==diameterX && icon->diameterY==diameterY && icon->side==side) return;
    lv_obj_invalidate(object);
    icon->stemTop=top;icon->cornerY=corner;icon->cornerX=x;icon->diameterX=diameterX;icon->diameterY=diameterY;icon->side=side;icon->customStem=true;
    lv_obj_refresh_ext_draw_size(object);
    lv_obj_invalidate(object);
    return;
  }
}
lv_area_t selectionHandleShape(lv_obj_t *object) {
  lv_area_t bounds;lv_obj_get_coords(object,&bounds);
  for(uint32_t i=0;i<lv_obj_get_event_count(object);++i) {
    auto event=lv_obj_get_event_dsc(object,i);
    if(lv_event_dsc_get_cb(event)!=paint)continue;
    const auto icon=static_cast<Icon *>(lv_event_dsc_get_user_data(event));
    const int side=icon->side?icon->side:(icon->name=="selection-start"?-1:1);
    const int x=icon->customStem?bounds.x1+icon->cornerX:(bounds.x1+bounds.x2)/2;
    const int y=icon->customStem?bounds.y1+icon->cornerY:(bounds.y1+bounds.y2)/2;
    return {x+(side<0?-icon->diameterX:0),y-(side<0?icon->diameterY:0),
      x+(side>0?icon->diameterX:0),y+(side>0?icon->diameterY:0)};
  }
  return bounds;
}
lv_point_t selectionHandleGrip(lv_obj_t *object) {
  const auto shape=selectionHandleShape(object);
  return {(shape.x1+shape.x2)/2,(shape.y1+shape.y2)/2};
}
bool selectionHandleInkContains(lv_obj_t *object,int x,int y) {
  const auto shape=selectionHandleShape(object);
  if(x<shape.x1||x>shape.x2||y<shape.y1||y>shape.y2)return false;
  const auto data=iconData(object);
  const int side=data?(data->side?data->side:(data->name=="selection-start"?-1:1)):1;
  const double u=double(x-shape.x1)/std::max(1,int(shape.x2-shape.x1));
  const double v=double(y-shape.y1)/std::max(1,int(shape.y2-shape.y1));
  return ((side<0?u>=.5:u<=.5)&&(side<0?v>=.5:v<=.5)) ||
         (2*u-1)*(2*u-1)+(2*v-1)*(2*v-1)<=1.;
}
bool selectionHandleContains(lv_obj_t *object,int x,int y) {
  lv_area_t area;lv_obj_get_coords(object,&area);
  const auto shape=selectionHandleShape(object);
  const auto icon=iconData(object);
  const int width=std::max(int(lv_obj_get_width(object)),icon?icon->metrics.touchTarget():UiMetrics::minimumTouchTarget());
  const int height=std::max(int(lv_obj_get_height(object)),icon?icon->metrics.touchTarget():UiMetrics::minimumTouchTarget());
  const auto grip=selectionHandleGrip(object);
  if(std::abs(x-grip.x)<=width/2&&std::abs(y-grip.y)<=height/2)return true;
  return (x>=area.x1&&x<=area.x2&&y>=area.y1&&y<=area.y2)||
    (x>=shape.x1-4&&x<=shape.x2+4&&y>=shape.y1-4&&y<=shape.y2+4);
}
} // namespace penchat
