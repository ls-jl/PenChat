#pragma once
#include <string>

namespace penchat { namespace platform {
inline bool y08DisplayCandidate(const std::string &sha,const std::string &abi) {
  return abi=="armhf" && sha=="5d10e59f6bc8dddb8111cf4f63542ca88b98bce3de0cb8d61d6733e2bf798598";
}
} }
