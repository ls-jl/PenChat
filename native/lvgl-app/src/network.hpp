#pragma once
#include "common.hpp"
#include "api_config.hpp"
namespace penchat {
class SseParser {
  std::string buffer_, data_, event_;
  bool carriage_ = false, first_ = true;
  std::function<void(const std::string &, const std::string &)> callback_;
  void line(std::string value);

public:
  explicit SseParser(
      std::function<void(const std::string &, const std::string &)> callback)
      : callback_(std::move(callback)) {}
  void feed(const char *data, size_t n);
  void finish();
};
struct HttpResult {
  long status = 0;
  std::string body, error, errorCode, contentType, requestId;
  int64_t elapsedMs = 0;
  int curlCode = 0;
  int64_t retryAfterSeconds = 0;
  Json timings = Json::object();
};
struct HttpRoute {
  std::string host, target;
  unsigned port = 443;
};
struct HttpIdentity { std::string provider, endpoint, revision, headerProfile; };
void setHttpIdleSeconds(int seconds);
int httpIdleSeconds();
void invalidateHttpProvider(const std::string &provider);
void shutdownHttp();
Json httpDiagnostics();
HttpResult http(const std::string &url, const std::string &method,
                const Json &headers, const std::string &body,
                std::atomic<bool> &cancel,
                std::function<void(const char *, size_t)> chunks = {},
                const ApiOptions &options = {},
                std::function<bool()> complete = {},
                const HttpIdentity &identity = {}, const HttpRoute &route = {});
void materializeToolImages(Json &input);
Json requestBody(const Json &model, Json input, bool streaming);
Json anthropicRequestBody(const Json &model, const Json &input, bool streaming);
void streamAnthropic(const Json &model, Json input, std::atomic<bool> &cancel,
                     Events &events, int generation);
std::string redactApiError(const std::string &error, const Json &model);
Json fetchModelList(const Json &model, std::atomic<bool> &cancel);
std::string apiRoot(const Json &model);
Json apiHeaders(const Json &model);
HttpResult apiRequest(const Json &model, const std::string &resource,
                      const std::string &method, const std::string &body,
                      std::atomic<bool> &cancel,
                      std::function<void(const char *, size_t)> chunks = {},
                      std::function<bool()> complete = {}, const Json &requestHeaders = nullptr,
                      size_t responseLimit = 0);
struct ChatToolServices {
  Json memories = Json::array(), image = Json::object();
  std::string userText, userMessage, plotFont;
  std::function<bool(const Json &)> approveImage;
  std::function<void(const char *, const std::string &, int64_t)> imageProgress;
};
void streamChat(const Json &model, Json input, std::atomic<bool> &cancel,
                Events &events, int generation,
                std::function<Json(const Json &)> compact = {}, ChatToolServices tools = {});
std::string generateTitle(Json model, const std::string &question,
                          const std::string &answer, int maxCharacters,
                          std::atomic<bool> &cancel, bool imageOnly = false);
} // namespace penchat
