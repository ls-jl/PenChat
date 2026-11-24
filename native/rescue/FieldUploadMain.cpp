#include "FieldUpload.hpp"
#include "feedback_private.hpp"
#include <unistd.h>
#include <dirent.h>
#include <cstdlib>

int main(int argc, char **argv) {
  const bool inherited=argc==3 && std::string(argv[2])=="--inherited-lock";
  if (argc != 2 && !inherited) return 2;
  // Last resort for a blocked filesystem or resolver outside libcurl callbacks.
  // Each pending record has already been committed before this process starts.
  alarm(180);
  // A Falcon host can own device descriptors without FD_CLOEXEC.
  if (auto *fds = opendir("/proc/self/fd")) {
    while (auto *entry = readdir(fds)) {
      char *end = nullptr;
      const long fd = strtol(entry->d_name, &end, 10);
      if (*end == 0 && fd > (inherited?3:2) && fd != dirfd(fds)) close(static_cast<int>(fd));
    }
    closedir(fds);
  } else return 2;
  using namespace penchat;
  try {
    rescue::Config config;
    config.endpoint = FeedbackBuild_endpoint;
    config.token = FeedbackBuild_token;
    config.nodes = Json::parse(FeedbackBuild_nodes).get<std::vector<std::string>>();
#ifndef PENCHAT_NATIVE_DEVICE
    if (const char *url = getenv("PENCHAT_FIXTURE_REPORT_URL")) {
      if (std::string(url).compare(0,17,"http://127.0.0.1:") != 0) return 2;
      config.endpoint = url;
      config.token = "fixture";
      config.nodes.clear();
    }
#endif
    return rescue::sendFieldReports(argv[1], config,inherited?3:-1);
  } catch (...) { return 1; }
}
