#include "../platform/device_tree.hpp"
#include "FieldUpload.hpp"
#include "FieldEvent.hpp"
#include "PanelObservation.hpp"
#include "../platform/y08_display.hpp"
#include <sys/file.h>
#include <sys/wait.h>
#include <spawn.h>
#include "update.hpp"
#include "layout.hpp"
#include <curl/curl.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <miniz.h>
#include <cerrno>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <link.h>
#include <set>
#include <sstream>
#include <sqlite3.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>
extern char **environ;
namespace penchat { namespace rescue {
namespace {
void fail(const char *message){throw std::runtime_error(message);}
Json readJson(const std::string &path,size_t limit=65536) {
  const int fd=open(path.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);if(fd<0)return Json();
  struct stat st{};if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size<0||uint64_t(st.st_size)>limit){close(fd);return Json();}
  std::string text;char buffer[4096];
  for(;;){const auto n=read(fd,buffer,sizeof(buffer));if(n<0&&errno==EINTR)continue;
    if(n<0||text.size()+size_t(n)>limit){close(fd);return Json();}if(!n)break;text.append(buffer,size_t(n));}
  close(fd);auto value=Json::parse(text,nullptr,false);return value.is_discarded()?Json():value;
}
void privateDir(const std::string &path) {
  struct stat st{};if(!lstat(path.c_str(),&st)&&!S_ISDIR(st.st_mode))fail("版本回退目录不是普通目录");
  ensureDirectory(path);
  const auto parent=path.substr(0,path.find_last_of('/'));
  const int fd=open(parent.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
  if(fd<0)fail("版本回退目录无法同步");const bool ok=fsync(fd)==0;close(fd);if(!ok)fail("版本回退目录同步失败");
}
bool privateDirectory(const std::string &path) {
  struct stat st{};return !lstat(path.c_str(),&st)&&S_ISDIR(st.st_mode);
}
void durable(const std::string &path,const Json &value) {
  const auto temporary=path+".part";const auto text=value.dump();
  int fd=open(temporary.c_str(),O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW|O_CLOEXEC,0600);
  if(fd<0)fail("无法保存版本回退状态");
  size_t at=0;while(at<text.size()) {
    const auto n=write(fd,text.data()+at,text.size()-at);
    if(n<0&&errno==EINTR)continue;if(n<=0){close(fd);fail("版本回退状态写入失败");}at+=size_t(n);
  }
  const bool synced=fsync(fd)==0;close(fd);
  if(!synced||rename(temporary.c_str(),path.c_str()))fail("版本回退状态持久化失败");
  fd=open(path.substr(0,path.find_last_of('/')).c_str(),O_DIRECTORY|O_RDONLY|O_CLOEXEC);
  if(fd<0)fail("版本回退目录无法同步");const bool ok=fsync(fd)==0;close(fd);if(!ok)fail("版本回退目录同步失败");
}
std::string uuid() {
  unsigned char bytes[16];if(RAND_bytes(bytes,sizeof(bytes))!=1)fail("无法生成版本回退操作编号");
  bytes[6]=(bytes[6]&15)|64;bytes[8]=(bytes[8]&63)|128;std::string out;
  for(unsigned i=0;i<16;++i){if(i==4||i==6||i==8||i==10)out+='-';out+="0123456789abcdef"[bytes[i]>>4];out+="0123456789abcdef"[bytes[i]&15];}return out;
}
std::string digest(const std::string &text) {
  unsigned char out[EVP_MAX_MD_SIZE];unsigned size=0;EVP_Digest(text.data(),text.size(),out,&size,EVP_sha256(),nullptr);
  std::string result;for(unsigned i=0;i<size;++i){result+="0123456789abcdef"[out[i]>>4];result+="0123456789abcdef"[out[i]&15];}return result;
}
bool leaf(const std::string &s) {
  return !s.empty()&&s!="."&&s!=".."&&s.size()<240&&s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")==std::string::npos;
}
bool hash(const std::string &s){return s.size()==64&&s.find_first_not_of("0123456789abcdef")==std::string::npos;}
bool extendedFieldBuild(const Json &payload) {
  if(!payload.is_object() || payload.value("extended_startup_diagnostics",Json())!=true)
    return false;
  const auto test=payload.value("test_run",Json());
  return test.is_string() && test.get_ref<const std::string &>().size()==36 &&
    test.get_ref<const std::string &>().find_first_not_of("0123456789abcdef-")==std::string::npos;
}
bool rockchipFieldCandidate(const Json &env) {
  return env.value("compatible",Json())==true && env.value("platform",Json())=="rk3562" &&
    env.value("hardware_family",Json())=="rockchip" && env.value("host_abi",Json())=="aarch64" &&
    extendedFieldBuild(env.value("payload",Json()));
}
Json startupDetails(const Json &failure) {
  static const std::set<std::string> stages{
    "runtime_loaded", "child_started", "screen_configured", "firmware_verified", "display_initialized",
    "data_initialized", "interface_initialized", "first_frame_presented", "surface_attached"};
  static const std::set<std::string> categories{
    "runtime_load", "hardware_identity", "screen_configuration", "display_firmware",
    "compositor_init", "native_elf", "child_start", "display_init", "data_init",
    "interface_init", "first_frame", "first_frame_timeout", "startup_timeout",
    "early_exit", "touch_open", "runtime", "display_source_layout", "surface_attach"};
  Json details = Json::object();
  for (const auto &field : {std::make_pair("startup_stage", &stages),
                            std::make_pair("startup_failure", &categories)}) {
    const auto value = failure.value(field.first, Json());
    if (value.is_string() && field.second->count(value.get<std::string>()))
      details[field.first] = value;
  }
  static const std::set<std::string> observations{"element_missing","getter_missing","handle_unavailable","handle_available","getter_failed","detached","surface_not_attached","pattern_submitted","pattern_failed","surface_abi","pending","stale"};
  const auto pid=failure.value("exit_pid",Json());
  if(pid.is_number_integer()&&pid>0&&pid<=4194304)details["exit_pid"]=pid;
  const auto observed=failure.value("surface_observation",Json());
  if(observed.is_string()&&observations.count(observed.get<std::string>()))details["surface_observation"]=observed;
  return details;
}
std::string runtimeLoadStep(const Json &failure) {
  static const std::set<std::string> steps{"package_metadata", "runtime_integrity",
    "runtime_elf", "runtime_dependencies", "runtime_factory"};
  const auto value = failure.value("runtime_load_step", Json());
  return value.is_string() && steps.count(value.get<std::string>()) ? value.get<std::string>() : std::string();
}
Json extendedStartup(const std::string &data, const Json &failure, bool beforeChild) {
  Json info = {{"format",1},{"native_startup",Json::array()}};
  struct utsname system{};
  if (uname(&system)==0) {
    for (const auto &value : {std::make_pair("kernel_release",std::string(system.release)),
                              std::make_pair("machine",std::string(system.machine))})
      if (value.second.size()<=64 && value.second.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._+-")==std::string::npos)
        info[value.first]=value.second;
  }
  const auto step = runtimeLoadStep(failure);
  if (!step.empty()) info["runtime_load_step"] = step;
  const auto config = readJson("/etc/miniapp/resources/cfg.json");
  const auto screen = config.is_object() ? config.value("screen",Json()) : Json();
  if (screen.is_object()) {
    for (const auto *key : {"width","height","direction","xoffset","yoffset",
                            "tp_direction","tp_xoffset","tp_yoffset","fps_max","dbuffer"}) {
      const auto value = screen.value(key,Json());
      if (value.is_number_integer() || value.is_boolean()) info["falcon_screen"][key] = value;
    }
  }
  if(failure.value("startup_failure",std::string())=="display_source_layout")
    info["display_observation"]=observePanel(config);
  if (beforeChild) return info;

  static const std::set<std::string> phases{"display","data","interface","frame","presented"};
  std::string trace;
  {
    const int fd=open(join(data,"lvgl-runtime.log").c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return info;
    char block[4096];
    while(trace.size()<32768){
      const auto n=read(fd,block,sizeof(block));if(n<0&&errno==EINTR)continue;
      if(n<=0)break;trace.append(block,size_t(n));
    }
    close(fd);
  }
  std::istringstream input(trace);
  std::string line;
  while (std::getline(input,line)) {
    char stage[24]{};long long ms=0;
    if (sscanf(line.c_str(),"NATIVE_STARTUP stage=%23[a-z_] elapsed_ms=%lld",stage,&ms)==2 &&
        phases.count(stage) && ms>=0 && ms<=3600000 && info["native_startup"].size()<16) {
      info["native_startup"].push_back({{"stage",stage},{"elapsed_ms",ms}});
    } else if(line=="TOUCH_READY")info["touch_opened"]=true;
    else if(line.compare(0,11,"TOUCH_OPEN ")==0) {
      int opened=0,denied=0;
      if(sscanf(line.c_str(),"TOUCH_OPEN opened=%d denied=%d",&opened,&denied)==2&&opened>=0&&opened<=32&&denied>=0&&denied<=32)
        info["touch_probe"]={{"opened",opened},{"denied",denied}};
    } else if (line.compare(0,14,"DISPLAY_PROBE ")==0) {
      const auto probe=Json::parse(line.substr(14),nullptr,false);
      if (!probe.is_object()) continue;
      Json clean=Json::object();
      for (const auto *key : {"primary","crtc","framebuffer","format","plane","native_format","query_rc","query_errno","attempts","atomic"}) {
        const auto value=probe.value(key,Json());
        if(value.is_number_integer()||value.is_boolean())clean[key]=value;
      }
      for (const auto *key : {"mode","stage","completion"}) {
        const auto value=probe.value(key,Json());
        if(!value.is_string())continue;
        const auto name=value.get<std::string>();
        if(name.size()<=48 && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos)
          clean[key]=name;
      }
      if(!clean.empty())info["display_probe"]=clean;
    }
  }
  return info;
}
std::string loadedFalconHash(std::atomic<bool> &cancel) {
  struct Match { std::string path; unsigned count = 0; } match;
  dl_iterate_phdr([](dl_phdr_info *module, size_t, void *context) {
    auto &found = *static_cast<Match *>(context);
    const std::string path = module->dlpi_name;
    if (path.substr(path.find_last_of('/') + 1) == "libfalcon.so") {
      ++found.count;
      found.path = path;
    }
    return 0;
  }, &match);
  if (match.count != 1) return {};
  try { return updates::fileHash(match.path, cancel); }
  catch (...) { return {}; }
}
void elfBytes(const std::string &bytes,const std::string &platform) {
  if(bytes.size()<52||bytes.compare(0,4,"\177ELF")||bytes[5]!=1)fail("原生文件不是有效的 ELF");
  const auto machine=unsigned(uint8_t(bytes[18]))|(unsigned(uint8_t(bytes[19]))<<8);
  if((platform=="rk3562"&&(bytes[4]!=2||machine!=183))||
     (platform=="cv1826-s"&&(bytes[4]!=1||machine!=40))||
     (platform!="rk3562"&&platform!="cv1826-s"))fail("安装包原生架构与当前设备不匹配");
  if(platform=="cv1826-s"&&!(uint8_t(bytes[37])&4))fail("ARM32 安装包不符合 hard-float ABI");
}
std::string prefix(const std::string &file) {
  char data[64];const int fd=open(file.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
  if(fd<0)fail("无法读取原生组件");const auto n=read(fd,data,sizeof(data));close(fd);
  return n>0?std::string(data,size_t(n)):std::string();
}
Json diagnosticSummary(const std::string &data) {
  Json out=Json::array();
  const std::set<std::string> events={"lifecycle.start","lifecycle.startup_error","lifecycle.runtime_error","lifecycle.exit","lifecycle.stop","lifecycle.background","lifecycle.foreground","ui.error","storage.save_error","scanner.error","scanner.review_error","camera.error"};
  for(const char *file:{"diagnostic-previous.json","diagnostic-current.json"}) {
    const auto source=readJson(join(join(data,".feedback"),file),280*1024);if(!source.is_array())continue;
    for(const auto &entry:source) {
      if(!entry.is_object()||!entry.value("category",Json()).is_string()||!entry.value("event",Json()).is_string())continue;
      const auto category=entry["category"].get<std::string>(),event=entry["event"].get<std::string>();
      if(!events.count(category+"."+event))continue;
      Json record={{"category",category},{"event",event},{"fields",Json::object()}};
      if(entry.value("time_ms",Json()).is_number_integer())record["time_ms"]=entry["time_ms"];
      const auto fields=entry.value("fields",Json());
      for(const char *key:{"signal","status","code","stage","elapsed_ms","rss_bytes","rss_peak_bytes","failed","active","count"})
        if(fields.is_object()&&fields.contains(key)&&(fields[key].is_number_integer()||fields[key].is_boolean()))record["fields"][key]=fields[key];
      if(out.size()>=24)out.erase(out.begin());out.push_back(record);
    }
  }
  return out;
}
struct File {int fd=-1;~File(){if(fd>=0)close(fd);}};
struct HttpResult {long status=0;int code=0;std::string text;curl_off_t length=-1;};
HttpResult http(const std::string &url,const std::string &node,std::atomic<bool> &cancel,
                const std::string &file={},uint64_t expected=0,std::function<void(uint64_t)> progress={},
                const std::string &body={},const std::string &token={},bool head=false,int64_t deadline=0) {
  const bool secure=url.compare(0,8,"https://")==0;
#ifdef PENCHAT_NATIVE_DEVICE
  if(!secure)fail("版本回退服务必须使用 HTTPS");
#else
  if(!secure&&url.compare(0,17,"http://127.0.0.1:")!=0)fail("测试地址必须为 loopback");
#endif
  static const bool initialized=curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK;
  if(!initialized)fail("版本回退网络初始化失败");
  std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> easy(curl_easy_init(),curl_easy_cleanup);
  if(!easy)fail("版本回退连接创建失败");
  struct Transfer {HttpResult result;std::atomic<bool> *cancel;int fd=-1;uint64_t size=0,limit=0;std::function<void(uint64_t)> progress;};
  File output;
  if(!file.empty()){output.fd=open(file.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);if(output.fd<0)fail("版本回退下载文件无法创建");}
  Transfer t{{},&cancel,output.fd,0,expected?expected:2*1024*1024,std::move(progress)};
  auto *c=easy.get();curl_easy_setopt(c,CURLOPT_URL,url.c_str());curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L);
  if(deadline && deadline<=ticks())fail("上报时间已到");
  if(head)curl_easy_setopt(c,CURLOPT_NOBODY,1L);
  curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT_MS,8000L);curl_easy_setopt(c,CURLOPT_TIMEOUT_MS,120000L);
  curl_easy_setopt(c,CURLOPT_LOW_SPEED_LIMIT,1L);curl_easy_setopt(c,CURLOPT_LOW_SPEED_TIME,20L);
  curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,0L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYPEER,1L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYHOST,2L);
  curl_easy_setopt(c,CURLOPT_USERAGENT,"PenChat-Rescue/1");curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L);
  curl_easy_setopt(c,CURLOPT_XFERINFODATA,&t);
  curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,+[](void *p,curl_off_t,curl_off_t,curl_off_t,curl_off_t)->int{return *static_cast<Transfer *>(p)->cancel?1:0;});
  struct UploadClock {
    CURL *easy; int64_t last; curl_off_t uploaded=0,received=0; int phase=0;
  } clock{c,ticks()};
  if(deadline) {
    curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT_MS,30000L);
    curl_easy_setopt(c,CURLOPT_TIMEOUT_MS,static_cast<long>(std::max<int64_t>(1,deadline-ticks())));
    curl_easy_setopt(c,CURLOPT_LOW_SPEED_LIMIT,0L);
    curl_easy_setopt(c,CURLOPT_XFERINFODATA,&clock);
    curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,+[](void *arg,curl_off_t,curl_off_t down,curl_off_t,curl_off_t up)->int {
      auto &watch=*static_cast<UploadClock*>(arg);
      curl_off_t tcp=0;curl_off_t tls=0;
      curl_easy_getinfo(watch.easy,CURLINFO_CONNECT_TIME_T,&tcp);
      curl_easy_getinfo(watch.easy,CURLINFO_APPCONNECT_TIME_T,&tls);
      const int phase=tls>0?2:tcp>0?1:0;
      if(phase>watch.phase||up>watch.uploaded||down>watch.received)watch.last=ticks();
      watch.phase=phase;watch.uploaded=up;watch.received=down;
      return ticks()-watch.last>=30000;
    });
  }
  curl_easy_setopt(c,CURLOPT_WRITEDATA,&t);
  curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,+[](char *data,size_t a,size_t b,void *p)->size_t {
    auto &x=*static_cast<Transfer *>(p);const auto n=a*b;
    if(*x.cancel||n>x.limit-x.size)return 0;
    if(x.fd<0)x.result.text.append(data,n);
    else {size_t at=0;while(at<n){const auto w=write(x.fd,data+at,n-at);if(w<0&&errno==EINTR)continue;if(w<=0)return 0;at+=size_t(w);}}
    x.size+=n;if(x.progress)x.progress(x.size);return n;
  });
  curl_slist *routes=nullptr,*headers=nullptr;
  struct Lists {curl_slist **a,**b;~Lists(){curl_slist_free_all(*a);curl_slist_free_all(*b);}} cleanup{&routes,&headers};
  {
    CURLU *u=curl_url();curl_url_set(u,CURLUPART_URL,url.c_str(),0);char *host=nullptr,*port=nullptr;
    curl_url_get(u,CURLUPART_HOST,&host,0);curl_url_get(u,CURLUPART_PORT,&port,0);
    if(!host){curl_url_cleanup(u);fail("版本回退地址无效");}
    auto target=node;
    if(target.empty()){auto addresses=updates::resolve(host,cancel);if(!addresses.empty())target=addresses.front();}
    if(target.empty()){curl_free(host);curl_free(port);curl_url_cleanup(u);fail("版本回退服务域名解析失败");}
    const std::string route=std::string(host)+":"+(port?port:(secure?"443":"80"))+":"+(target.find(':')==std::string::npos?target:"["+target+"]")+":"+(port?port:(secure?"443":"80"));
    curl_free(host);curl_free(port);curl_url_cleanup(u);routes=curl_slist_append(routes,route.c_str());curl_easy_setopt(c,CURLOPT_CONNECT_TO,routes);
  }
  if(!body.empty()) {
    headers=curl_slist_append(headers,"Content-Type: application/json");
    if(!token.empty())headers=curl_slist_append(headers,("Authorization: Bearer "+token).c_str());
    curl_easy_setopt(c,CURLOPT_HTTPHEADER,headers);curl_easy_setopt(c,CURLOPT_POSTFIELDS,body.data());curl_easy_setopt(c,CURLOPT_POSTFIELDSIZE_LARGE,curl_off_t(body.size()));
  }
  t.result.code=int(curl_easy_perform(c));curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&t.result.status);
  curl_easy_getinfo(c,CURLINFO_CONTENT_LENGTH_DOWNLOAD_T,&t.result.length);
  if(output.fd>=0&&(!t.result.code&&t.result.status==200)&&fsync(output.fd))fail("下载文件同步失败");
  if(output.fd>=0&&(t.result.code||t.result.status!=200||t.size!=expected)) {unlink(file.c_str());if(cancel)fail("cancelled");fail("版本回退包下载失败，请重试");}
  return t.result;
}
struct Entry {std::string relative;uint64_t bytes;bool directory=false;};
void entries(const std::string &root,const std::string &relative,std::vector<Entry> &out,uint64_t &bytes,unsigned depth=0,bool privateRoot=false) {
  if(depth>64||out.size()>200000)fail("备份目录过深或文件过多");
  const auto path=relative.empty()?root:join(root,relative);struct stat st{};
  if(lstat(path.c_str(),&st)){if(errno==ENOENT&&relative.empty())return;fail("备份文件无法读取");}
  if(S_ISREG(st.st_mode)){if(st.st_size<0||uint64_t(st.st_size)>UINT64_MAX-bytes)fail("备份大小异常");bytes+=uint64_t(st.st_size);out.push_back({relative,uint64_t(st.st_size)});return;}
  if(!S_ISDIR(st.st_mode))fail("备份遇到符号链接或特殊文件，未安装");
  if(!relative.empty())out.push_back({relative,0,true});
  std::unique_ptr<DIR,decltype(&closedir)> dir(opendir(path.c_str()),closedir);if(!dir)fail("备份目录无法打开");
  while(auto item=readdir(dir.get())) {
    const std::string name=item->d_name;if(name=="."||name==".."||(privateRoot&&relative.empty()&&(name==".rescue"||name==".rescue-preserve-public")))continue;
    entries(root,relative.empty()?name:join(relative,name),out,bytes,depth+1,privateRoot);
  }
}
void copy(const std::string &from,const std::string &to,std::atomic<bool> &cancel) {
  privateDir(to.substr(0,to.find_last_of('/')));File in,out;
  in.fd=open(from.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);out.fd=open(to.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
  if(in.fd<0||out.fd<0)fail("备份文件创建失败");struct stat before{},after{};
  if(fstat(in.fd,&before)||!S_ISREG(before.st_mode))fail("备份来源不是普通文件");
  char buffer[65536];for(;;){if(cancel)fail("cancelled");const auto n=read(in.fd,buffer,sizeof(buffer));if(n<0&&errno==EINTR)continue;if(n<0)fail("备份读取失败");if(!n)break;
    size_t at=0;while(at<size_t(n)){const auto w=write(out.fd,buffer+at,size_t(n)-at);if(w<0&&errno==EINTR)continue;if(w<=0)fail("备份写入失败");at+=size_t(w);}}
  if(fstat(in.fd,&after)||before.st_size!=after.st_size||before.st_mtim.tv_sec!=after.st_mtim.tv_sec||before.st_mtim.tv_nsec!=after.st_mtim.tv_nsec||fsync(out.fd))fail("备份期间文件变化或同步失败");
}
}
void verifyElf(const std::string &file,const std::string &platform){elfBytes(prefix(file),platform);}
int installationFlags(const std::string &version,const std::string &falconSha) {
  updates::Version target,current;
  if(!updates::Version::parse(version,target)||!updates::Version::parse(PENCHAT_VERSION,current))fail("无效的安装版本");
  if(!(target<current))return 0;
  // Verified CVI PMS already accepts older versions with flags=0. RK bit 14
  // skips only versionCompare, after AMR verification and processArchLibs.
  // Neither policy changes data/schema or integrity checks.
  if(falconSha=="11e46687d3c7301d3049d02d84144ee37e5a9994ca5ec1e9f5eaf278db92519b")return 0;
  static const std::set<std::string> verified={
    "2baaeac4c3cd6d6b990a5694431a367d8946d6ce7631a6929e92de5d64f0f4f4",
    "91e23dcef405d849e17757656cd2603ecc21cc9d20437bf38937c6b13b664a58",
    "5a1017889987de01315d685b28fb832e197359aad48b2e7b9b585eb8f3995e26"};
  if(!verified.count(falconSha))fail("当前 Falcon 固件尚未核验低版本覆盖接口；备份已保留，可选择同版本匹配包");
  return 0x4000;
}
namespace {
Json treePropertyReport(const platform::TreeProperty &property) {
  Json report={{"status",property.status}};
  if(property.error)report["errno"]=property.error;
  if(!property.present())return report;
  report["bytes"]=property.value.size();
  Json values=Json::array();
  for(std::size_t begin=0;begin<property.value.size() && values.size()<8;) {
    const auto end=property.value.find('\0',begin);
    auto value=property.value.substr(begin,end==std::string::npos?end:end-begin);
    begin=end==std::string::npos?property.value.size():end+1;
    if(value.empty())continue;
    if(value.size()>96 || value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ,._+-()")!=std::string::npos) {
      values.push_back("[redacted]");continue;
    }
    // Preserve board names and compatible aliases, stripping ID-like tokens.
    for(std::size_t p=0;p<value.size();) {
      if(!std::isalnum(static_cast<unsigned char>(value[p]))){++p;continue;}
      auto endOfToken=p;
      unsigned digits=0;
      while(endOfToken<value.size() && std::isalnum(static_cast<unsigned char>(value[endOfToken]))) {
        if(std::isdigit(static_cast<unsigned char>(value[endOfToken])))++digits;
        ++endOfToken;
      }
      if(digits>=6) {
        value.replace(p,endOfToken-p,"[redacted]");
        p+=10;
      } else p=endOfToken;
    }
    values.push_back(std::move(value));
  }
  report["values"]=std::move(values);
  return report;
}

Json deviceTreeReport(const platform::DeviceTree &tree) {
  const auto location=[](const platform::TreeLocation &loc) {
    return Json{{"model",treePropertyReport(loc.model)},{"compatible",treePropertyReport(loc.compatible)}};
  };
  return {{"source",tree.source},{"family",tree.identity.name()},
          {"proc",location(tree.primary)},{"sysfs",location(tree.alternate)}};
}
}

Json environment(const std::string &workspace,const std::string &modelPath,const std::string &screenPath,
                 const std::string &alternateTree) {
  Json env={{"platform",""},{"abi_bits",sizeof(void*)*8},{"version",PENCHAT_VERSION},{"appid",PENCHAT_APP_ID},{"compatible",false},{"catalog_compatible",false},{"failure","unsupported_hardware"}};
  const std::string fallback=alternateTree.empty() && modelPath=="/proc/device-tree/model" ?
    "/sys/firmware/devicetree/base" : alternateTree;
  const auto tree=modelPath=="/proc/device-tree/model"&&alternateTree.empty() ?
    platform::systemDeviceTree():platform::probeDeviceTree(modelPath,fallback);
  const auto &raw=std::string(tree.source)=="sysfs"?tree.alternate:tree.primary;
  auto board=raw.model.value+raw.compatible.value;
  std::transform(board.begin(),board.end(),board.begin(),[](unsigned char c){return char(std::tolower(c));});
  const auto &identity=tree.identity;
  env["device_tree"]=deviceTreeReport(tree);
  const std::string platform=identity.packageTarget();
  env["platform"]=platform;env["hardware_family"]=identity.name();env["soc"]=identity.soc;
#if defined(__arm__) && defined(__ARM_PCS_VFP)
  env["host_abi"] = "armhf";
#elif defined(__aarch64__)
  env["host_abi"] = "aarch64";
#endif
  const unsigned requiredBits=platform=="rk3562"?64:platform=="cv1826-s"?32:0;
  env["catalog_compatible"]=requiredBits!=0&&requiredBits==sizeof(void*)*8;
  try {
    const auto screen=Screen::fromConfig(readJson(screenPath),platform=="cv1826-s");env["screen"]=screen.descriptor();
    const ScreenSafety safety{screen.width,screen.height,board.find("rk3562 y07 ")!=std::string::npos};
    env["rescue_inset"]=std::max(16,safety.cornerInset());
  }catch(...){env["screen"]=nullptr;env["failure"]="screen_configuration";}
  auto payload=readJson(join(workspace,"assets/rescue/payload.json"));env["payload"]=payload;
  if(platform.empty())return env;
#ifdef PENCHAT_NATIVE_DEVICE
  const auto host=env.value("host_abi",std::string());
  const bool abiMatches=env.value("catalog_compatible",false)&&
    host==(platform=="rk3562"?"aarch64":"armhf");
  env["catalog_compatible"]=abiMatches;
#endif
  if(!env["catalog_compatible"].get<bool>()){env["failure"]="unsupported_host_abi";return env;}
  if(!payload.is_object()||!payload.value("platform",Json()).is_string()){env["failure"]="payload_metadata";return env;}
  if(payload.value("platform",std::string())!=platform||(platform=="rk3562"?64:32)!=int(sizeof(void*)*8)){env["failure"]="architecture_mismatch";return env;}
  try {verifyElf(join(workspace,"assets/bin/penchat-lvgl"),platform);env["compatible"]=!env["screen"].is_null();if(env["compatible"])env["failure"]="";}
  catch(...){env["failure"]="native_elf";}
  return env;
}
Json validate(const std::string &path,const Json &release,const std::string &platform,std::atomic<bool> &cancel) {
  if(!hash(release.value("sha256",std::string()))||release.value("platform",std::string())!=platform)fail("版本回退包平台或校验信息无效");
  auto result=updates::validatePackage(path,PENCHAT_APP_ID,release.at("version"),release.at("sha256"),cancel,platform);
  if(result["bytes"]!=release.at("size"))fail("版本回退包大小与目录不一致");
  return result;
}
int schema(const std::string &data) {
  struct stat st{};if(lstat(join(data,"penchat.db").c_str(),&st)||!S_ISREG(st.st_mode))return -1;
  void *library=dlopen("libsqlite3.so.0",RTLD_NOW|RTLD_LOCAL);if(!library)return -1;
  using Open=int(*)(const char*,sqlite3**,int,const char*);using Prepare=int(*)(sqlite3*,const char*,int,sqlite3_stmt**,const char**);
  auto open=reinterpret_cast<Open>(dlsym(library,"sqlite3_open_v2"));auto close=reinterpret_cast<int(*)(sqlite3*)>(dlsym(library,"sqlite3_close"));
  auto prepare=reinterpret_cast<Prepare>(dlsym(library,"sqlite3_prepare_v2"));auto step=reinterpret_cast<int(*)(sqlite3_stmt*)>(dlsym(library,"sqlite3_step"));
  auto column=reinterpret_cast<const unsigned char*(*)(sqlite3_stmt*,int)>(dlsym(library,"sqlite3_column_text"));auto finalize=reinterpret_cast<int(*)(sqlite3_stmt*)>(dlsym(library,"sqlite3_finalize"));
  int value=-1;sqlite3 *db=nullptr;sqlite3_stmt *statement=nullptr;
  if(open&&close&&prepare&&step&&column&&finalize&&open(join(data,"penchat.db").c_str(),&db,SQLITE_OPEN_READONLY,nullptr)==SQLITE_OK&&
     prepare(db,"SELECT value FROM schema_meta WHERE key='schema_version'",-1,&statement,nullptr)==SQLITE_OK&&step(statement)==SQLITE_ROW) {
    const auto text=column(statement,0);if(text&&text[0]>='0'&&text[0]<='9'&&!text[1])value=text[0]-'0';
  }
  if(statement&&finalize)finalize(statement);if(db&&close)close(db);dlclose(library);return value;
}
bool nativeAlive(const std::string &data) {
  auto normalize=[](std::string path){while(path.size()>1&&path.back()=='/')path.pop_back();return path;};
  std::unique_ptr<DIR,decltype(&closedir)> dir(opendir("/proc"),closedir);if(!dir)fail("无法确认原生程序已停止");
  while(auto p=readdir(dir.get())) {
    const std::string pid=p->d_name;if(pid.find_first_not_of("0123456789")!=std::string::npos)continue;
    const auto cmd=fileText("/proc/"+pid+"/cmdline",65536);std::vector<std::string> args;size_t at=0;
    while(at<cmd.size()){const auto end=cmd.find('\0',at);args.push_back(cmd.substr(at,end-at));if(end==std::string::npos)break;at=end+1;}
    if(args.empty()||args[0].find("penchat-lvgl")==std::string::npos)continue;
    for(size_t i=1;i+1<args.size();++i)if(args[i]=="--data-dir"&&normalize(args[i+1])==normalize(data))return true;
  }return false;
}
namespace {
class QueueLock {
  File file_;
public:
  QueueLock(const std::string &path,bool wait) {
    file_.fd=open(path.c_str(),O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if(file_.fd<0)fail("诊断队列不可访问");
    while(flock(file_.fd,LOCK_EX|(wait?0:LOCK_NB))) {
      if(errno==EINTR)continue;
      if(!wait && errno==EWOULDBLOCK){close(file_.fd);file_.fd=-1;break;}
      fail("诊断队列锁失败");
    }
  }
  QueueLock(const std::string &path,int inherited) {
    struct stat disk{},handle{};
    if(inherited!=3 || lstat(path.c_str(),&disk) || !S_ISREG(disk.st_mode) ||
       fstat(inherited,&handle)||disk.st_dev!=handle.st_dev||disk.st_ino!=handle.st_ino ||
       flock(inherited,LOCK_EX|LOCK_NB))fail("诊断发送器锁无效");
    file_.fd=inherited;
  }
  int descriptor()const{return file_.fd;}
  bool held()const{return file_.fd>=0;}
  void release(){if(held()){close(file_.fd);file_.fd=-1;}}
};
std::vector<std::string> fieldFiles(const std::string &folder) {
  std::vector<std::string> out;
  std::unique_ptr<DIR,decltype(&closedir)> dir(opendir(folder.c_str()),closedir);
  if(!dir)fail("无法读取诊断队列");
  while(auto *entry=readdir(dir.get())) {
    const std::string name=entry->d_name;
    if(name.size()==69 && name.substr(64)==".json" && hash(name.substr(0,64)))out.push_back(join(folder,name));
  }
  return out;
}
void startFieldSender(const std::string &exe,const std::string &folder) {
  QueueLock owner(join(folder,"sender.lock"),false);
  if(!owner.held())return;
  if(chmod(exe.c_str(),0700))fail("诊断发送器不可执行");
  posix_spawn_file_actions_t actions;
  if(posix_spawn_file_actions_init(&actions))fail("无法启动诊断发送器");
  int error=posix_spawn_file_actions_adddup2(&actions,owner.descriptor(),3);
  for(int fd=0;fd<=2&&!error;++fd)
    error=posix_spawn_file_actions_addopen(&actions,fd,"/dev/null",fd?O_WRONLY:O_RDONLY,0);
  char *args[]={const_cast<char*>(exe.c_str()),const_cast<char*>(folder.c_str()),const_cast<char*>("--inherited-lock"),nullptr};
  pid_t child=0;
  if(!error)error=posix_spawn(&child,exe.c_str(),&actions,nullptr,args,environ);
  posix_spawn_file_actions_destroy(&actions);
  if(error)fail("无法启动诊断发送器");
  std::thread([child]{int status;while(waitpid(child,&status,0)<0&&errno==EINTR){}}).detach();
}
}
int sendFieldReports(const std::string &folder,const Config &config,int inherited) {
  if(config.endpoint.empty()||config.token.empty()||!privateDirectory(folder))return 2;
  const auto deadline=ticks()+180000;
  const auto lockPath=join(folder,"sender.lock");
  std::unique_ptr<QueueLock> owner(inherited<0?new QueueLock(lockPath,false):new QueueLock(lockPath,inherited));
  if(!owner->held())return 0;
  std::atomic<bool> cancel{false};
  auto nodes=config.nodes;nodes.push_back("");
  while(ticks()<deadline) {
    std::string file;Json job;
    {
      QueueLock lock(join(folder,"queue.lock"),true);
      for(const auto &entry:fieldFiles(folder)) {
        auto record=readJson(entry,256*1024);
        if(record.is_object()&&record.value("state",std::string())=="pending"&&record.value("due_ms",int64_t(0))<=nowMs()){
          job=std::move(record);file=entry;break;
        }
      }
      if(file.empty()){owner->release();return 0;}
    }
    const unsigned attempt=job.value("attempts",0u);
    HttpResult reply;
    try{reply=http(config.endpoint,nodes[attempt%nodes.size()],cancel,{},0,{},job.at("payload").dump(),config.token,false,deadline);}
    catch(...){reply.code=7;}
    const auto ack=Json::parse(reply.text,nullptr,false);
    const bool sent=!reply.code&&reply.status==201&&ack.is_object()&&ack.value("ok",Json())==true;
    QueueLock lock(join(folder,"queue.lock"),true);
    auto current=readJson(file,256*1024);
    if(current.is_object()&&current.value("id",std::string())==job.at("id")) {
      current["attempts"]=attempt+1;
      const bool temporary=reply.code||reply.status==429||reply.status>=500||reply.status/100==2;
      current["state"]=sent?"sent":temporary?"pending":"failed";
      current["due_ms"]=nowMs()+(attempt==0?10000:attempt==1?30000:120000);
      durable(file,current);
    }
    if(!sent){owner->release();return 1;}
  }
  return 0;
}
struct Service::Impl {
  std::string workspace,data,publicRoot,root;Config config;Json env;
  mutable std::mutex mutex;std::condition_variable cv;std::thread worker,reporter;
  std::atomic<bool> cancelled{false},closing{false};
  Json published={{"status","idle"},{"releases",Json::array()}},reportState={{"status","idle"}};
  std::string fieldFolder,fieldExe,lastField;
  Json command;std::deque<Json> reportQueue;bool busy=false,reportBusy=false;
  Impl(std::string w,std::string d,std::string p,Config c):workspace(std::move(w)),data(std::move(d)),publicRoot(std::move(p)),root(join(data,".rescue")),config(std::move(c)),env(environment(workspace)) {
#ifndef PENCHAT_NATIVE_DEVICE
    if(config.fixture.is_object())env=config.fixture;
#endif
    try {privateDir(root);privateDir(join(root,"reports"));}
    catch(...){published["storage_error"]="版本回退存储不可写，请检查可用空间和权限";}
    env["rockchip_candidate"]=rockchipFieldCandidate(env);
    const auto payload=env.value("payload",Json());
    // The Y08 display adapter depends on the loaded Falcon ABI. It must also
    // work in a regular CVI package without the private field uploader.
    if(env.value("compatible",Json())==true && env.value("platform",Json())=="cv1826-s" &&
       env.value("host_abi",Json())=="armhf") {
      std::string actual;
#ifndef PENCHAT_NATIVE_DEVICE
      actual=env.value("fixture_falcon_sha256",std::string());
#endif
      if(actual.empty())actual=loadedFalconHash(closing);
      if(hash(actual))env["falcon_sha256"]=actual;
      env["y08_candidate"]=platform::y08DisplayCandidate(actual,"armhf");
    }
    if(payload.is_object() && payload.value("independent_reporter",false) &&
       payload.value("extended_startup_diagnostics",false) && env.value("platform",std::string())=="cv1826-s" &&
       payload.value("test_run",std::string()).size()==36) {
      try {
        const auto exe=join(workspace,"assets/rescue/penchat-field-upload");
        if(updates::fileHash(exe,closing)!=payload.value("reporter_sha256",std::string()))fail("诊断发送器校验失败");
#ifdef PENCHAT_NATIVE_DEVICE
        verifyElf(exe,"cv1826-s");
#endif
        const auto folder=join(root,"field-reports");privateDir(folder);
        fieldFolder=folder;fieldExe=exe;
        if(!fieldFiles(folder).empty())startFieldSender(exe,folder);
      }catch(...){published["reporter_error"]="独立诊断发送器不可用";}
    }
    const auto voiceProfiles=readJson(join(workspace,"assets/rescue/voice-profiles.json"));
    const bool voiceTrial=payload.is_object() && payload.value("voice_trial",Json())==true;
    if((voiceProfiles.is_array()&&!voiceProfiles.empty())||voiceTrial) {
      auto actual=env.value("falcon_sha256",std::string());
      if(actual.empty())actual=loadedFalconHash(closing);
      if(hash(actual)) {
        env["voice_trial"]=voiceTrial;
        if(voiceProfiles.is_array())for(const auto &profile:voiceProfiles) {
          if(profile.is_object() && profile.value("falcon_sha256",Json())==actual &&
             profile.value("service_version",Json()).is_string()) {
            env["voice_service_version"]=profile.at("service_version");
            break;
          }
        }
      }
    }
    auto old=privateDirectory(root)?readJson(join(root,"install.json")):Json();
    if(old.is_object()&&old.value("operation",Json()).is_string()&&old.value("state",Json()).is_string())published["ticket"]=old;
    const bool spoolSafe=privateDirectory(root)&&privateDirectory(join(root,"reports"));
    std::unique_ptr<DIR,decltype(&closedir)> spool(spoolSafe?opendir(join(root,"reports").c_str()):nullptr,closedir);
    // Field builds resume their own envelopes above. Legacy receipts stay with
    // their original build identity in the rescue thread's separate queue.
    if(spool&&fieldFolder.empty())while(auto item=readdir(spool.get())) {
      const std::string name=item->d_name;
      if(name.size()!=69||name.substr(64)!=".json"||!hash(name.substr(0,64))||reportQueue.size()>=32)continue;
      const auto record=readJson(join(join(root,"reports"),name));
      try {
        if(record.is_object()&&record.value("state",std::string())=="pending"&&record.value("attempts",0)<4&&record.value("payload",Json()).is_object())
          reportQueue.push_back({{"code",record["payload"].value("rescue",Json::object()).value("code",std::string("unknown"))},{"fingerprint",name.substr(0,64)}});
      }catch(...){} // A malformed receipt must not prevent loading the rescue module.
    }
    worker=std::thread([this]{run();});
    try{reporter=std::thread([this]{reports();});}catch(...){closing=true;cv.notify_all();worker.join();throw;}
  }
  ~Impl(){closing=true;cancelled=true;cv.notify_all();if(worker.joinable())worker.join();if(reporter.joinable())reporter.join();}
  void status(const std::string &state,const std::string &message="") {
    Json snapshot;{std::lock_guard<std::mutex> lock(mutex);published["status"]=state;published["message"]=message;snapshot=published;}
    try{privateDir(root);durable(join(root,"state.json"),snapshot);}catch(...){} // Best-effort diagnostic; tickets/selected backup manifests are mandatory.
  }
  std::vector<std::string> routes()const{auto n=config.nodes;n.push_back("");return n;}
  HttpResult get(const std::string &url) {
    for(const auto &node:routes()){if(cancelled||closing)fail("cancelled");auto r=http(url,node,cancelled);if(r.code==0&&r.status==200)return r;}
    fail("无法读取版本回退目录，请检查网络后重试");return {};
  }
  bool complete(const std::string &url,uint64_t bytes) {
    for(const auto &node:routes()){if(cancelled||closing)fail("cancelled");try{const auto r=http(url,node,cancelled,{},0,{},"","",true);if(!r.code&&r.status==200&&r.length>=0&&uint64_t(r.length)==bytes)return true;}catch(...){}}
    return false;
  }
  void requireHostAbi() const {if(!env.value("catalog_compatible",false))fail("当前宿主架构没有可用的 PenChat 安装包");}
  std::string base() const {requireHostAbi();const auto platform=env.value("platform",std::string());if(platform.empty())fail("无法识别当前硬件平台");return config.root+"penchat-"+platform+"/";}
  void list() {
    status("listing","正在获取可用版本…");const auto b=base();const auto links=updates::directoryLinks(get(b).text,b);
    Json releases=Json::array();
    for(const auto &link:links) {
      updates::Version version;if(!link.directory||!updates::Version::parse(link.name,version))continue;
      if(releases.size()>=100)break;
      try {
        const auto folder=b+link.name+"/";const auto raw=get(folder+"release.json").text;if(raw.size()>32768)continue;auto r=Json::parse(raw);
        const auto file=r.value("file",std::string()),sha=r.value("sha256",std::string());
        if(r.value("format",0)!=1||r.value("version",std::string())!=link.name||r.value("platform",std::string())!=env["platform"]||
           !leaf(file)||file.size()<5||file.substr(file.size()-4)!=".amr"||!hash(sha)||!r.contains("size")||!r["size"].is_number_unsigned()||r["size"]==0||r["size"]>updates::PackageLimit)continue;
        if(updates::checksum(get(folder+file+".sha256").text,file)!=sha)continue;
        if(!complete(folder+file,r["size"].get<uint64_t>()))continue;
        const auto issues=r.value("known_issues",std::string()),build=r.value("build",std::string());
        const auto notes=r.value("release_notes",std::string()),warning=r.value("install_warning",std::string());
        if(issues.size()>2048||build.size()>1024||notes.size()>8192||warning.size()>2048)continue;
        releases.push_back({{"format",1},{"version",link.name},{"platform",env["platform"]},{"file",file},{"size",r["size"]},
          {"sha256",sha},{"url",folder+file},{"id",sha},{"channel",r.value("channel",std::string())=="release"?"release":"candidate"},
          {"schema",r.value("schema",Json())},{"known_issues",issues},{"build",build},
          {"release_notes",notes},{"install_warning",warning}});
      }catch(...){if(cancelled||closing)throw;}
    }
    std::sort(releases.begin(),releases.end(),[](const Json &a,const Json &b){updates::Version x,y;updates::Version::parse(a.at("version"),x);updates::Version::parse(b.at("version"),y);return y<x;});
    const int current=schema(data);
    for(auto &r:releases) {
      const auto range=r.value("schema",Json());bool compatible=false;
      if(current>=0&&range.is_object()&&range.value("min",Json()).is_number_integer()&&range.value("max",Json()).is_number_integer())compatible=current>=range["min"].get<int>()&&current<=range["max"].get<int>();
      r["compatible"]=compatible;
    }
    {std::lock_guard<std::mutex> lock(mutex);published["releases"]=releases;published["schema"]=current;}
    status("available",releases.empty()?"暂无可回退版本，请稍后刷新或联系开发者提供对应机型安装包。":"请选择要安装的版本");
  }
  Json backup(const std::string &operation) {
    if(nativeAlive(data))fail("原生程序尚未完全停止，不能备份或安装");
    const auto target=join(join(root,"backups"),operation);privateDir(target);
    std::vector<Entry> files,shared;uint64_t bytes=0;entries(data,"",files,bytes,0,true);entries(publicRoot,"",shared,bytes);
    struct statvfs available{};if(statvfs(root.c_str(),&available)||uint64_t(available.f_bavail)*available.f_frsize<bytes+32*1024*1024)fail("完整备份空间不足，未安装");
    // A new SQLite WAL reader can rewrite SHM; use the list's cached schema.
    int sourceSchema=-1;{std::lock_guard<std::mutex> lock(mutex);sourceSchema=published.value("schema",-1);}
    Json manifest={{"format",1},{"operation",operation},{"time_ms",nowMs()},{"appid",PENCHAT_APP_ID},
      {"source_version",PENCHAT_VERSION},{"source_schema",sourceSchema},{"platform",env.at("platform")},{"data_root",data},{"files",Json::array()}};
    std::vector<std::string> directories{target};
    for(const auto &source:std::vector<std::pair<std::string,std::vector<Entry>>>{{data,files},{publicRoot,shared}}) {
      const auto group=source.first==data?"data":"public";privateDir(join(target,group));
      directories.push_back(join(target,group));
      for(const auto &file:source.second) {
        const auto dest=join(join(target,group),file.relative);
        if(file.directory){privateDir(dest);directories.push_back(dest);manifest["files"].push_back({{"path",join(group,file.relative)},{"directory",true}});continue;}
        copy(join(source.first,file.relative),dest,cancelled);
        const auto sha=updates::fileHash(dest,cancelled);manifest["files"].push_back({{"path",join(group,file.relative)},{"size",file.bytes},{"sha256",sha}});
      }
    }
    for(auto it=directories.rbegin();it!=directories.rend();++it){const int fd=open(it->c_str(),O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC);if(fd<0)fail("备份目录无法同步");const bool ok=fsync(fd)==0;close(fd);if(!ok)fail("备份目录同步失败");}
    durable(join(target,"manifest.json"),manifest);return {{"path",target},{"files",manifest["files"].size()},{"bytes",bytes}};
  }
  void prepare(const Json &args) {
    requireHostAbi();
    privateDir(root);
    if(args.contains("backup")&&!args["backup"].is_boolean())fail("备份选项无效");
    const bool withBackup=args.value("backup",true);
    if(!withBackup&&(!args.value("skip_backup_confirmed",Json()).is_boolean()||!args["skip_backup_confirmed"].get<bool>()))fail("不备份回退需要再次确认数据丢失风险");
    Json release;
    {std::lock_guard<std::mutex> lock(mutex);for(const auto &r:published["releases"])if(r["id"]==args.value("id",std::string()))release=r;}
    if(release.is_null())fail("版本列表已变化，请重新选择");
    {std::lock_guard<std::mutex> lock(mutex);published["selected"]=release;published["total"]=release.at("size");published["downloaded"]=0;}
    if(!release.value("compatible",false)&&!args.value("force",false))fail("此版本不兼容或兼容性未知，需要先确认数据风险并强制回退");
    if(nativeAlive(data))fail("请先停止 PenChat 原生程序再进行版本回退安装");
    const auto operation=uuid(),temporary=join(root,operation+".part");
    status("downloading","正在下载版本回退安装包…");bool downloaded=false;
    for(const auto &node:routes()) {
      try{http(release.at("url"),node,cancelled,temporary,release.at("size"),[this](uint64_t size){std::lock_guard<std::mutex> lock(mutex);published["downloaded"]=size;});downloaded=true;break;}
      catch(...){unlink(temporary.c_str());if(cancelled||closing)throw;}
    }
    if(!downloaded)fail("版本回退包下载失败，请重试");
    try {
      status("validating","正在校验包身份及架构…");const auto validated=validate(temporary,release,env.at("platform"),cancelled);
      Json saved;
      if(withBackup){privateDir(join(root,"backups"));status("backing_up","正在完整备份，备份失败不会安装…");saved=backup(operation);}
      if(cancelled||closing)fail("cancelled");
      const auto path=join(root,"package.amr");if(rename(temporary.c_str(),path.c_str()))fail("版本回退包无法暂存");
      Json ticket={{"operation",operation},{"appid",PENCHAT_APP_ID},{"version",release.at("version")},{"platform",env.at("platform")},
        {"sha256",release.at("sha256")},{"size",release.at("size")},{"native_sha256",validated.at("native_sha256")},
        {"path",path},{"backup",saved},{"backup_skipped",!withBackup},{"state","prepared"},{"force",args.value("force",false)}};
      durable(join(root,"install.json"),ticket);
      {std::lock_guard<std::mutex> lock(mutex);published["ticket"]=ticket;}
      status("ready_to_install",withBackup?"备份和校验完成，正在准备安装…":"校验完成，正在准备安装；本次未创建备份");
    }catch(...){unlink(temporary.c_str());throw;}
  }
  void run() {
    try{privateDir(root);durable(join(root,"environment.json"),env);}catch(...){}
    for(;;) {
      Json job;{std::unique_lock<std::mutex> lock(mutex);cv.wait(lock,[this]{return closing||!command.is_null();});if(closing)return;job=command;command=nullptr;}
      try{if(job["op"]=="list")list();else prepare(job["args"]);}catch(const std::exception &e){
        status(cancelled?"cancelled":"error",cancelled?"操作已取消":e.what());
        if(!cancelled&&!fieldFolder.empty()){
          std::lock_guard<std::mutex> guard(mutex);
          if(reportQueue.size()<32){reportQueue.push_back({{"code","runtime"},{"feature",{{"operation","rollback_error"}}}});cv.notify_all();}
        }
      }
      {std::lock_guard<std::mutex> lock(mutex);busy=false;}
    }
  }
  void reports() {
    for(;;) {
      Json failure;{std::unique_lock<std::mutex> lock(mutex);cv.wait(lock,[this]{return closing||!reportQueue.empty();});if(closing && (fieldFolder.empty()||reportQueue.empty()))return;failure=reportQueue.front();reportQueue.pop_front();reportBusy=true;}
      try {
        privateDir(root);privateDir(join(root,"reports"));
        const std::set<std::string> codes={"candidate_ready","startup","runtime","architecture_mismatch","module","native_elf","payload_metadata","screen_configuration","timeout","unsupported_hardware","unsupported_host_abi","unknown"};
        auto code=failure.value("code",std::string("unknown"));if(!codes.count(code))code="unknown";
        const auto resumed=failure.value("fingerprint",std::string());
        auto details = startupDetails(failure);
        auto category = details.value("startup_failure", std::string());
        if(failure.contains("exit_pid")&&(category=="early_exit"||category=="child_start"||category=="runtime")) {
          const auto exit=readJson(join(data,"last-exit.json"));
          const auto child=readJson(join(data,"native-exit.json"));
          if(child.is_object()&&exit.is_object()&&child.value("pid",-1)>0&&child.value("pid",-1)==exit.value("pid",-2)&&child.at("pid")==failure.at("exit_pid")) {
            const auto finalStage=startupDetails(child);
            if(finalStage.contains("startup_failure")) {
              details.update(finalStage);category=details.at("startup_failure").get<std::string>();
            }
          }
        }
        details.erase("exit_pid");
        const auto stage=details.value("startup_stage",std::string());
        const bool feature=failure.contains("feature");
        const bool beforeChild = code=="unsupported_hardware" || category=="surface_attach" ||
          category=="display_source_layout" || feature || category=="runtime_load" || category=="hardware_identity" ||
          category == "display_firmware" || category == "native_elf" || stage == "runtime_loaded" ||
          stage == "firmware_verified";
        const auto exit = beforeChild || code=="candidate_ready" ? Json() : readJson(join(data,"last-exit.json"));
        Json signature=Json::object();
        for(const char *key:{"status","signal"})if(exit.is_object()&&exit.contains(key)&&exit[key].is_number_integer())signature[key]=exit[key];
        if (!hash(resumed)) {
          const auto hostAbi = env.value("host_abi", std::string());
          if (hostAbi == "armhf" || hostAbi == "aarch64") details["host_abi"] = hostAbi;
          const auto soc = env.value("soc", std::string());
          if (!soc.empty()) details["soc"] = soc;
          std::string falcon;
#ifndef PENCHAT_NATIVE_DEVICE
          falcon = env.value("fixture_falcon_sha256", std::string());
#endif
          if(falcon.empty())falcon=env.value("falcon_sha256",std::string());
          if (falcon.empty() && (env.value("platform", std::string()) == "cv1826-s" || (env.value("payload",Json()).is_object()&&env["payload"].value("extended_startup_diagnostics",false))))
            falcon = loadedFalconHash(closing);
          if (hash(falcon)) details["falcon_sha256"] = falcon;
        }
        const auto buildPayload = env.value("payload",Json());
        const auto buildTest = buildPayload.is_object() ? buildPayload.value("test_run",std::string()) : std::string();
        const bool tagged = buildTest.size()==36 && buildTest.find_first_not_of("0123456789abcdef-")==std::string::npos;
        const bool extended = extendedFieldBuild(buildPayload);
        const bool rkReady=env.value("rockchip_candidate",false) && stage=="first_frame_presented";
        if(code=="candidate_ready" && (!extended || (!rkReady &&
           !platform::y08DisplayCandidate(details.value("falcon_sha256",std::string()),details.value("host_abi",std::string()))))) {
          std::lock_guard<std::mutex> lock(mutex);reportBusy=false;continue;
        }
        const auto deviceTree = extended && buildPayload.value("platform",Json())=="rk3562" ?
          env.value("device_tree",Json()) : Json();
        const auto fingerprint=hash(resumed)?resumed:digest(std::string(PENCHAT_VERSION)+env.value("platform",std::string())+buildPayload.dump()+code+(feature?failure["feature"].dump():std::string())+signature.dump()+(details.empty()?std::string():details.dump())+(extended?runtimeLoadStep(failure):std::string())+(code=="unsupported_hardware"&&!deviceTree.is_null()?deviceTree.dump():std::string()));
        const auto folder=fieldFolder.empty()?join(root,"reports"):fieldFolder;
        std::unique_ptr<QueueLock> recordLock;
        if(!fieldFolder.empty())recordLock.reset(new QueueLock(join(folder,"queue.lock"),true));
        const auto reportFile=join(folder,fingerprint+".json");
        auto record=readJson(reportFile,256*1024);const bool retry=failure.value("retry",false);
        const bool recent=record.is_object()&&record.value("fingerprint",std::string())==fingerprint&&nowMs()-record.value("time_ms",int64_t(0))<86400000;
        if(!fieldFolder.empty() && recent && !retry) {
          const auto count=record.value("count",1u);record["count"]=count+failure.value("occurrences",1u);record["last_ms"]=nowMs();durable(reportFile,record);
        }
        if(!retry&&recent&&record.value("state",std::string())!="pending") {
          if(!fieldFolder.empty()){std::lock_guard<std::mutex> lock(mutex);lastField=reportFile;}
          std::lock_guard<std::mutex> lock(mutex);reportState={{"status",record.value("state",std::string("pending"))},{"id",record.value("id",std::string())},{"deduplicated",true}};
        } else {
          const auto id=recent?record.value("id",uuid()):uuid();
          Json payload={{"format_version",1},{"event_id",id},{"time_ms",nowMs()},{"type","rescue_startup_failure"},
            {"app",{{"appid",PENCHAT_APP_ID},{"name",PENCHAT_NAME},{"version",PENCHAT_VERSION},{"platform","linux-rescue"}}},{"description","启动版本回退自动精简诊断"},
            {"screen",env.value("screen",Json())},{"rescue",{{"code",code},{"platform",env["platform"]},{"abi_bits",env["abi_bits"]},
              {"package_platform",env.value("payload",Json()).is_object()?env["payload"].value("platform",std::string()):std::string()}}}};
          payload["rescue"].update(details);
          if(code=="candidate_ready")payload["type"]="candidate_ready";
          if(feature){payload["type"]="feature_error";payload["feature"]=failure.at("feature");}
          for(const char *key:{"status","pid","runtimeId","ownerGeneration","time_ms"})if(exit.is_object()&&exit.contains(key)&&exit[key].is_number())payload["rescue"][key]=exit[key];
          for(const char *key:{"wait_errno","wait_status","requested_signal","native_signal","native_fault_signal"})
            if(exit.is_object()&&exit.contains(key)&&exit[key].is_number_integer())payload["rescue"][key]=exit[key];
          for(const char *key:{"wait_status_available","ipc_eof"})
            if(exit.is_object()&&exit.contains(key)&&exit[key].is_boolean())payload["rescue"][key]=exit[key];
          for(const char *key:{"reason","native_reason","native_phase"}) {
            const auto value=exit.is_object()?exit.value(key,std::string()):std::string();
            const std::set<std::string> allowed{"normal","explicit_exit","signal","ipc_eof","update","runtime_error","startup_error","unknown","process_exit","shutdown_started","shutdown_complete","exception"};
            if(allowed.count(value))payload["rescue"][key]=value;
          }
          payload["diagnostics"]=diagnosticSummary(data);
          if(extended) {
            payload["description"]=code=="candidate_ready"?"候选显示已提交首帧并打开触控":feature?"功能错误自动诊断":"启动版本回退自动诊断";
            payload["startup_diagnostics"]=extendedStartup(data,failure,beforeChild);
            if(deviceTree.is_object())payload["startup_diagnostics"]["device_tree"]=deviceTree;
          }
          if(tagged)payload["rescue"]["test_run"]=buildTest;
          if(recent)payload=record.at("payload");
          else {
            unsigned retained=0;privateDir(join(root,"reports"));
            std::unique_ptr<DIR,decltype(&closedir)> dir(opendir(folder.c_str()),closedir);
            if(dir)while(auto entry=readdir(dir.get())) {
              const std::string name=entry->d_name;if(name.size()!=69||name.substr(64)!=".json"||!hash(name.substr(0,64)))continue;
              const auto path=join(folder,name);const auto old=readJson(path,256*1024);
              if(old.is_object()&&old.value("state",std::string())!="pending"&&nowMs()-old.value("time_ms",int64_t(0))>=86400000)unlink(path.c_str());else ++retained;
            }
            if(retained>=(fieldFolder.empty()?32u:128u))fail("版本回退诊断队列已满");
            record={{"id",id},{"fingerprint",fingerprint},{"time_ms",nowMs()},{"payload",payload},{"attempts",0},{"due_ms",0}};
          }
          if(retry){record["attempts"]=0;record["due_ms"]=0;}
          if(!fieldFolder.empty()){
            if(!record.contains("count"))record["count"]=failure.value("occurrences",1u);
            record["last_ms"]=nowMs();
            record["payload"]["occurrences"]={{"count",record.at("count")},{"first_ms",record.at("time_ms")},{"last_ms",record.at("last_ms")}};
          }
          record["state"]="pending";durable(reportFile,record);
          if(config.endpoint.empty()||config.token.empty()) {
            std::lock_guard<std::mutex> lock(mutex);reportState={{"status","disabled"},{"message","此构建未配置版本回退日志服务"}};
          } else if(!fieldFolder.empty()) {
            {std::lock_guard<std::mutex> guard(mutex);lastField=reportFile;reportState={{"status","pending"},{"id",id}};}
            startFieldSender(fieldExe,folder);
          } else {
            bool sent=false;
            for(unsigned attempt=record.value("attempts",0u);attempt<4&&!closing;++attempt) {
              auto delay=record.value("due_ms",int64_t(0))-nowMs();
              if(delay>0){std::unique_lock<std::mutex> lock(mutex);cv.wait_for(lock,std::chrono::milliseconds(std::min<int64_t>(120000,delay)),[this]{return closing.load();});}
              if(closing)break;
              record["attempts"]=attempt+1;durable(reportFile,record);
              {std::lock_guard<std::mutex> lock(mutex);reportState={{"status","sending"},{"id",id},{"attempt",attempt+1}};}
              const auto nodes=routes();HttpResult response;
              try{response=http(config.endpoint,nodes[attempt%nodes.size()],closing,{},0,{},payload.dump(),config.token);}catch(...){response.code=7;}
              auto reply=Json::parse(response.text,nullptr,false);
              if(response.code==0&&response.status==201&&reply.is_object()&&reply.value("ok",Json())==true){sent=true;break;}
              const bool temporary=response.code||response.status==429||response.status==507||response.status>=500;
              if(!temporary)break;
              int unit=1000;
#ifndef PENCHAT_NATIVE_DEVICE
              unit=std::max(1,config.retryUnitMs);
#endif
              record["due_ms"]=nowMs()+int64_t(unit)*(attempt==0?10:attempt==1?30:120);durable(reportFile,record);
            }
            record["state"]=sent?"sent":closing?"pending":"failed";durable(reportFile,record);
            {std::lock_guard<std::mutex> lock(mutex);reportState={{"status",sent?"sent":"failed"},{"id",id}};}
          }
        }
      }catch(...){std::lock_guard<std::mutex> lock(mutex);reportState={{"status","failed"},{"message","精简诊断暂未发送，可稍后重试"}};}
      {std::lock_guard<std::mutex> lock(mutex);reportBusy=false;}
    }
  }
};
Service::Service(std::string w,std::string d,std::string p,Config c):p_(new Impl(std::move(w),std::move(d),std::move(p),std::move(c))){}
Service::~Service()=default;
Json Service::bootstrap()const{return p_->env;}
Json Service::state()const {
  auto disk=privateDirectory(p_->root)?readJson(join(p_->root,"install.json")):Json();
  if(disk.is_object()&&(!disk.value("operation",Json()).is_string()||!disk.value("state",Json()).is_string()))disk=nullptr;
  std::lock_guard<std::mutex> lock(p_->mutex);
  auto ticket=p_->published.value("ticket",Json());
  if(disk.is_object()&&ticket.is_object()&&disk.value("operation",std::string())==ticket.value("operation",std::string())&&disk!=ticket&&
     (disk.value("state",std::string())=="failed"||disk.value("state",std::string())=="unknown")) {
    p_->published["ticket"]=disk;p_->published["status"]=disk.at("state");
  }
  auto result=p_->published;result["report"]=p_->reportState;result["busy"]=p_->busy;
  if(!p_->lastField.empty()) {
    const auto record=readJson(p_->lastField,256*1024);
    if(record.is_object())result["report"]={{"id",record.at("id")},{"status",record.at("state")}};
  }
  return result;
}
Json Service::request(const std::string &op,const Json &args) {
  if(op!="list"&&op!="prepare")fail("未知版本回退操作");
  std::lock_guard<std::mutex> lock(p_->mutex);if(p_->busy)fail("已有版本回退操作正在执行");
  if(p_->published.value("status",std::string())=="installing")fail("安装已提交，不能重复操作");
  const auto ticket=p_->published.value("ticket",Json());
  if(op=="prepare"&&ticket.is_object()&&(ticket.value("state",std::string())=="requested"||ticket.value("state",std::string())=="unknown"))fail("上次安装结果尚未确认，请先核对结果");
  p_->cancelled=false;p_->busy=true;const auto id=uuid();p_->published["job"]=id;p_->published["status"]="queued";p_->command={{"op",op},{"args",args}};p_->cv.notify_all();return {{"job",id}};
}
void Service::cancel(){
  std::lock_guard<std::mutex> lock(p_->mutex);const auto ticket=p_->published.value("ticket",Json());
  if(p_->published.value("status",std::string())=="installing"||(ticket.is_object()&&
     (ticket.value("state",std::string())=="requested"||ticket.value("state",std::string())=="unknown")))return;
  p_->cancelled=true;p_->published["status"]="cancelled";
}
void Service::report(const Json &failure,bool retry) {
  std::lock_guard<std::mutex> lock(p_->mutex);
  auto report = startupDetails(failure);
  const auto step = runtimeLoadStep(failure);
  if (!step.empty()) report["runtime_load_step"] = step;
  report["code"] = failure.value("code",std::string("unknown"));
  if(failure.contains("operation")) {
    if(p_->fieldFolder.empty())return;
    auto operation=failure.value("operation",std::string());
    if(failure.value("cancelled",Json())==true||failure.value("curl_code",Json())==42)return;
    auto clean=fieldDetails(operation,failure);
    if(clean.is_null())return;
    report["feature"]=std::move(clean);
  }
  report["retry"] = retry;
  if(!p_->fieldFolder.empty()&&!retry) {
    for(auto &queued:p_->reportQueue) {
      auto same=queued;same.erase("occurrences");
      if(same==report){const auto n=queued.value("occurrences",1u);queued["occurrences"]=std::min(n,1000000u)+1;return;}
    }
  }
  if(p_->reportQueue.size()>=128){p_->reportState={{"status","failed"},{"message","诊断待写队列已满"}};return;}
  p_->reportQueue.push_back(std::move(report));
  p_->cv.notify_all();
}
Json Service::authorize(const Json &ticket) {
  p_->requireHostAbi();
  if(p_->cancelled)fail("版本回退操作已取消");
  Json own;
  {std::lock_guard<std::mutex> lock(p_->mutex);own=p_->published.value("ticket",Json());
    if(!own.is_object()||own!=ticket||own.value("state",std::string())!="prepared")fail("安装票据无效或已提交");
    p_->published["ticket"]["state"]="validating_install";}
  try {
    privateDir(p_->root);
    if(nativeAlive(p_->data))fail("原生程序仍运行，安装未提交");
    validate(own.at("path"),own,p_->env.at("platform"),p_->cancelled);
    own["state"]="requested";durable(join(p_->root,"install.json"),own);
    {std::lock_guard<std::mutex> lock(p_->mutex);p_->published["ticket"]=own;p_->published["status"]="installing";}
    return own;
  }catch(...){installResult(own.at("operation"),"failed",-1);throw;}
}
Json Service::verifyInstalled(const Json &info) {
  if(!privateDirectory(p_->root))fail("版本回退存储目录不可用");
  auto ticket=readJson(join(p_->root,"install.json"));if(!ticket.is_object())return {{"verified",false}};
  const auto state=ticket.value("state",std::string());
  if(state!="requested"&&state!="unknown"&&state!="installed")return {{"verified",false}};
  if(info.value("appid",std::string())!=PENCHAT_APP_ID||info.value("version",std::string())!=ticket.at("version"))return {{"verified",false},{"status","unknown"}};
  const auto path=info.value("installPath",std::string());
  if(path.empty()||path.front()!='/'||path.find("..")!=std::string::npos||
     (path!=p_->workspace&&(path.find(std::string("/")+PENCHAT_APP_ID+"/")==std::string::npos&&path.substr(path.find_last_of('/')+1)!=PENCHAT_APP_ID)))fail("安装目录不属于 PenChat");
  const auto file=join(path,"assets/bin/penchat-lvgl");verifyElf(file,p_->env.at("platform"));
  if(updates::fileHash(file,p_->cancelled)!=ticket.at("native_sha256"))return {{"verified",false},{"status","unknown"}};
  installResult(ticket.at("operation"),"installed",0);return {{"verified",true},{"version",ticket.at("version")}};
}
void Service::installResult(const std::string &operation,const std::string &state,int code) {
  privateDir(p_->root);
  auto ticket=readJson(join(p_->root,"install.json"));if(!ticket.is_object()||ticket.value("operation",std::string())!=operation)return;
  if(ticket.value("state",std::string())=="installed"&&state!="installed")return;
  ticket["state"]=state;ticket["code"]=code;durable(join(p_->root,"install.json"),ticket);
  std::lock_guard<std::mutex> lock(p_->mutex);p_->published["ticket"]=ticket;p_->published["status"]=state;
}
void recordInstallResult(const std::string &data,const std::string &operation,const std::string &state,int code) {
  privateDir(join(data,".rescue"));
  const auto path=join(join(data,".rescue"),"install.json");auto ticket=readJson(path);
  if(!ticket.is_object()||ticket.value("operation",std::string())!=operation)return;
  if(ticket.value("state",std::string())=="installed"&&state!="installed")return;
  ticket["state"]=state;ticket["code"]=code;durable(path,ticket);
}
} }
