#include "generated_image.hpp"
#include "network.hpp"
#include <curl/curl.h>
#include <stb_image.h>
#include <webp/decode.h>
#include <algorithm>
#include <cctype>
#include <memory>
#include <stdexcept>

namespace penchat {
namespace {
constexpr size_t ImageLimit=4*1024*1024;
std::string decode64(const std::string &value) {
  static const std::string alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if(value.empty()||value.size()%4||value.size()>(ImageLimit+2)/3*4)
    throw std::runtime_error("生图返回的图片为空或超过大小限制");
  std::string bytes;
  bytes.reserve(value.size()/4*3);
  for(size_t i=0;i<value.size();i+=4) {
    unsigned n=0,pad=0;
    for(size_t j=0;j<4;++j) {
      const char c=value[i+j];
      if(c=='=') {
        if(i+4!=value.size()||j<2)throw std::runtime_error("图片 Base64 格式无效");
        ++pad;n<<=6;
      } else {
        const auto digit=alphabet.find(c);
        if(pad||digit==std::string::npos)throw std::runtime_error("图片 Base64 格式无效");
        n=(n<<6)|unsigned(digit);
      }
    }
    if((pad==1&&(n&0xc0))||(pad==2&&(n&0xf000)))throw std::runtime_error("图片 Base64 填充无效");
    bytes+=char(n>>16);
    if(pad<2)bytes+=char(n>>8);
    if(!pad)bytes+=char(n);
  }
  if(bytes.empty()||bytes.size()>ImageLimit)throw std::runtime_error("生图图片超过大小限制");
  return bytes;
}
std::string rootUrl(const std::string &value) {
  std::unique_ptr<CURLU,decltype(&curl_url_cleanup)> url(curl_url(),curl_url_cleanup);
  if(!url||value.size()>2048||curl_url_set(url.get(),CURLUPART_URL,value.c_str(),0))
    throw std::runtime_error("生图 Base URL 无效");
  const auto part=[&](CURLUPart key) {
    char *raw=nullptr;curl_url_get(url.get(),key,&raw,0);
    std::unique_ptr<char,decltype(&curl_free)> result(raw,curl_free);
    return raw?std::string(raw):std::string();
  };
  const auto scheme=part(CURLUPART_SCHEME),host=part(CURLUPART_HOST);
  const bool loopback=host=="127.0.0.1"||host=="localhost"||host=="[::1]";
  if((scheme!="https"&&!(scheme=="http"&&loopback))||host.empty()||
     value.find_first_of("?#")!=std::string::npos||!part(CURLUPART_USER).empty()||
     !part(CURLUPART_PASSWORD).empty())
    throw std::runtime_error("生图 Base URL 需为 HTTPS，不包含凭据、查询或片段");
  auto root=part(CURLUPART_URL);
  while(!root.empty()&&root.back()=='/')root.pop_back();
  return root;
}
}

GeneratedImageRequest generatedImageRequest(const Json &config,const std::string &prompt) {
  auto root=rootUrl(config.at("base_url").get<std::string>());
  const auto model=config.at("model").get<std::string>(),key=config.value("api_key",std::string());
  const auto kind=config.at("protocol").get<std::string>(),shape=config.value("shape",std::string("square"));
  if(key.empty()||model.empty()||model.size()>128||prompt.empty()||prompt.size()>4000||
     (shape!="square"&&shape!="wide"&&shape!="tall"))
    throw std::runtime_error("请检查生图模型、密钥、提示词和画幅");
  if(kind=="gemini") {
    if(!std::all_of(model.begin(),model.end(),[](unsigned char c){return std::isalnum(c)||c=='-'||c=='_'||c=='.';}))
      throw std::runtime_error("Gemini 图片模型请填写模型名称");
    const auto ratio=shape=="wide"?"3:2":shape=="tall"?"2:3":"1:1";
    return {root+"/models/"+model+":generateContent",{{"Content-Type","application/json"},{"x-goog-api-key",key}},
      {{"contents",Json::array({{{"parts",Json::array({{{"text",prompt}}})}}})},
       {"generationConfig",{{"responseModalities",Json::array({"TEXT","IMAGE"})},{"imageConfig",{{"aspectRatio",ratio}}}}}}};
  }
  if(kind!="openai")throw std::runtime_error("不支持的文生图协议");
  const auto size=shape=="wide"?"1536x1024":shape=="tall"?"1024x1536":"1024x1024";
  constexpr const char *resource="/images/generations";
  if(root.size()<std::char_traits<char>::length(resource)||
     root.compare(root.size()-std::char_traits<char>::length(resource),std::string::npos,resource))root+=resource;
  return {root,{{"Content-Type","application/json"},{"Authorization","Bearer "+key}},
    {{"model",model},{"prompt",prompt},{"n",1},{"size",size}}};
}

GeneratedImageResult decodeGeneratedImageResponse(const Json &config,const Json &response) {
  if(!response.is_object())throw std::runtime_error("生图回包格式无效");
  if(config.at("protocol")=="gemini") {
    if(response.value("promptFeedback",Json::object()).contains("blockReason"))
      throw std::runtime_error("Gemini 拒绝生成这张图片");
    for(const auto &candidate:response.value("candidates",Json::array())) {
      if(candidate.value("finishReason",std::string())!="STOP")continue;
      for(const auto &part:candidate.value("content",Json::object()).value("parts",Json::array())) {
        const auto image=part.value("inlineData",Json::object());
        if(image.value("mimeType",std::string()).compare(0,6,"image/")==0&&image.value("data",Json()).is_string())
          return {decode64(image["data"].get<std::string>()),{}};
      }
    }
  } else {
    const auto items=response.value("data",Json::array());
    if(items.is_array()&&!items.empty()&&items.front().is_object()) {
      const auto &image=items.front();
      if(image.value("b64_json",Json()).is_string())return {decode64(image["b64_json"]),{}};
      const auto url=image.value("url",std::string());
      if(url.size()<=4096&&url.compare(0,8,"https://")==0)return {{},url};
      if(!url.empty())throw std::runtime_error("生图返回了不安全或无效的图片地址");
    }
  }
  throw std::runtime_error("生图服务没有返回可用图片");
}
GeneratedImageResult generateImage(const Json &config,const std::string &prompt,
                                   std::atomic<bool> &cancel,int timeout) {
  const auto request=generatedImageRequest(config,prompt);
  ApiOptions options;
  options.timeout=std::max(1,std::min(timeout,180));
  options.responseBytes=6*1024*1024;
  auto r=http(request.url,"POST",request.headers,request.body.dump(),cancel,{},options);
  if(cancel)throw std::runtime_error("生图已取消");
  if(r.status<200||r.status>=300) {
    if(r.status>=400)throw std::runtime_error("生图服务返回 HTTP "+std::to_string(r.status));
    throw std::runtime_error("生图请求状态未知，请核对服务商后再手动发起");
  }
  if(!r.error.empty())throw std::runtime_error("图片响应中断或超过大小限制，请核对服务商");
  auto result=decodeGeneratedImageResponse(config,Json::parse(r.body,nullptr,false));
  return result;
}
Json validateGeneratedImage(const std::string &bytes) {
  if(bytes.empty()||bytes.size()>ImageLimit)throw std::runtime_error("生图图片为空或过大");
  const auto data=reinterpret_cast<const unsigned char *>(bytes.data());
  const bool webp=bytes.size()>=12&&bytes.compare(0,4,"RIFF")==0&&bytes.compare(8,4,"WEBP")==0;
  const bool png=bytes.compare(0,8,"\x89PNG\r\n\x1a\n",8)==0;
  const bool jpeg=bytes.compare(0,3,"\xff\xd8\xff",3)==0;
  int w=0,h=0,c=0;
  const bool valid=webp?WebPGetInfo(data,bytes.size(),&w,&h):
    (png||jpeg)&&stbi_info_from_memory(data,int(bytes.size()),&w,&h,&c);
  if(!valid||w<1||h<1||int64_t(w)*h>4194304)
    throw std::runtime_error("生图的格式或像素尺寸不受支持");
  if(webp) {
    std::unique_ptr<uint8_t,decltype(&WebPFree)> check(WebPDecodeRGB(data,bytes.size(),nullptr,nullptr),WebPFree);
    if(!check)throw std::runtime_error("WebP 图片无法解码");
  } else {
    std::unique_ptr<stbi_uc,decltype(&stbi_image_free)> check(
      stbi_load_from_memory(data,int(bytes.size()),&w,&h,&c,3),stbi_image_free);
    if(!check)throw std::runtime_error("图片无法解码");
  }
  return {{"width",w},{"height",h},{"mime",webp?"image/webp":png?"image/png":"image/jpeg"},{"size",bytes.size()}};
}
}
