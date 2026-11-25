#include "Y08Surface.hpp"
#include "Y08Pattern.hpp"
#include "JQuickContext.h"
#include "elf_slot.hpp"
#include "../../platform/y08_display.hpp"
#include "app_identity.hpp"
#include <cxxabi.h>
#include <dlfcn.h>
#include <memory>
#include <stdexcept>

namespace {
using Type = __cxxabiv1::__class_type_info;
using Unref = void (*)(void *);
constexpr int kFalconBgra = 0;

template<class T> T symbol(void *lib, const char *name) {
  auto address = reinterpret_cast<T>(dlsym(lib, name));
  if (!address) throw std::runtime_error("Y08 Surface ABI symbol unavailable");
  return address;
}

// ARM EABI returns the nontrivial one-pointer sp<Component> via caller-owned
// storage. Its strong reference is released with the verified vendor UNREF.
struct ComponentRef {
  void *component;
  ~ComponentRef() {}
};
static_assert(sizeof(ComponentRef) == sizeof(void *), "Falcon component reference ABI");
}

bool Y08Surface::bind(JSContext *ctx, JSValueConst element, int width, int height) {
#if defined(__arm__) && defined(__ARM_PCS_VFP)
  std::lock_guard<std::mutex> lock(mutex_);
  if (surface_) return width == width_ && height == height_;
  if (!JS_IsObject(element) ||
      JQuick::getAppid(ctx) != PENCHAT_APP_ID || JQuick::getTopApp() != PENCHAT_APP_ID)
    return false;
  static const bool firmwareVerified = penchat::platform::y08DisplayCandidate(penchat_compositor::falconImageHash(), "armhf");
  if (!firmwareVerified)
    throw std::runtime_error("Unverified Y08 Falcon Surface ABI");
  std::unique_ptr<void, decltype(&dlclose)> lib(dlopen("libfalcon.so", RTLD_NOW | RTLD_NOLOAD), dlclose);
  if (!lib) throw std::runtime_error("Loaded Falcon Surface module unavailable");
  const auto legacyUnwrap = symbol<void *(*)(JSValueConst)>(lib.get(), "_ZN12JQBaseObject12FromJSObjectEy");
  const auto base = symbol<const Type *>(lib.get(), "_ZTI12JQBaseObject");
  const auto elmType = symbol<const Type *>(lib.get(), "_ZTI13SurfaceElmApi");
  auto *object = legacyUnwrap(element);
  auto *elm = object ? __cxxabiv1::__dynamic_cast(object, base, elmType, -1) : nullptr;
  if (!elm) throw std::runtime_error("PenChat Surface element type unavailable");
  const auto getElm = symbol<ComponentRef (*)(const void *)>(lib.get(), "_ZNK10BaseElmApi6getElmEv");
  const auto unref = symbol<Unref>(lib.get(), "_ZN6JQuick8REF_BASE5UNREFEv");
  std::unique_ptr<void, Unref> component(getElm(elm).component, unref);
  if (!component) return false;
  auto *surfaceView = __cxxabiv1::__dynamic_cast(component.get(),
      symbol<const Type *>(lib.get(), "_ZTIN6JQuick9ComponentE"),
      symbol<const Type *>(lib.get(), "_ZTIN6JQuick9WXSurfaceE"), -1);
  if (!surfaceView) throw std::runtime_error("PenChat Surface view type unavailable");
  const auto hostView = symbol<void *(*)(void *)>(lib.get(), "_ZN6JQuick9Component11getHostViewEv")(component.get());
  const auto attached = symbol<bool (*)(const void *)>(lib.get(), "_ZN7greenui4View18isAttachedToWindowEv");
  if (!hostView || !attached(hostView)) return false;
  const auto getSurface = symbol<void *(*)(void *)>(lib.get(), "_ZN6JQuick9WXSurface10getSurfaceEv");
  auto *surface = getSurface(surfaceView);
  if (!surface) return false;
  const auto size = [&](const char *name) { return symbol<int (*)(const void *)>(lib.get(), name)(surface); };
  if (size("_ZNK7greenui11SurfaceImpl8getWidthEv") != width ||
      size("_ZNK7greenui11SurfaceImpl9getHeightEv") != height)
    return false;
  auto retain = symbol<Release>(lib.get(), "_ZN7greenui11SurfaceImpl10RefSurfaceEv");
  auto release = symbol<Release>(lib.get(), "_ZN7greenui11SurfaceImpl12UnrefSurfaceEv");
  auto post = symbol<Post>(lib.get(), "_ZN7greenui11SurfaceImpl9postFrameEPviiii");
  retain(surface);
  surface_ = surface; release_ = release; post_ = post; width_ = width; height_ = height;
  return true;
#else
  return false;
#endif
}

bool Y08Surface::bound() {
  std::lock_guard<std::mutex> lock(mutex_);
  return surface_ != nullptr;
}
bool Y08Surface::submit(const std::uint8_t *pixels, int width, int height) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!surface_ || !pixels || width != width_ || height != height_) return false;
  post_(surface_, const_cast<std::uint8_t *>(pixels), kFalconBgra, width * 4, width, height);
  return true;
}
bool Y08Surface::pattern(int width, int height) {
  auto pixels = penchat::y08Pattern(width, height);
  return submit(reinterpret_cast<const std::uint8_t *>(pixels.data()), width, height);
}
void Y08Surface::clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (surface_) release_(surface_);
  surface_ = nullptr;
}
