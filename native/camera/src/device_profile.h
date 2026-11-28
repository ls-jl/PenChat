#pragma once
#include "../../platform/device_tree.hpp"
namespace camera {
// Runtime media capabilities, consumed by shared native services.
// UI/business components never select hardware by screen resolution or model.
struct DeviceCapabilities {
  const char *family;
  bool physicalScreenConfig,sharedCaptureDisplay,photoCamera,multiLineOcr;
};
inline DeviceCapabilities deviceCapabilities() {
#ifdef PENCHAT_CVI_PLATFORM
  return {"cvi-arm32",true,true,false,false};
#elif defined(PENCHAT_NATIVE_DEVICE)
  // Preview discovery can prefer fixed video nodes and change their formats.
  // Keep that verified media path separate from generic RK display admission.
  const auto &identity=penchat::platform::systemDeviceTree().identity;
  const bool mediaProfile=identity.family==penchat::platform::Family::Rockchip && identity.soc=="rk3562";
  return {"rockchip",false,false,mediaProfile,mediaProfile};
#else
  return {"rockchip",false,false,true,true};
#endif
}
}
