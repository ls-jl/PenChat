#include "../../native/rescue/FieldEvent.hpp"
#include "../../native/platform/y08_display.hpp"
#include <cassert>
int main() {
  using namespace penchat;
  const std::string sha="5d10e59f6bc8dddb8111cf4f63542ca88b98bce3de0cb8d61d6733e2bf798598";
  assert(platform::y08DisplayCandidate(sha,"armhf"));
  assert(!platform::y08DisplayCandidate(sha,"aarch64"));
  assert(!platform::y08DisplayCandidate(sha.substr(1),"armhf"));
  for(const auto &entry:fieldOperations()){
    const Json success={{"ok",true},{"status","complete"}};
    Json fault={{"ok",false},{"status","error"},{"error","PRIVATE_TEXT"},{"http_status",429},
      {"api_key","PRIVATE_KEY"},{"text","PRIVATE_DRAFT"},{"image","PRIVATE_IMAGE"}};
    const auto report=fieldError(entry.first,fault);
    assert(report==Json({{"operation",entry.first},{"http_status",429}}));
    if(entry.second!=FieldOutcome::Failed)assert(fieldError(entry.first,success).is_null());
    fault["cancelled"]=true;
    assert(fieldError(entry.first,fault).is_null());
  }
  assert(fieldError("field.error",Json::object()).is_null());
  assert(fieldError("feedback_state",{{"error","transport"}}).is_null());
  assert(fieldError("transfer_error",{{"error","操作已取消"}}).is_null());
}
