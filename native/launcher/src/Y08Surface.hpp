#pragma once
#include "quickjs/quickjs.h"
#include <cstdint>
#include <mutex>

// Falcon owns the actual view. A strong native reference is held only while
// the current PenChat page has the display lease.
class Y08Surface {
public:
  ~Y08Surface() { clear(); }
  bool bind(JSContext *, JSValueConst, int width, int height);
  bool bound();
  bool pattern(int width, int height);
  bool submit(const std::uint8_t *, int width, int height);
  void clear();
private:
  using Release = void (*)(void *);
  using Post = void (*)(void *, void *, int, int, int, int);
  std::mutex mutex_;
  void *surface_ = nullptr;
  Release release_ = nullptr;
  Post post_ = nullptr;
  int width_ = 0, height_ = 0;
};
