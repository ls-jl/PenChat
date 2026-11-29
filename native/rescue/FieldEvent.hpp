#pragma once
#include "common.hpp"
#include <map>
namespace penchat {
enum class FieldOutcome { Failed, Flag, ErrorText, Status };
inline const std::map<std::string,FieldOutcome> &fieldOperations() {
  using F=FieldOutcome;
  static const std::map<std::string,F> operations{
    {"camera_error",F::Failed},{"image_error",F::Failed},{"scan_error",F::Failed},
    {"scan_review_error",F::Failed},{"network_error",F::Failed},{"context_error",F::Failed},
    {"draft_error",F::Failed},{"save_error",F::Failed},{"setting_error",F::Failed},
    {"maintenance_error",F::Failed},{"backup_error",F::Failed},{"transfer_error",F::Failed},
    {"keyboard.action.error",F::Failed},{"update_release_fault",F::Failed},{"ui_error",F::Failed},
    {"rollback_error",F::Failed},{"image_stored",F::Flag},{"keyboard.edit.result",F::Flag},
    {"pinyin.cleared",F::Flag},{"ocr.prepared",F::Flag},{"backup.finished",F::Flag},
    {"ocr.result",F::ErrorText},{"keyboard.result",F::ErrorText},{"models",F::ErrorText},
    {"web_reader",F::ErrorText},{"message_prepared",F::ErrorText},{"title_result",F::ErrorText},
    {"balance_result",F::Status},{"update_state",F::Status}};
  return operations;
}
// This second allowlist is applied again at the rescue bridge, independently of the producer.
inline Json fieldDetails(const std::string &event,const Json &data) {
  if(!data.is_object()||!fieldOperations().count(event))return nullptr;
  Json out={{"operation",event}};
  for(const char *key:{"status","http_status","curl_code","code","errno","stage","signal","attempt","batch"}) {
    const auto i=data.find(key);
    if(i!=data.end()&&i->is_number_integer())out[key]=*i;
  }
  return out;
}
inline Json fieldError(const std::string &event,const Json &data) {
  const auto kind=fieldOperations().find(event);
  if(kind==fieldOperations().end()||!data.is_object())return nullptr;
  const auto status=data.find("status"),message=data.find("message"),reason=data.find("error");
  if(data.value("cancelled",Json())==true || data.value("curl_code",Json())==42 ||
     (status!=data.end()&&*status=="cancelled") || (message!=data.end()&&*message=="操作已取消") ||
     (reason!=data.end()&&(*reason=="cancelled"||*reason=="操作已取消")))return nullptr;
  switch(kind->second){
    case FieldOutcome::Flag: if(data.value("ok",Json())!=false)return nullptr;break;
    case FieldOutcome::ErrorText: if(reason==data.end()||!reason->is_string()||reason->get_ref<const std::string&>().empty())return nullptr;break;
    case FieldOutcome::Status: if(status==data.end()||(*status!="error"&&*status!="install_error"))return nullptr;break;
    case FieldOutcome::Failed: break;
  }
  return fieldDetails(event,data);
}
}
