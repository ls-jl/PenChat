#pragma once
#include <cctype>
#include <string>
namespace penchat { namespace platform {
enum class Family { Unknown, Rockchip, Cvi, Ambiguous };
struct Identity {
  Family family=Family::Unknown;
  std::string soc;
  const char *packageTarget() const {
    return family==Family::Rockchip?"rk3562":family==Family::Cvi?"cv1826-s":"";
  }
  const char *name() const {
    return family==Family::Rockchip?"rockchip":family==Family::Cvi?"cvi":family==Family::Ambiguous?"ambiguous":"unknown";
  }
};
inline bool identityDigit(char c) { return c>='0' && c<='9'; }
inline bool identityLetter(char c) { return c>='a' && c<='z'; }
inline bool rkSoc(const std::string &token) {
  return (token.size()==6 || (token.size()==7 && identityLetter(token.back()))) &&
    token.compare(0,2,"rk")==0 && identityDigit(token[2]) &&
    identityDigit(token[3]) && identityDigit(token[4]) && identityDigit(token[5]);
}
inline bool cviSoc(const std::string &token) {
  if((token.size()!=6 && token.size()!=7) || token.compare(0,4,"cv18")!=0)
    return false;
  const char a=token[4],b=token[5];
  if(token.size()==7) return identityDigit(a)&&identityDigit(b)&&identityLetter(token.back());
  return (identityDigit(a)&&(identityDigit(b)||b=='x')) || (a=='x'&&b=='x');
}
inline Identity mergeIdentity(const Identity &first,const Identity &second) {
  if(first.family==Family::Unknown) return second;
  if(second.family==Family::Unknown) return first;
  if(first.family!=second.family || first.family==Family::Ambiguous)
    return {Family::Ambiguous,{}};
  return first.soc.empty()?second:first;
}
inline std::string lowerIdentity(std::string text) {
  for(auto &c:text)c=char(std::tolower(static_cast<unsigned char>(c)));
  return text;
}
inline Identity modelIdentity(const std::string &model) {
  auto text=lowerIdentity(model);
  Identity result;
  for(size_t start=0;start<text.size();) {
    if(!std::isalnum(static_cast<unsigned char>(text[start]))) {++start;continue;}
    size_t end=start+1;
    while(end<text.size()&&std::isalnum(static_cast<unsigned char>(text[end])))++end;
    const auto token=text.substr(start,end-start);
    if(rkSoc(token))result=mergeIdentity(result,{Family::Rockchip,token});
    else if(token=="rockchip")result=mergeIdentity(result,{Family::Rockchip,{}});
    else if(cviSoc(token))result=mergeIdentity(result,{Family::Cvi,token});
    start=end;
  }
  return result;
}
// Each compatible entry is a kernel-provided hardware identifier. Resolve the
// vendor namespace independently of the optional canonical SoC identifier.
inline Identity identify(const std::string &model,const std::string &compatible="") {
  Identity result;
  for(size_t start=0;start<compatible.size();) {
    const auto finish=compatible.find('\0',start);
    auto entry=lowerIdentity(compatible.substr(start,finish==std::string::npos?finish:finish-start));
    const auto first=entry.find_first_not_of(" \t\r\n"),last=entry.find_last_not_of(" \t\r\n");
    if(first!=std::string::npos) {
      entry=entry.substr(first,last-first+1);
      const auto comma=entry.find(',');
      const auto part=comma==std::string::npos?entry:entry.substr(comma+1);
      if(entry.compare(0,9,"rockchip,")==0 && !part.empty() &&
         part.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_.+")==std::string::npos)
        result=mergeIdentity(result,{Family::Rockchip,rkSoc(part)?part:std::string()});
      else if(cviSoc(part))result=mergeIdentity(result,{Family::Cvi,part});
    }
    if(finish==std::string::npos)break;
    start=finish+1;
  }
  if(result.family==Family::Unknown)return modelIdentity(model);
  if(result.soc.empty()&&result.family!=Family::Ambiguous) {
    const auto board=modelIdentity(model);
    if(board.family==result.family)result.soc=board.soc;
  }
  return result;
}
} }
