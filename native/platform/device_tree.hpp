#pragma once
#include "identity.hpp"
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace penchat { namespace platform {
struct TreeProperty {
  const char *status = "not_checked";
  int error = 0;
  std::string value;
  bool present() const { return !value.empty(); }
};

inline TreeProperty readTreeProperty(const std::string &path) {
  constexpr std::size_t limit = 4096;
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
  if (fd < 0) return {"open_failed", errno, {}};
  struct Close { int fd; ~Close() { close(fd); } } closer{fd};
  struct stat info{};
  if (fstat(fd, &info) < 0) return {"stat_failed", errno, {}};
  if (!S_ISREG(info.st_mode)) return {"not_regular", 0, {}};
  std::string result;
  for (;;) {
    char bytes[512];
    const auto count = read(fd, bytes, sizeof(bytes));
    if (count < 0 && errno == EINTR) continue;
    if (count < 0) return {"read_failed", errno, {}};
    if (!count) break;
    if (result.size() + static_cast<std::size_t>(count) > limit) return {"too_large", 0, {}};
    result.append(bytes, static_cast<std::size_t>(count));
  }
  if (result.find_first_not_of(std::string("\0 \t\n\r", 5)) == std::string::npos)
    return {"empty", 0, {}};
  return {"read", 0, std::move(result)};
}

struct TreeLocation { TreeProperty model, compatible; };

struct DeviceTree {
  TreeLocation primary, alternate;
  Identity identity;
  const char *source = "none";
};

inline TreeLocation readTree(const std::string &modelPath) {
  const auto slash = modelPath.find_last_of('/');
  const auto sibling = modelPath.substr(0, slash == std::string::npos ? 0 : slash + 1) + "compatible";
  return {readTreeProperty(modelPath), readTreeProperty(sibling)};
}

inline DeviceTree probeDeviceTree(const std::string &primaryModel, const std::string &alternateRoot) {
  DeviceTree probe;
  probe.primary = readTree(primaryModel);
  const auto primary = identify(probe.primary.model.value, probe.primary.compatible.value);
  probe.identity = primary;
  if (primary.family != Family::Unknown) probe.source = "proc";
  if (alternateRoot.empty()) return probe;

  probe.alternate = readTree(alternateRoot + "/model");
  const auto fallback = identify(probe.alternate.model.value, probe.alternate.compatible.value);
  probe.identity = mergeIdentity(primary, fallback);
  if (probe.identity.family == Family::Ambiguous) {
    probe.source = primary.family == Family::Ambiguous || fallback.family == Family::Ambiguous
      ? "ambiguous" : "conflict";
  } else if (fallback.family != Family::Unknown &&
             (primary.family == Family::Unknown || (primary.soc.empty() && !fallback.soc.empty()))) {
    probe.source = "sysfs";
  }
  return probe;
}

inline const DeviceTree &systemDeviceTree() {
  static const auto probe = probeDeviceTree("/proc/device-tree/model", "/sys/firmware/devicetree/base");
  return probe;
}
} }
