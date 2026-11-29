#include "generated_image.hpp"
#include "network.hpp"
#include <curl/curl.h>
#include <stb_image.h>
#include <webp/decode.h>
#include <algorithm>
#include <cctype>
#include <memory>
#include <set>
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
constexpr char imagesResource[]="/images/generations";
bool removeEndpoint(std::string &root,const std::string &suffix) {
  if(root.size()<suffix.size()||root.compare(root.size()-suffix.size(),suffix.size(),suffix))return false;
  root.resize(root.size()-suffix.size());return true;
}
Json imageHeaders(const std::string &protocol,const std::string &key) {
  return {{"Content-Type","application/json"},
    {protocol=="gemini"?"x-goog-api-key":"Authorization",protocol=="gemini"?key:"Bearer "+key}};
}
bool geminiModelId(const std::string &id) {
  return std::all_of(id.begin(),id.end(),[](unsigned char c){
    return std::isalnum(c)||c=='-'||c=='_'||c=='.';
  });
}
bool listsImageOutput(const Json &model,const std::string &id) {
  for(const char *field:{"output_modalities","outputModalities"}) {
    const auto modes=model.find(field);
    if(modes!=model.end()&&modes->is_array())
      return std::find(modes->begin(),modes->end(),"image")!=modes->end()||
             std::find(modes->begin(),modes->end(),"IMAGE")!=modes->end();
  }
  auto name=id;
  for(auto &c:name)c=char(std::tolower(static_cast<unsigned char>(c)));
  for(const char *hint:{"image","dall-e","flux","seedream","stable-diffusion"})
    if(name.find(hint)!=std::string::npos)return true;
  return false;
}
}

std::string imageApiBase(const std::string &configured,const std::string &inherited) {
  if(!configured.empty())return configured;
  auto root=inherited;
  while(!root.empty()&&root.back()=='/')root.pop_back();
  for(const char *suffix:{"/chat/completions","/responses","/messages"})if(removeEndpoint(root,suffix))break;
  return root;
}

Json fetchImageModelList(const Json &config,std::atomic<bool> &cancel) {
  const auto protocol=config.value("protocol",std::string("openai"));
  const auto key=config.value("api_key",std::string());
  if(key.empty())throw std::runtime_error("请先在模型管理中填写服务商的 API Key");
  if(protocol!="openai"&&protocol!="gemini")throw std::runtime_error("不支持的文生图协议");
  const bool gemini=protocol=="gemini";
  auto root=rootUrl(config.at("base_url").get<std::string>());
  if(!gemini)removeEndpoint(root,imagesResource);
  const auto headers=imageHeaders(protocol,key);
  Json request={{"base_url",root},{"api_key",key},{"provider_id",config.value("provider",std::string())},
                {"provider_metadata",{{"api","chat"}}}};
  auto choices=Json::array();
  std::set<std::string> ids,tokens;
  std::string resource="/models";
  const auto deadline=ticks()+20000;
  for(int page=0;page<20;++page) {
    const auto remaining=deadline-ticks();
    if(cancel||remaining<=0)throw std::runtime_error("模型列表获取已停止");
    request["tool_remaining_ms"]=remaining;
    const auto reply=apiRequest(request,resource,"GET","",cancel,{},{},headers,2*1024*1024);
    if(cancel)throw std::runtime_error("模型列表获取已取消");
    if(!reply.error.empty()||reply.status<200||reply.status>=300) {
      if(reply.status==401||reply.status==403)
        throw std::runtime_error("模型列表权限不足，请检查服务商密钥");
      if(reply.status>=400)throw std::runtime_error("服务商未提供模型列表（HTTP "+std::to_string(reply.status)+"）");
      throw std::runtime_error("模型列表获取失败，请检查地址和网络后重试");
    }
    const auto document=Json::parse(reply.body,nullptr,false);
    if(!document.is_object())throw std::runtime_error("服务商返回的模型列表格式无效");
    const auto rows=document.find(gemini?"models":"data");
    if(rows==document.end()||!rows->is_array())throw std::runtime_error("服务商返回的模型列表格式无效");
    for(const auto &row:*rows) {
      if(!row.is_object())continue;
      const auto name=row.find(gemini?"name":"id");
      if(name==row.end()||!name->is_string())continue;
      auto id=name->get<std::string>();
      if(gemini) {
        if(id.compare(0,7,"models/")!=0)continue;
        id.erase(0,7);
        if(!geminiModelId(id))continue;
        const auto methods=row.find("supportedGenerationMethods");
        if(methods!=row.end()&&methods->is_array()&&
           std::find(methods->begin(),methods->end(),"generateContent")==methods->end())continue;
      }
      if(id.empty()||id.size()>128||std::any_of(id.begin(),id.end(),[](unsigned char c){return c<32||c==127;}))continue;
      if(ids.insert(id).second)choices.push_back({{"id",id},{"image_hint",listsImageOutput(row,id)}});
      if(choices.size()>2000)throw std::runtime_error("服务商模型列表过大，请手动填写模型 ID");
    }
    const auto token=gemini?document.value("nextPageToken",std::string()):std::string();
    if(token.empty()) {
      std::stable_sort(choices.begin(),choices.end(),[](const Json &a,const Json &b) {
        if(a.at("image_hint")!=b.at("image_hint"))return a.at("image_hint")>b.at("image_hint");
        return a.at("id")<b.at("id");
      });
      return choices;
    }
    if(token.size()>1024||!tokens.insert(token).second)throw std::runtime_error("模型列表分页无效");
    std::unique_ptr<char,decltype(&curl_free)> escaped(curl_easy_escape(nullptr,token.data(),int(token.size())),curl_free);
    if(!escaped)throw std::runtime_error("模型列表分页无效");
    resource=std::string("/models?pageToken=")+escaped.get();
  }
  throw std::runtime_error("服务商模型列表分页过多，请手动填写模型 ID");
}

GeneratedImageRequest generatedImageRequest(const Json &config,const std::string &prompt) {
  auto root=rootUrl(config.at("base_url").get<std::string>());
  const auto model=config.at("model").get<std::string>(),key=config.value("api_key",std::string());
  const auto kind=config.at("protocol").get<std::string>(),shape=config.value("shape",std::string("square"));
  if(key.empty()||model.empty()||model.size()>128||prompt.empty()||prompt.size()>4000||
     (shape!="square"&&shape!="wide"&&shape!="tall"))
    throw std::runtime_error("请检查生图模型、密钥、提示词和画幅");
  if(kind=="gemini") {
    if(!geminiModelId(model))
      throw std::runtime_error("Gemini 图片模型请填写模型名称");
    const auto ratio=shape=="wide"?"3:2":shape=="tall"?"2:3":"1:1";
    return {root+"/models/"+model+":generateContent",imageHeaders(kind,key),
      {{"contents",Json::array({{{"parts",Json::array({{{"text",prompt}}})}}})},
       {"generationConfig",{{"responseModalities",Json::array({"TEXT","IMAGE"})},{"imageConfig",{{"aspectRatio",ratio}}}}}}};
  }
  if(kind!="openai")throw std::runtime_error("不支持的文生图协议");
  const auto size=shape=="wide"?"1536x1024":shape=="tall"?"1024x1536":"1024x1024";
  removeEndpoint(root,imagesResource);
  root+=imagesResource;
  return {root,imageHeaders(kind,key),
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
