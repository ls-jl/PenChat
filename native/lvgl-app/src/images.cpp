#include "device_profile.h"
#include "images.hpp"
#include "accelerometer.h"
#include "photo_orientation.hpp"
#include "camera_logic.h"
#include "network.hpp"
#include "overlay.h"
#include "stb_image.h"
#include "stb_image_write.h"
#include "util.h"
#include "../../scanner/src/hardware.hpp"
#ifdef PENCHAT_NATIVE_DEVICE
#include "../../scanner/src/hardware_ops.hpp"
#endif
#include <cstring>
#include <array>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <unistd.h>
#include <webp/decode.h>
namespace penchat {
Images::Images(Events &e) : events_(e) {
  worker_ = std::thread([this] { work(); });
}
Images::~Images() { stop(); }
void Images::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopped_ = true;
    cancel_ = true;
    queue_.clear();
    pending_.clear();
  }
  condition_.notify_one();
  if (worker_.joinable())
    worker_.join();
}
void Images::trimCache(size_t incoming) {
  while (!order_.empty() && (cache_.size() >= 128 || bytes_ + incoming > 32 * 1024 * 1024)) {
    const auto old = order_.front(); order_.pop_front();
    const auto found = cache_.find(old);
    if (found != cache_.end()) {
      if (found->second) bytes_ -= found->second->pixels.size();
      cache_.erase(found);
    }
  }
}
bool Images::current(const Request &request) const {
  const auto found=pending_.find(request.key);
  return found!=pending_.end()&&found->second==request.id;
}
std::string Images::request(const std::string &path, int w, int h,
                            bool upscale,bool transient) {
  auto key = path + ":" + std::to_string(w) + "x" + std::to_string(h) +
             (upscale ? ":up" : "");
  std::lock_guard<std::mutex> lock(mutex_);
  const auto transientId=transient?++nextRequest_:0;
  if(transient)key+=":transient:"+std::to_string(transientId);
  if (stopped_) return key;
  if (!cache_.count(key)&&!pending_.count(key)) {
    if (queue_.size() >= 64) {
      trimCache(0); cache_[key] = nullptr; order_.push_back(key);
      events_.pushLatest("image_error", {{"key", key}, {"error", "图片队列已满，请稍后重新打开"}});
      return key;
    }
    const auto id=transient?transientId:++nextRequest_;
    pending_.emplace(key,id);
    queue_.push_back({path,key,w,h,upscale,id});
    condition_.notify_one();
  }
  return key;
}
void Images::discard(const std::string &key) {
  std::lock_guard<std::mutex> lock(mutex_);
  pending_.erase(key);
  queue_.erase(std::remove_if(queue_.begin(),queue_.end(),[&](const Request &request) {
    return request.key==key;
  }),queue_.end());
  const auto cached=cache_.find(key);
  if(cached!=cache_.end()) {
    if(cached->second)bytes_-=cached->second->pixels.size();
    cache_.erase(cached);
    order_.erase(std::remove(order_.begin(),order_.end(),key),order_.end());
  }
}
std::shared_ptr<ImageFrame> Images::get(const std::string &key) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = cache_.find(key);
  return it == cache_.end() ? nullptr : it->second;
}
bool Images::failed(const std::string &key) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = cache_.find(key);
  return it != cache_.end() && !it->second;
}
void Images::retry(const std::string &path) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto prefix = path + ":";
  for (auto it = cache_.begin(); it != cache_.end();) {
    if (it->first.compare(0, prefix.size(), prefix) == 0 && !it->second) {
      order_.erase(std::remove(order_.begin(), order_.end(), it->first), order_.end());
      it = cache_.erase(it);
    } else
      ++it;
  }
}
void Images::work() {
  for (;;) {
    Request r;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      condition_.wait(lock, [this] { return stopped_ || !queue_.empty(); });
      if (stopped_)
        return;
      r = queue_.front();
      queue_.pop_front();
    }
    try {
      std::string bytes;
      if (r.path.find("https://") == 0 || r.path.find("http://") == 0) {
        ApiOptions options; options.timeout = 60;
        auto response = http(r.path, "GET", Json::object(), "", cancel_,
          [&bytes](const char *data,size_t count) {
            if(count>16*1024*1024-bytes.size())throw std::runtime_error("Image too large");
            bytes.append(data,count);
          }, options);
        if (response.status < 200 || response.status >= 300 ||
            !response.error.empty())
          throw std::runtime_error("Image download failed");
      } else if (r.path.find("data:image/") == 0) {
        auto comma = r.path.find(',');
        if (comma == std::string::npos ||
            r.path.find(";base64,") == std::string::npos)
          throw std::runtime_error("Unsupported inline image");
        int bits = 0;
        unsigned value = 0;
        const std::string alphabet =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (size_t i = comma + 1; i < r.path.size(); ++i) {
          if (r.path[i] == '=')
            break;
          auto n = alphabet.find(r.path[i]);
          if (n == std::string::npos)
            continue;
          value = (value << 6) | n;
          bits += 6;
          if (bits >= 8) {
            bits -= 8;
            bytes.push_back(char(value >> bits));
          }
          if (bytes.size() > 16 * 1024 * 1024)
            throw std::runtime_error("Image too large");
        }
      } else {
        auto path = r.path;
        if (path.find("file://") == 0)
          path = path.substr(7);
        bytes = fileText(path, 16 * 1024 * 1024);
      }
      {
        std::lock_guard<std::mutex> lock(mutex_);
        if(stopped_)return;
        if(!current(r))continue;
      }
      int w = 0, h = 0, n = 0;
      const auto *source = reinterpret_cast<const uint8_t *>(bytes.data());
      bool webp = bytes.size() >= 12 && bytes.compare(0, 4, "RIFF") == 0 &&
                  bytes.compare(8, 4, "WEBP") == 0;
      if (bytes.empty() || bytes.size() > 16 * 1024 * 1024 ||
          !(webp ? WebPGetInfo(source, bytes.size(), &w, &h)
                 : stbi_info_from_memory(source, bytes.size(), &w, &h, &n)) ||
          w < 1 || h < 1 || w > 65535 || h > 65535 || int64_t(w) * h > 16000000)
        throw std::runtime_error("Unsupported or oversized image");
      std::vector<unsigned char> decoded;
      unsigned char *data = nullptr;
      std::unique_ptr<unsigned char, void (*)(void *)> owned(nullptr,
                                                             stbi_image_free);
      if (webp) {
        decoded.resize(size_t(w) * h * 4);
        data = WebPDecodeRGBAInto(source, bytes.size(), decoded.data(),
                                  decoded.size(), w * 4);
      } else {
        data = stbi_load_from_memory(source, bytes.size(), &w, &h, &n, 4);
        owned.reset(data);
      }
      if (!data)
        throw std::runtime_error("Image decode failed");
      float scale = std::min(float(r.width) / w, float(r.height) / h);
      // Every cached image, including long scan details, is at most 16 MiB.
      scale = std::min(scale, float(std::sqrt(4000000.0 / (double(w) * h))));
      if (!r.upscale)
        scale = std::min(1.f, scale);
      auto image = std::make_shared<ImageFrame>();
      image->width = std::max(1, int(w * scale));
      image->height = std::max(1, int(h * scale));
      image->pixels.resize(size_t(image->width) * image->height * 4);
      for (int y = 0; y < image->height; ++y) {
        if (cancel_) return;
        for (int x = 0; x < image->width; ++x) {
          auto in =
              data +
              (size_t(int64_t(y) * h / image->height) * w +
               size_t(int64_t(x) * w / image->width)) * 4;
          auto out = image->pixels.data() + (size_t(y) * image->width + x) * 4;
          out[0] = in[2];
          out[1] = in[1];
          out[2] = in[0];
          out[3] = in[3];
        }
      }
      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopped_) return;
        if(!current(r))continue;
        auto size = image->pixels.size();
        trimCache(size);
        cache_[r.key] = image;
        order_.push_back(r.key);
        bytes_ += size;
        pending_.erase(r.key);
      }
      events_.push("image_ready", {{"key", r.key}});
    } catch (const std::exception &e) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (stopped_) return;
      if(!current(r))continue;
      trimCache(0);
      cache_[r.key] = nullptr; order_.push_back(r.key);
      pending_.erase(r.key);
      events_.push("image_error", {{"key", r.key}, {"error", e.what()}});
    }
  }
}
namespace {
PhotoTransforms opticalCameraTransforms(int pose,bool fixedWorkspace) {
  static const auto calibration = photoCalibration(fileText("/proc/device-tree/model", 4096));
  auto result=photoTransforms(pose,fixedWorkspace,calibration.preview);
  result.saved=photoEditorRotation(pose,calibration.editorImage);
  return result;
}
#ifdef PENCHAT_NATIVE_DEVICE
std::string sharedScanIspStatus() {
  const auto profile=penchat_scan::detectedScanProfile();
  if(profile.capture.nodes!=penchat_scan::NodePolicy::RkIspPaths||profile.capture.candidates.empty())return {};
  const auto &node=profile.capture.candidates.front().first;
  const auto sysfs="/sys/class/video4linux/"+node.substr(node.find_last_of('/')+1)+"/device";
  // Resolve only the class-device link of the scanner's admitted capture node.
  std::vector<char> path(4096);
  if(!realpath(sysfs.c_str(),path.data()))throw std::runtime_error("无法验证扫描相机的 ISP 路径");
  const std::string device(path.data());
  const auto isp=device.substr(device.find_last_of('/')+1);
  if(isp.compare(0,9,"rkisp-vir")!=0||isp.size()<=9||isp.find_first_not_of("0123456789",9)!=std::string::npos)
    throw std::runtime_error("无法验证扫描相机的 ISP 路径");
  return "/proc/"+isp;
}
std::string idleStockCamera() {
  using namespace penchat_scan;
  using hardware_detail::match;
  using hardware_detail::read;
  std::unique_ptr<DIR,decltype(&closedir)> processes(opendir("/proc"),closedir);
  if(!processes)return {};
  while(auto entry=readdir(processes.get())) {
    const auto pid=atoi(entry->d_name);
    if(pid<=1||!match(pid,"CaptureFrame","CaptureFrame"))continue;
    const auto base="/proc/"+std::to_string(pid);
    const auto leader=captureTaskState(read(base+"/stat"));
    const auto tasks=base+"/task";
    std::unique_ptr<DIR,decltype(&closedir)> threads(opendir(tasks.c_str()),closedir);
    if(!leader.valid||!threads)return {};
    bool seen=false;
    while(auto task=readdir(threads.get())) {
      if(atoi(task->d_name)<=0)continue;
      const auto state=captureTaskState(read(tasks+"/"+task->d_name+"/stat"));
      if(!state.valid||(state.state!='S'&&state.state!='I'))return {};
      seen=true;
    }
    if(seen&&hardware_detail::startTime(pid)==leader.start)return base+":"+leader.start;
  }
  return {};
}
#endif

}
struct Camera::Worker {
  Events events_;
  std::mutex mutex_;
  std::shared_ptr<ImageFrame> frame_;
  std::atomic<bool> stop_{false},save_{false},finished_{false};
  const uint64_t generation_;
  const std::string directory_,workspace_;
  const bool fixedWorkspace_;
  std::atomic<int> previewWidth_{0},previewHeight_{0};
  std::atomic<int> orientation_{0},manualOrientation_{-1},captureOrientation_{0};

  Worker(uint64_t generation,std::string directory,std::string workspace,bool fixedWorkspace)
      : generation_(generation),directory_(std::move(directory)),workspace_(std::move(workspace)),
        fixedWorkspace_(fixedWorkspace) {}
  void work();
};
PhotoTransforms Camera::transforms(int pose) const {
  return opticalCameraTransforms(pose,fixedWorkspace_);
}
Camera::~Camera() {
  stop();
  // A kernel ioctl can remain blocked after cancellation. The worker owns its
  // events and frame memory, so application teardown never waits on that ioctl.
  if(thread_.joinable())thread_.detach();
}
bool Camera::busy() const {return worker_&&!worker_->finished_;}
bool Camera::active() const {return busy()&&!worker_->stop_;}
void Camera::poll() {
  if(!worker_)return;
  const bool finished=worker_->finished_;
  for(auto &event:worker_->events_.drain()) {
    if(worker_->stop_) {
      if(event.type=="photo")unlink(event.data.value("path",std::string()).c_str());
    } else events_.push(std::move(event.type),std::move(event.data));
  }
  if(finished) {
    thread_.join();
    worker_.reset();
  }
}
void Camera::start() {
  poll();
  if(worker_)return;
  auto worker=std::make_shared<Worker>(++generation_,directory_,workspace_,fixedWorkspace_);
  worker->previewWidth_=previewWidth_;worker->previewHeight_=previewHeight_;
  worker->orientation_=orientation_;worker->manualOrientation_=manualOrientation_;
  thread_=std::thread([worker] {worker->work();worker->finished_=true;});
  worker_=std::move(worker);
}
void Camera::stop() {
  if(!worker_)return;
  if(!worker_->stop_.exchange(true))++generation_;
  worker_->save_=false;
  poll();
}
void Camera::previewSize(int width,int height) {
  previewWidth_=width;previewHeight_=height;
  if(worker_){worker_->previewWidth_=width;worker_->previewHeight_=height;}
}
void Camera::orientation(bool automatic,int angle) {
  orientation_=angle;manualOrientation_=automatic?-1:angle;
  if(worker_){worker_->orientation_=orientation_;worker_->manualOrientation_=manualOrientation_;}
}
void Camera::capture(int angle) {
  if(!active())return;
  worker_->captureOrientation_=photoTransforms(angle,fixedWorkspace_).saved;
  worker_->save_=true;
}
std::shared_ptr<ImageFrame> Camera::frame() {
  if(!active())return {};
  std::lock_guard<std::mutex> lock(worker_->mutex_);
  return worker_->frame_;
}
void Camera::Worker::work() {
  const auto generation=generation_;
  auto event=[this,generation](const std::string &name,Json data){data["generation"]=generation;events_.push(name,std::move(data));};
  camera::Capture capture;
  int sensorSession = 0;
  bool highResolution=false;
  int64_t nextSensor = 0;
  int64_t nextPreview = 0;
  // Latest frame, displayed frame and one writable frame; reuse only an owner
  // not published to either reader. The pool dies when the camera worker exits.
  std::array<std::shared_ptr<ImageFrame>,3> previews;
  try {
#ifndef PENCHAT_NATIVE_DEVICE
    if(const auto delay=getenv("PENCHAT_TEST_CAMERA_OPEN_DELAY_MS"))
      std::this_thread::sleep_for(std::chrono::milliseconds(std::max(0,std::min(10000,atoi(delay)))));
#endif
    if(stop_)return;
    if(!camera::deviceCapabilities().photoCamera)
      throw std::runtime_error("此机型没有独立拍照设备，可使用笔头扫描或相册");
    const auto boardModel=fileText("/proc/device-tree/model",4096);
    PhotoOrientation orientationFilter(photoAccelerometerCorrection(boardModel));
    highResolution=boardModel.find("RK3562 Y07 ")!=std::string::npos;
    if(highResolution&&fileText("/sys/class/video4linux/v4l-subdev7/name",4096).find("gc08a8")==std::string::npos)
      throw std::runtime_error("Y07相机传感器与高清配置不匹配");
#ifdef PENCHAT_NATIVE_DEVICE
    if (manualOrientation_ < 0) {
      const auto sensor = camera::startAccelerometer(workspace_);
      if (sensor.ok) sensorSession = sensor.session;
      event("camera_sensor", {{"available",sensor.ok}});
    }
#endif
#ifdef PENCHAT_NATIVE_DEVICE
    const auto stockIsp=sharedScanIspStatus();
    if(!stockIsp.empty()) {
      // A zero frame counter is normal while the pen is idle. Require a
      // registered output and the same sleeping stock capture thread group on
      // successive observations, without opening another virtual ISP node.
      const auto deadline=ticks()+3000;
      std::string previousOwner;
      while(!stop_) {
        const auto status=fileText(stockIsp,64*1024);
        auto owner=status.find("\nOutput ")!=std::string::npos?idleStockCamera():std::string();
        if(!owner.empty()&&owner==previousOwner)break;
        if(ticks()>=deadline)throw std::runtime_error("系统扫描相机仍在初始化，请返回后重试");
        previousOwner=std::move(owner);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
      }
    }
#endif
    if(!stop_) {
      if(!capture.open("",960,720))throw std::runtime_error(capture.lastError());
      event("camera_started",{{"width",capture.width()},{"height",capture.height()}});
    }
    while (!stop_) {
      if (sensorSession && ticks() >= nextSensor) {
        nextSensor = ticks()+200;
        const auto sample = camera::readAccelerometer(sensorSession);
        if (!sample.ok) {
          camera::stopAccelerometer(sensorSession);sensorSession=0;
          event("camera_sensor", {{"available",false}});
        }
        if (sample.ok && !save_) {
          int next = orientationFilter.update(sample.x,sample.y,sample.z,ticks(),orientation_);
          if (next != orientation_) {
            orientation_ = next;
            event("camera_orientation", {{"angle",next}});
          }
        }
      }
      camera::Capture high;
      camera::Capture *source=&capture;
      bool pausedPreview=false;
      camera::CaptureFrame f;
      if(highResolution&&save_.load()) {
        bool ready=high.open("/dev/video29",3264,2448);
        if(!ready){capture.close();pausedPreview=true;ready=high.open("/dev/video29",3264,2448);}
        bool received=false;
        if(ready)for(int tries=0;tries<10&&!stop_;++tries)if(high.grab(&f,200)){received=true;break;}
        if(!received&&!stop_&&!pausedPreview) {
          high.close();capture.close();pausedPreview=true;
          if(high.open("/dev/video29",3264,2448))for(int tries=0;tries<10&&!stop_;++tries)if(high.grab(&f,200)){received=true;break;}
        }
        if(stop_)break;
        if(!received||f.width!=3264||f.height!=2448)throw std::runtime_error("高清照片采集失败，请重试");
        source=&high;
      } else if (!capture.grab(&f, 200))continue;
      if(source==&capture) {
        // Capture requests four V4L2 buffers. Drain at most the other three:
        // preview freshness matters more than replaying already stale frames.
        // This is not the scanner's ordered/no-drop capture path.
        for(int queued=0;queued<3&&!stop_;++queued) {
          camera::CaptureFrame newer;
          if(!capture.grab(&newer,0))break;
          if(!capture.release(f.index)) {
            capture.release(newer.index);
            throw std::runtime_error("Cannot release camera preview buffer");
          }
          f=newer;
        }
      }
      if (f.width < 2 || f.height < 2 || f.width > 4096 || f.height > 4096 ||
          f.yStride < f.width || f.uvStride < f.width ||
          f.size < size_t(f.yStride) * f.height ||
          (f.uv ? f.uvSize < size_t(f.uvStride) * f.height / 2
                : f.size < size_t(f.yStride) * f.height +
                               size_t(f.uvStride) * f.height / 2)) {
        source->release(f.index);
        continue;
      }
      if(stop_){source->release(f.index);break;}
      // A shutter arriving during preview conversion remains pending for the
      // next frame. Y07 can only consume it after receiving the true HD frame.
      const bool takePhoto=(!highResolution||source==&high)&&save_.exchange(false);
      if(!takePhoto) {
        const auto now=ticks();
        if(now<nextPreview){source->release(f.index);continue;}
        // Allow the small timestamp jitter of a 30fps sensor; an exact 33ms
        // gate can otherwise reject alternate frames that arrive 32ms apart.
        nextPreview=now+30;
        std::shared_ptr<ImageFrame> frame;
        for(auto &slot:previews) {
          if(!slot)slot=std::make_shared<ImageFrame>();
          if(slot.use_count()==1){frame=slot;break;}
        }
        if(!frame){source->release(f.index);continue;}
        frame->cameraPose=orientation_.load();
        frame->rotation=opticalCameraTransforms(frame->cameraPose,fixedWorkspace_).preview;
        const int rotatedW=frame->rotation%180?f.height:f.width;
        const int rotatedH=frame->rotation%180?f.width:f.height;
        // Every photo-capable board fits once to its actual viewport. A fixed
        // 240px/720px intermediary only makes LVGL resample the preview again.
        float scale=1.f;
        const int targetW=previewWidth_.load(),targetH=previewHeight_.load();
        if(targetW>0&&targetH>0)
          scale=std::min(scale,std::min(float(targetW)/rotatedW,float(targetH)/rotatedH));
        frame->width=std::max(1,int(rotatedW*scale));
        frame->height=std::max(1,int(rotatedH*scale));
        frame->opaque=true;
        frame->pixels.resize(size_t(frame->width)*frame->height*4);
        // Convert directly from the mapped sensor planes. No packed NV12 copy
        // or full-size intermediate is needed for a disposable preview.
        camera::nv12ToBgra(f.data,f.uv?f.uv:f.data+size_t(f.yStride)*f.height,
          f.width,f.height,f.yStride,f.uvStride,frame->pixels.data(),
          frame->width,frame->height,frame->rotation);
        if(!source->release(f.index))throw std::runtime_error("Cannot release camera preview buffer");
        if(stop_)break;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          frame_=std::move(frame);
        }
        continue;
      }
      std::vector<uint8_t> bytes(size_t(f.width) * f.height * 3 / 2);
      for (int y = 0; y < f.height; ++y)
        std::memcpy(bytes.data() + size_t(y) * f.width,
                    f.data + size_t(y) * f.yStride, f.width);
      for (int y = 0; y < f.height / 2; ++y)
        std::memcpy(bytes.data() + size_t(f.width) * f.height +
                        size_t(y) * f.width,
                    (f.uv ? f.uv : f.data + size_t(f.yStride) * f.height) +
                        size_t(y) * f.uvStride,
                    f.width);
      source->release(f.index);
      if(source==&high)high.close();
      if(stop_)break;
      if (takePhoto) {
        ensureDirectory(directory_);
        struct ReservedPhoto {
          std::string final,part;
          bool published=false;
          ~ReservedPhoto(){if(!published){if(!part.empty())unlink(part.c_str());if(!final.empty())unlink(final.c_str());}}
        } reserved;
        auto &final=reserved.final;auto &part=reserved.part;
        int error = 0;
        if (!camera::reserveMediaPaths(directory_, "IMG", "jpg", &final, &part,
                                       &error))
          throw std::runtime_error("Cannot reserve photo file");
        std::vector<uint8_t> rgb(size_t(f.width) * f.height * 3);
        for (int y = 0; y < f.height && !stop_; ++y)
          for (int x = 0; x < f.width; ++x) {
            int Y = bytes[size_t(y) * f.width + x] - 16;
            auto off =
                size_t(f.width) * f.height + size_t(y / 2) * f.width + (x & ~1);
            int U = bytes[off] - 128, V = bytes[off + 1] - 128;
            auto clamp = [](int n) {
              return uint8_t(std::max(0, std::min(255, n)));
            };
            auto out = rgb.data() + (size_t(y) * f.width + x) * 3;
            out[0] = clamp((298 * Y + 409 * V + 128) >> 8);
            out[1] = clamp((298 * Y - 100 * U - 208 * V + 128) >> 8);
            out[2] = clamp((298 * Y + 516 * U + 128) >> 8);
          }
        if(stop_)break;
        const int pose = captureOrientation_;
        // Normalize the photo once before the first JPEG encode. Crop then
        // displays and saves the same pixels without any UI-only rotation.
        const int angle = opticalCameraTransforms(pose,fixedWorkspace_).saved;
        const int photoW = angle % 180 ? f.height : f.width;
        const int photoH = angle % 180 ? f.width : f.height;
        if (angle) rgb = rotatePhoto(rgb,f.width,f.height,angle);
        if(stop_){unlink(part.c_str());break;}
        if (!stbi_write_jpg(part.c_str(), photoW, photoH, 3, rgb.data(),
                            92) ||
            rename(part.c_str(), final.c_str())) {
          unlink(part.c_str());
          throw std::runtime_error("Cannot save photo");
        }
        if(stop_)break;
        event("photo", {{"path", final},
                               {"width", photoW},
                               {"height", photoH},
                               {"orientation",pose},
                               {"pixel_rotation",angle},
                               {"source", "camera"}});
        reserved.published=true;
      }
      if(pausedPreview&&!stop_&&!capture.open("/dev/video30",960,720))throw std::runtime_error("无法恢复相机预览");
    }
  } catch (const std::exception &e) {
    event("camera_error", {{"error", e.what()}});
  }
  capture.close();
  if (sensorSession) camera::stopAccelerometer(sensorSession);
}
} // namespace penchat
