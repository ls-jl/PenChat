#include "app.hpp"
#include "chat_memory.hpp"
#include "generated_image.hpp"
#include "theme.hpp"
#include <cctype>

namespace penchat {
namespace {
constexpr const char *ImageSettings = "image_generation";
std::string foldedModelId(std::string value) {
  for(auto &c:value)c=char(std::tolower(static_cast<unsigned char>(c)));
  return value;
}
std::string imageShape(const std::string &shape) {
  return shape=="wide"?"横图":shape=="tall"?"竖图":"方图";
}
}

void App::chatMemoryPage() {
  pageHeader("跨会话记忆");
  const auto settings=db_.settings();
  const bool enabled=chatMemoryEnabled(settings);
  const int inset=uiMetrics_.dp(12),width=layout().contentWidth()-2*inset;
  const int pitch=settingsRowHeight()+uiMetrics_.dp(8);
  int y=uiMetrics_.dp(8);
  settingsRow("memory_enabled","跨会话记忆",enabled?"开启 · 聊天模型可读取和管理":"关闭 · 保留已有记忆",
    inset,y,width,[this,enabled] {
      if(enabled) {db_.setting(ChatMemoryEnabledKey,false);build();return;}
      const auto config=db_.settings();
      if(config.value("chat_memory_notice",false)) {db_.setting(ChatMemoryEnabledKey,true);build();return;}
      modal("开启跨会话记忆","本机聊天会共享这份记忆。相关条目会作为参考资料发送给当前聊天服务商。"
        "模型可以保存、修改和忘记记忆，你也可以在这里管理它们，或在单个聊天中暂停。");
      auto layer=modal_;
      const auto gap=uiMetrics_.dp(10),w=layout().modalWidth(),buttonWidth=uiMetrics_.dp(100);
      auto action=button(layer,"开启",w-2*buttonWidth-2*gap,screen_.height-uiMetrics_.dp(66),
        buttonWidth,uiMetrics_.touchTarget(),[this] {
          events_.push("memory_enable_confirm",{});
        });
      primary(action);chatToolConfirmation_=action;
    },enabled);
  y+=pitch;
  auto note=label(pageContent_,"相关记忆会作为参考资料发送给当前聊天服务商。可在单个会话中暂停。",
    inset,y,width,UiFont::FormNote,theme::palette().muted);
  lv_obj_update_layout(note);
  y+=lv_obj_get_height(note)+uiMetrics_.dp(12);
  settingsRow("memory_add","添加记忆","保存一条可在其他聊天使用的事实或偏好",
    inset,y,width,[this] {editMemory(Json::object());});
  y+=pitch;
  try {
    const auto entries=chatMemoryEntries(settings);
    for(auto it=entries.rbegin();it!=entries.rend();++it) {
      const auto entry=*it;
      settingsRow("memory:"+entry.at("id").get<std::string>(),entry.at("text").get<std::string>(),
        entry.at("source")=="user"?"用户记录":"模型记录",inset,y,width,[this,entry]{
          const auto id=entry.at("id").get<std::string>();
          choiceMenu("memory_entry",{{"edit","编辑记忆"},{"forget","删除这条记忆"}},"",
            [this,entry,id](const std::string &action) {
              if(action=="edit")editMemory(entry);
              else {
                try {db_.changeChatMemory("forget",id,"");build();}
                catch(const std::exception &e){error(e.what());}
              }
            });
        });
      y+=pitch;
    }
    if(entries.empty())label(pageContent_,"还没有记忆。可以在这里添加，或在聊天里请模型记住一件事。",
      inset,y+uiMetrics_.dp(6),width,UiFont::FormNote,theme::palette().muted);
  } catch(const std::exception &e) {
    label(pageContent_,e.what(),inset,y,width,UiFont::FormNote,theme::palette().danger);
  }
}

void App::editMemory(const Json &entry) {
  const auto id=entry.value("id",std::string());
  edit(entry.value("text",std::string()),"填写一条记忆",[this,id](const std::string &text) {
    try {db_.changeChatMemory(id.empty()?"add":"update",id,text);build();}
    catch(const std::exception &e){error(e.what());}
  },256);
}

void App::imageGenerationPage() {
  pageHeader("文生图 API");
  auto config=db_.settings().value(ImageSettings,Json::object());
  if(!config.is_object())config=Json::object();
  const auto providerId=config.value("provider",std::string());
  const auto protocol=config.value("protocol",std::string("openai"));
  const auto model=config.value("model",std::string());
  const auto base=config.value("base_url",std::string());
  const auto shape=config.value("shape",std::string("square"));
  const bool automatic=config.value("automatic",false);
  const auto providers=db_.query("SELECT id,name FROM providers WHERE enabled=1 ORDER BY created_at");
  std::string providerName;
  std::vector<std::pair<std::string,std::string>> choices;
  for(const auto &provider:providers) {
    const auto id=provider.at("id").get<std::string>();
    const auto name=provider.at("name").get<std::string>();
    choices.emplace_back(id,name);
    if(id==providerId)providerName=name;
  }
  if(!providerId.empty()&&!choices.empty())choices.emplace_back("","清除服务商选择");

  const auto geometry=layout();
  const auto flow=uiMetrics_.form();
  const int inset=flow.inset,width=std::max(1,geometry.contentWidth()-2*inset);
  const int pitch=settingsRowHeight()+flow.settingsGap;
  const bool twoColumns=geometry.category()==LayoutClass::WideLandscape&&width>=uiMetrics_.dp(480);
  const int column=twoColumns?(width-flow.columnGap)/2:width;
  int y=flow.settingsTop,index=0;
  const auto section=[&](const std::string &id,const std::string &caption) {
    if(twoColumns&&index%2)y+=pitch;
    index=0;
    auto heading=label(pageContent_,caption,inset+uiMetrics_.settings().inset,y,width,
      UiFont::Detail,theme::palette().muted);
    const auto height=std::max(flow.sectionMinimum,int(font(uiMetrics_.fontSize(UiFont::Detail))->line_height));
    lv_obj_set_height(heading,height);
    settingsGroups_.emplace_back(id,heading);
    y+=height+flow.settingsGap;
  };
  const auto save=[this](const std::string &key,const Json &value) {
    auto next=db_.settings().value(ImageSettings,Json::object());
    if(!next.is_object())next=Json::object();
    if(next.contains(key)&&next.at(key)==value)return;
    next[key]=value;
    db_.setting(ImageSettings,next);
    build();
  };
  const auto row=[&](const std::string &key,const std::string &title,const std::string &detail,
                     std::function<void()> action) {
    const bool right=twoColumns&&index%2;
    settingsRow(key,title,detail,inset+(right?column+flow.columnGap:0),y,column,std::move(action));
    ++index;
    if(!twoColumns||right)y+=pitch;
  };
  section("image_api","接口配置");
  const std::string providerDetail=!providerName.empty()?providerName:choices.empty()?"前往模型管理添加服务商":
    providerId.empty()?"请选择服务商 · 使用其 API Key":"原服务商不可用，请重新选择";
  row("image_provider","服务商",providerDetail,[this,choices,providerId,save] {
    if(choices.empty()) {show("provider");return;}
    choiceMenu("image_provider",choices,providerId,[save](const std::string &value){save("provider",value);});
  });
  row("image_protocol","API 协议",protocol=="gemini"?"Gemini 原生":"OpenAI 兼容",[this,protocol,save] {
    choiceMenu("image_protocol",{{"openai","OpenAI 兼容"},{"gemini","Gemini 原生"}},protocol,
      [save](const std::string &value){save("protocol",value);});
  });
  row("image_model","图片模型",model.empty()?"获取并选择图片模型":model,[this] {
    show("image_models");
    fetchImageModels();
  });
  row("image_url","API 地址",base.empty()?"沿用服务商地址 · 可单独填写":base,[this,base,save] {
    edit(base,"填写 HTTPS 接口地址，留空则沿用服务商地址",
      [save](const std::string &value){save("base_url",value);},512);
  });
  y+=flow.settingsGap;
  section("image_options","生成选项");
  row("image_shape","画幅",imageShape(shape),[this,shape,save] {
    choiceMenu("image_shape",{{"square","方图 · 1:1"},{"wide","横图 · 3:2"},{"tall","竖图 · 2:3"}},shape,
      [save](const std::string &value){save("shape",value);});
  });
  row("image_approval","生成前确认",automatic?"明确要求生图时可直接调用":"每次确认提示词和画幅",[this,automatic,save] {
    choiceMenu("image_approval",{{"ask","每次确认"},{"auto","明确要求时直接生成"}},
      automatic?"auto":"ask",[save](const std::string &value){save("automatic",value=="auto");});
  });
}

Json App::imageConnection(Json settings) {
  const auto provider=settings.value("provider",std::string());
  const auto providers=db_.query("SELECT name,base_url,api_key FROM providers WHERE id=? AND enabled=1",{provider});
  if(providers.empty())return Json::object();
  const auto &connection=providers.front();
  const auto protocol=settings.value("protocol",std::string("openai"));
  const auto base=imageApiBase(settings.value("base_url",std::string()),connection.at("base_url").get<std::string>());
  settings["protocol"]=protocol;
  settings["base_url"]=base;
  settings["api_key"]=connection.at("api_key");
  settings["provider_name"]=connection.at("name");
  return settings;
}

void App::chooseImageModel(const std::string &id) {
  auto settings=objectField(db_.settings(),ImageSettings);
  settings["model"]=id;
  db_.setting(ImageSettings,settings);
  show("image_generation");
}

void App::cancelImageModelFetch() {
  ++imageModelRequest_;
  imageModelCancel_=true;
  imageModelPending_=false;
  imageModelChoices_=Json::array();
  imageModelError_.clear();
  imageModelFilter_.clear();
}

void App::fetchImageModels() {
  if(imageModelPending_||(imageModelRunning_&&!imageModelCancel_))return;
  imageModelPending_=true;
  imageModelChoices_=Json::array();
  imageModelError_.clear();
  startImageModelFetch();
  build();
}

void App::startImageModelFetch() {
  if(!imageModelPending_||imageModelRunning_)return;
  imageModelPending_=false;
  const auto config=objectField(db_.settings(),ImageSettings);
  if(config.value("provider",std::string()).empty()) {
    imageModelError_="先返回并选择生图服务商，或手动填写模型 ID。";
    return;
  }
  if(imageModelWorker_.joinable())imageModelWorker_.join();
  imageModelCancel_=false;
  imageModelRunning_=true;
  const auto request=++imageModelRequest_;
  imageModelWorker_=std::thread([this,config,request] {
    Json result={{"request",request}};
    try {
      const auto connection=imageConnection(config);
      if(connection.empty())throw std::runtime_error("原服务商不可用，请重新选择。");
      result["models"]=fetchImageModelList(connection,imageModelCancel_);
    } catch(const std::exception &error) {
      result["error"]=redactApiError(error.what(),Json::object());
    }
    events_.push("image_models_result",std::move(result));
  });
}

void App::imageModelPickerPage() {
  pageHeader("选择图片模型");
  const bool loading=imageModelPending_||(imageModelRunning_&&!imageModelCancel_);
  auto refresh=pageAction("刷新",uiMetrics_.dp(12),uiMetrics_.touchTarget(76),[this]{fetchImageModels();});
  if(loading)lv_obj_add_state(refresh,LV_STATE_DISABLED);
  const auto model=objectField(db_.settings(),ImageSettings).value("model",std::string());
  const auto flow=uiMetrics_.form();
  const int inset=flow.inset,width=std::max(1,layout().contentWidth()-2*inset);
  const int pitch=settingsRowHeight()+flow.settingsGap;
  int y=flow.settingsTop;
  const auto row=[&](const std::string &key,const std::string &title,const std::string &detail,
                     std::function<void()> action) {
    settingsRow(key,title,detail,inset,y,width,std::move(action));
    y+=pitch;
  };
  row("image_model_manual","手动填写",model.empty()?"未列出的模型也可填写 ID":model,[this,model] {
    edit(model,"输入图片模型 ID",[this](const std::string &value){chooseImageModel(value);},128,"ZhCNPreferred",
      [this]{if(view_=="image_models")build();});
  });
  if(loading||!imageModelError_.empty()||imageModelChoices_.empty()) {
    label(pageContent_,loading?"正在从服务商获取模型…":!imageModelError_.empty()?imageModelError_:
      "服务商没有返回可供选择的模型，可手动填写模型 ID。",inset,y,width,UiFont::FormNote,theme::palette().muted);
    return;
  }
  if(imageModelChoices_.size()>12) {
    row("image_model_filter","筛选模型",imageModelFilter_.empty()?"按模型 ID 筛选":imageModelFilter_,[this] {
      edit(imageModelFilter_,"输入模型 ID 的一部分，留空显示所有结果",[this](const std::string &value) {
        imageModelFilter_=value;build();
      },128);
    });
  }
  const auto filter=foldedModelId(imageModelFilter_);
  size_t shown=0;
  for(const auto &option:imageModelChoices_) {
    const auto id=option.at("id").get<std::string>();
    if(!filter.empty()&&foldedModelId(id).find(filter)==std::string::npos)continue;
    if(shown==40) {
      label(pageContent_,"还有更多结果，可按模型 ID 筛选。",inset,y,width,UiFont::FormNote,theme::palette().muted);
      break;
    }
    ++shown;
    const std::string capability=option.at("image_hint").get<bool>()?"可能支持生图":"服务商未标明生图能力";
    row("image_model_option:"+id,id,id==model?"当前使用 · "+capability:capability,
        [this,id]{chooseImageModel(id);});
  }
  if(!shown)label(pageContent_,"没有匹配的模型，试试其他关键词，或手动填写。",inset,y,width,
    UiFont::FormNote,theme::palette().muted);
}

void App::imageProgressTick() {
  auto &controls = imageProgressControls_;
  if (!controls.card || !controls.segment || !visible_ || !inputFocused_ || view_ != "chat" ||
      modal_ || navigationOpen_ || attachments_ || imageViewer_ || keyboard_ || editor_.active)
    return;
  const auto now = ticks();
  const auto clip = readClip(controls.root);
  const bool inReader = clip.x1 <= clip.x2 && clip.y1 <= clip.y2;
  if (!inReader || screenPower_.blocked(now)) return;
  auto track = lv_obj_get_parent(controls.segment);
  if (controls.preview && textures_.count(controls.preview)) {
    imageProgress_.revealed = true;
    imageProgress_.phase = "ready";
    if (lv_obj_is_visible(controls.card)) lv_obj_fade_in(controls.preview, 150, 0);
    lv_label_set_text(controls.status, "AI 生成图片");
    lv_obj_set_hidden(track, true);
    controls.segment = nullptr;
    return;
  }
  if (controls.preview) {
    const auto error = placeholders_.find(controls.preview);
    if (error != placeholders_.end() && *lv_label_get_text(error->second)) {
      imageProgress_.phase = "preview_failed";
      lv_label_set_text(controls.status, "图片预览读取失败");
      lv_obj_set_hidden(track, true);
      controls.segment = nullptr;
      return;
    }
  }
  const char *stage = imageProgress_.phase == "downloading" ? "正在下载图片" :
                      imageProgress_.phase == "preparing" ? "正在准备图片" : "正在生成图片";
  auto caption = std::string(stage) + " · " + std::to_string((now - imageProgress_.started) / 1000) + " 秒";
  if (caption != controls.caption) {
    lv_label_set_text(controls.status, caption.c_str());
    controls.caption = std::move(caption);
  }
  if (now - controls.lastMotion >= 66 && lv_obj_is_visible(track)) {
    const auto trackClip = readClip(track);
    if (trackClip.x1 > trackClip.x2 || trackClip.y1 > trackClip.y2) return;
    controls.lastMotion = now;
    const int period = 1600;
    const int elapsed = (now - imageProgress_.started) % period;
    const int travel = std::max(0, int(lv_obj_get_width(track) - lv_obj_get_width(controls.segment)));
    lv_obj_set_x(controls.segment, travel * std::min(elapsed, period - elapsed) / (period / 2));
  }
}

Json App::imageProgressDiagnostic() const {
  const auto &controls = imageProgressControls_;
  if (!controls.status) return Json::object();
  auto bounds=[](lv_obj_t *object) -> Json {
    if (!object) return nullptr;
    lv_area_t area;
    lv_obj_get_coords(object,&area);
    return {area.x1,area.y1,area.x2,area.y2};
  };
  return {{"phase",imageProgress_.phase},{"shape",imageProgress_.shape},
    {"caption",lv_label_get_text(controls.status)},{"card",bounds(controls.card)},
    {"status",bounds(controls.status)},{"segment",bounds(controls.segment)}};
}

bool App::chatToolEvent(const Event &event) {
  const auto &data=event.data;
  if(event.type=="image_models_result") {
    imageModelRunning_=false;
    if(view_=="image_models") {
      if(data.value("request",uint64_t(0))==imageModelRequest_) {
        imageModelChoices_=data.value("models",Json::array());
        imageModelError_=data.value("error",std::string());
      }
      startImageModelFetch();
      if(!editor_.active&&!keyboard_&&!modal_)build();
    }
    return true;
  }
  if (event.type == "chat_image_progress") {
    if (generating_ && data.value("generation", -1) == networkGeneration_ &&
        data.value("session", std::string()) == session_ &&
        data.value("message", std::string()) == assistant_) {
      const auto phase = data.at("phase").get<std::string>();
      if (imageProgress_.message != assistant_ || phase == "failed" || phase == "cancelled")
        dirty_ = true;
      imageProgress_ = {assistant_, phase, data.at("shape").get<std::string>(),
                        data.at("started").get<int64_t>(), false};
    }
    return true;
  }
  if(event.type=="memory_enable_confirm") {
    if(view_=="chat_memory"&&modal_) {
      lv_obj_delete(modal_);
      db_.setting("chat_memory_notice",true);db_.setting(ChatMemoryEnabledKey,true);build();
    }
    return true;
  }
  if(event.type=="chat_image_decision") {
    if(visible_&&inputFocused_&&view_=="chat"&&data.value("generation",-1)==networkGeneration_&&imageApproval_&&
       imageApprovalModal_&&modal_==imageApprovalModal_) {
      int pending=0;
      imageApproval_->compare_exchange_strong(pending,1);
      lv_obj_delete(imageApprovalModal_);
    }
    return true;
  }
  if(event.type=="chat_image_approve") {
    const int generation=data.value("generation",-1);
    if(generation!=networkGeneration_||!generating_||!imageApproval_||*imageApproval_!=0)return true;
    if(!visible_||!inputFocused_||view_!="chat"||keyboard_||editor_.active||modal_) {
      int pending=0;imageApproval_->compare_exchange_strong(pending,-1);return true;
    }
    modal("确认生成图片",
      "服务商  "+data.value("provider",std::string())+"\n模型  "+data.value("model",std::string())+
      "\n画幅  "+imageShape(data.value("shape",std::string()))+"\n本次生成可能计费。\n\n"+
      data.value("prompt",std::string()));
    imageApprovalModal_=modal_;
    auto owner=new std::shared_ptr<std::atomic<int>>(imageApproval_);
    lv_obj_add_event_cb(modal_,[](lv_event_t *e) {
      auto pointer=static_cast<std::shared_ptr<std::atomic<int>> *>(lv_event_get_user_data(e));
      int pending=0;(*pointer)->compare_exchange_strong(pending,-1);
      delete pointer;
    },LV_EVENT_DELETE,owner);
    const int w=layout().modalWidth(),buttonWidth=uiMetrics_.dp(100),gap=uiMetrics_.dp(10);
    auto accept=button(modal_,"生成",w-2*buttonWidth-2*gap,screen_.height-uiMetrics_.dp(66),
      buttonWidth,uiMetrics_.touchTarget(),[this,generation] {
        events_.push("chat_image_decision",{{"generation",generation}});
      });
    primary(accept);chatToolConfirmation_=accept;
    return true;
  }
  if(event.type=="chat_tool_error") {
    if(data.value("generation",-1)==networkGeneration_&&generating_) {
      if(imageApprovalModal_&&modal_==imageApprovalModal_)lv_obj_delete(modal_);
      if(view_=="chat"&&visible_)replyToast(data.value("error",std::string("工具未成功")));
    }
    return true;
  }
  return false;
}
}
