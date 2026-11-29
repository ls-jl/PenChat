#include "chat_memory.hpp"
#include "chat_text.hpp"
#include "context.hpp"
#include <algorithm>
#include <cctype>
#include <set>
#include <stdexcept>
#include <vector>

namespace penchat {
namespace {
std::string lower(std::string value) {
  for(auto &c:value)c=char(std::tolower(static_cast<unsigned char>(c)));
  return value;
}
bool sensitive(const std::string &text) {
  const auto value=lower(text);
  for(const char *marker:{"api key","api_key","apikey","api 密钥","密码","密钥","验证码",
                          "authorization","bearer ","private key","sk-","access token","ghp_"})
    if(value.find(marker)!=std::string::npos)return true;
  return false;
}
bool validId(const std::string &id) {
  return !id.empty()&&id.size()<=80&&std::all_of(id.begin(),id.end(),[](unsigned char c){
    return std::isalnum(c)||c=='_'||c=='-';
  });
}
std::set<std::string> keywords(const std::string &text) {
  std::set<std::string> out;
  std::string word,previous;
  for(size_t i=0;i<text.size();) {
    size_t start=i++;
    const auto c=static_cast<unsigned char>(text[start]);
    if(c<128) {
      previous.clear();
      if(std::isalnum(c))word+=char(std::tolower(c));
      else {if(word.size()>1)out.insert(word);word.clear();}
      continue;
    }
    if(!word.empty()) {if(word.size()>1)out.insert(word);word.clear();}
    while(i<text.size()&&(static_cast<unsigned char>(text[i])&192)==128)++i;
    auto scalar=text.substr(start,i-start);
    if(!previous.empty())out.insert(previous+scalar);
    previous=std::move(scalar);
  }
  if(word.size()>1)out.insert(word);
  return out;
}
auto findEntry(Json &entries,const std::string &id) -> Json::iterator {
  return std::find_if(entries.begin(),entries.end(),[&](const Json &entry){return entry.at("id")==id;});
}
}

bool chatMemoryEnabled(const Json &settings) {
  const auto enabled=settings.find(ChatMemoryEnabledKey);
  return enabled==settings.end()||!enabled->is_boolean()||enabled->get<bool>();
}

std::string normalizeMemoryText(const std::string &text) {
  if(text.size()>512||text.find('\n')!=std::string::npos||text.find('\r')!=std::string::npos||
     std::any_of(text.begin(),text.end(),[](unsigned char c){return c<32||c==127;})||sensitive(text))
    throw std::runtime_error("记忆应为不含凭据的简短单行文字");
  auto result=normalizedChatText(text);
  if(!hasChatText(result))throw std::runtime_error("记忆内容不能为空");
  // Serialization rejects invalid UTF-8 without replacing user data.
  Json(result).dump();
  return result;
}
void validateChatMemory(const Json &entries) {
  if(!entries.is_array()||entries.size()>64||entries.dump().size()>32*1024)
    throw std::runtime_error("记忆已达到容量上限，请在设置中整理");
  std::set<std::string> ids;
  for(const auto &entry:entries) {
    if(!entry.is_object()||(entry.size()!=5&&entry.size()!=6)||!entry.contains("id")||!entry["id"].is_string()||
       !validId(entry["id"].get<std::string>())||!ids.insert(entry["id"].get<std::string>()).second||
       !entry.contains("revision")||!entry["revision"].is_number_integer()||
       entry["revision"].get<int64_t>()<1||!entry.contains("updated_at")||
       !entry["updated_at"].is_number_integer()||entry["updated_at"].get<int64_t>()<0||
       !entry.contains("text")||!entry["text"].is_string()||
       (entry.contains("source_message")&&(!entry["source_message"].is_string()||
         !validId(entry["source_message"].get<std::string>())))||
       (entry.value("source",Json())!="user"&&entry.value("source",Json())!="model"))
      throw std::runtime_error("记忆记录格式无效");
    normalizeMemoryText(entry["text"].get<std::string>());
  }
}
Json chatMemoryEntries(const Json &settings) {
  auto entries=settings.value(ChatMemoryKey,Json::array());
  validateChatMemory(entries);
  return entries;
}
Json memoryMatches(const Json &entries,const std::string &query,size_t tokenBudget) {
  const auto terms=keywords(query.substr(0,4096));
  std::vector<std::pair<int,const Json *>> ranked;
  for(const auto &entry:entries) {
    const auto own=keywords(entry.at("text").get<std::string>());
    int overlap=0;
    for(const auto &term:terms)overlap+=int(own.count(term));
    ranked.emplace_back(overlap,&entry);
  }
  std::stable_sort(ranked.begin(),ranked.end(),[](const auto &a,const auto &b) {
    if(a.first!=b.first)return a.first>b.first;
    return a.second->at("updated_at")>b.second->at("updated_at");
  });
  Json result=Json::array();
  for(const auto &item:ranked) {
    const auto &entry=*item.second;
    const auto text=entry.at("text").get<std::string>();
    const auto cost=estimatedText(text)+estimatedText(entry.at("id").get<std::string>())+12;
    if(cost>tokenBudget)continue;
    if(item.first==0&&result.size()>=6)continue; // Small recent fallback for rephrased or short questions.
    tokenBudget-=cost;
    result.push_back({{"id",entry.at("id")},{"text",text}});
  }
  return result;
}
void changeMemory(Json &entries,const std::string &operation,const std::string &id,
                  const std::string &text,bool user,const std::string &sourceMessage) {
  auto next=entries;
  if(operation=="add") {
    const auto value=normalizeMemoryText(text);
    if(std::none_of(next.begin(),next.end(),[&](const Json &e){return e["text"]==value;})) {
      Json entry={{"id",uid("memory")},{"text",value},{"revision",1},
        {"source",user?"user":"model"},{"updated_at",nowMs()}};
      if(!sourceMessage.empty())entry["source_message"]=sourceMessage;
      next.push_back(std::move(entry));
    }
  } else {
    auto found=findEntry(next,id);
    if(found==next.end())throw std::runtime_error("这条记忆已不存在，请重新读取");
    if(operation=="forget")next.erase(found);
    else if(operation=="update") {
      (*found)["text"]=normalizeMemoryText(text);
      const auto revision=found->at("revision").get<int64_t>();
      if(revision>=INT64_MAX-1)throw std::runtime_error("记忆版本超出范围");
      (*found)["revision"]=revision+1;
      (*found)["source"]=user?"user":"model";
      (*found)["updated_at"]=nowMs();
      if(sourceMessage.empty())found->erase("source_message");
      else (*found)["source_message"]=sourceMessage;
    } else throw std::runtime_error("未知的记忆操作");
  }
  validateChatMemory(next);
  entries=std::move(next);
}
bool mergeMemoryChanges(Json &current,const Json &baseline,const Json &updated) {
  validateChatMemory(current);validateChatMemory(baseline);validateChatMemory(updated);
  auto next=current,proposed=updated;
  for(const auto &original:baseline) {
    const auto id=original.at("id").get<std::string>();
    const auto newer=findEntry(proposed,id);
    if(newer!=proposed.end()&&*newer==original)continue;
    const auto actual=findEntry(next,id);
    if(actual==next.end()||*actual!=original)return false;
    if(newer==proposed.end())next.erase(actual);
    else *actual=*newer;
  }
  auto old=baseline;
  for(const auto &entry:updated) {
    const auto id=entry.at("id").get<std::string>();
    if(findEntry(old,id)!=old.end())continue;
    if(findEntry(next,id)!=next.end())return false;
    if(std::none_of(next.begin(),next.end(),[&](const Json &existing){return existing["text"]==entry["text"];}))
      next.push_back(entry);
  }
  try {validateChatMemory(next);}
  catch(const std::exception &) {return false;}
  current=std::move(next);
  return true;
}
}
