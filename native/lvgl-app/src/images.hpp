#pragma once
#include "capture.h"
#include "common.hpp"
#include "markdown.hpp"
#include "photo_orientation.hpp"
#include <map>
namespace penchat {
struct ImageFrame {
  int width = 0, height = 0, rotation = 0;
  int cameraPose = 0; // Pose tag; rotation describes the actual preview pixels.
  bool opaque = false;
  std::vector<uint8_t> pixels;
};
class Images {
  struct Request {
    std::string path, key;
    int width, height;
    bool upscale;
    uint64_t id;
  };
  std::mutex mutex_;
  std::condition_variable condition_;
  std::deque<Request> queue_;
  std::map<std::string, std::shared_ptr<ImageFrame>> cache_;
  std::deque<std::string> order_;
  std::map<std::string,uint64_t> pending_;
  uint64_t nextRequest_=0;
  bool current(const Request &request) const;
  size_t bytes_ = 0;
  bool stopped_ = false;
  std::atomic<bool> cancel_{false};
  std::thread worker_;
  Events &events_;
  void work();
  void trimCache(size_t incoming);

public:
  explicit Images(Events &events);
  ~Images();
  void stop();
  std::string request(const std::string &path, int width, int height,
                      bool upscale = false, bool transient = false);
  void discard(const std::string &key);
  std::shared_ptr<ImageFrame> get(const std::string &key);
  bool failed(const std::string &key);
  void retry(const std::string &path);
};
class Camera {
  struct Worker;
  std::shared_ptr<Worker> worker_;
  std::thread thread_;
  Events &events_;
  std::string directory_, workspace_;
  const bool fixedWorkspace_;
  uint64_t generation_=0;
  int previewWidth_=0,previewHeight_=0,orientation_=0,manualOrientation_=-1;

public:
  Camera(Events &events, std::string directory, std::string workspace, bool fixedWorkspace)
      : events_(events), directory_(std::move(directory)), workspace_(std::move(workspace)),
        fixedWorkspace_(fixedWorkspace) {}
  ~Camera();
  void start();
  void stop();
  void poll();
  bool busy() const;
  bool active() const;
  uint64_t generation() const { return generation_; }
  PhotoTransforms transforms(int pose) const;
  void previewSize(int width,int height);
  void capture(int angle=0);
  void orientation(bool automatic,int angle);
  std::shared_ptr<ImageFrame> frame();
};
} // namespace penchat
