#pragma once
#include "common.hpp"

namespace penchat {
std::string imageApiBase(const std::string &configured,const std::string &inherited);
Json fetchImageModelList(const Json &config,std::atomic<bool> &cancel);
struct GeneratedImageRequest { std::string url; Json headers, body; };
GeneratedImageRequest generatedImageRequest(const Json &config,const std::string &prompt);
struct GeneratedImageResult { std::string bytes, url; };
GeneratedImageResult decodeGeneratedImageResponse(const Json &config,const Json &response);
GeneratedImageResult generateImage(const Json &config,const std::string &prompt,
                                   std::atomic<bool> &cancel,int timeout);
Json validateGeneratedImage(const std::string &bytes);
}
