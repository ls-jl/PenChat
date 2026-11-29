#pragma once
#include "common.hpp"
#include <cerrno>
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <unistd.h>
namespace penchat { namespace rescue {
// The kernel framebuffer describes the post-rotation panel, not Falcon's source
// bitmap. Observe buffer flips without mapping pixels, claiming display or input.
inline Json observePanel(const Json &cfg) {
  Json out={{"source_layout","unverified"}};
  const auto device=cfg.is_object()?cfg.value("device",Json()):Json();
  const auto path=device.is_object()?device.value("fb",std::string()):std::string();
  if(path.compare(0,7,"/dev/fb")||path.size()<8||path.size()>10||
     path.find_first_not_of("0123456789",7)!=std::string::npos){out["stage"]="fb_config";return out;}
  int fd=open(path.c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
  if(fd<0){out["stage"]="fb_open";out["errno"]=errno;return out;}
  struct Close {int fd;~Close(){close(fd);}} cleanup{fd};
  fb_var_screeninfo v{};fb_fix_screeninfo f{};
  if(ioctl(fd,FBIOGET_VSCREENINFO,&v)||ioctl(fd,FBIOGET_FSCREENINFO,&f)){
    out["stage"]="fb_query";out["errno"]=errno;return out;
  }
  out.update(Json{{"stage","panel_observed"},{"width",v.xres},{"height",v.yres},{"virtual_height",v.yres_virtual},
    {"stride_bytes",f.line_length},{"bits_per_pixel",v.bits_per_pixel},
    {"red",Json::array({v.red.offset,v.red.length})},{"green",Json::array({v.green.offset,v.green.length})},
    {"blue",Json::array({v.blue.offset,v.blue.length})},{"alpha",Json::array({v.transp.offset,v.transp.length})}});
  unsigned flips=0,samples=0,prior=v.yoffset;
  for(int i=0;i<8;++i){usleep(20000);if(ioctl(fd,FBIOGET_VSCREENINFO,&v))break;
    ++samples;if(v.yoffset!=prior)++flips;prior=v.yoffset;}
  out["samples"]=samples;out["buffer_flips"]=flips;return out;
}
} }
