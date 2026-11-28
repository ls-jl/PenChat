#include "app.hpp"
#include "chat_memory.hpp"
#include "generated_image.hpp"
#include "theme.hpp"

namespace penchat {
namespace {
constexpr const char *MemoryEnabled = "chat_memory_enabled";
constexpr const char *ImageSettings = "image_generation";
std::string imageShape(const std::string &shape) {
  return shape=="wide"?"横图":shape=="tall"?"竖图":"方图";
}
}

void App::chatMemoryPage() {
  pageHeader("跨会话记忆");
  const auto settings=db_.settings();
  const bool enabled=settings.value(MemoryEnabled,false);
  const int inset=uiMetrics_.dp(12),width=layout().contentWidth()-2*inset;
  const int pitch=settingsRowHeight()+uiMetrics_.dp(8);
  int y=uiMetrics_.dp(8);
  settingsRow("memory_enabled","跨会话记忆",enabled?"聊天模型可读取和管理":"已关闭 · 已存记忆仍可管理",
    inset,y,width,[this,enabled] {
      if(enabled) {db_.setting(MemoryEnabled,false);build();return;}
      const auto config=db_.settings();
      if(config.value("chat_memory_notice",false)) {db_.setting(MemoryEnabled,true);build();return;}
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
  pageHeader("文生图");
  auto config=db_.settings().value(ImageSettings,Json::object());
  if(!config.is_object())config=Json::object();
  const auto id=config.value("provider",std::string());
  const auto providers=db_.query("SELECT id,name,base_url FROM providers WHERE enabled=1 ORDER BY created_at");
  std::string providerName="未选择";
  std::vector<std::pair<std::string,std::string>> choices{{"","取消配置"}};
  for(const auto &provider:providers) {
    choices.emplace_back(provider.at("id").get<std::string>(),provider.at("name").get<std::string>());
    if(provider.at("id")==id)providerName=provider.at("name").get<std::string>();
  }
  const int inset=uiMetrics_.dp(12), width=layout().contentWidth()-2*inset;
  const int pitch=settingsRowHeight()+uiMetrics_.dp(8);
  int y=uiMetrics_.dp(8);
  const auto save=[this,config](const std::string &key,const Json &value) {
    auto next=config;next[key]=value;db_.setting(ImageSettings,next);build();
  };
  const auto row=[&](const std::string &key,const std::string &title,const std::string &detail,std::function<void()> fn) {
    settingsRow(key,title,detail,inset,y,width,std::move(fn));y+=pitch;
  };
  row("image_provider","生图服务商",providerName,[this,choices,id,save] {
    choiceMenu("image_provider",choices,id,[save](const std::string &value){save("provider",value);});
  });
  const auto protocol=config.value("protocol",std::string("openai"));
  row("image_protocol","接口",protocol=="gemini"?"Gemini 原生":"OpenAI 兼容",[this,protocol,save] {
    choiceMenu("image_protocol",{{"openai","OpenAI 兼容"},{"gemini","Gemini 原生"}},protocol,
      [save](const std::string &value){save("protocol",value);});
  });
  const auto model=config.value("model",std::string());
  row("image_model","图片模型",model.empty()?"填写服务商提供的模型名称":model,[this,model,save] {
    edit(model,"图片模型名称",[save](const std::string &value){save("model",value);},128);
  });
  const auto base=config.value("base_url",std::string());
  row("image_url","生图 Base URL",base.empty()?"沿用服务商地址":base,[this,base,save] {
    edit(base,"留空则使用服务商的 Base URL",[save](const std::string &value){save("base_url",value);},512);
  });
  const auto shape=config.value("shape",std::string("square"));
  row("image_shape","画幅",imageShape(shape),[this,shape,save] {
    choiceMenu("image_shape",{{"square","方图"},{"wide","横图"},{"tall","竖图"}},shape,
      [save](const std::string &value){save("shape",value);});
  });
  const bool automatic=config.value("automatic",false);
  row("image_approval","调用确认",automatic?"允许模型直接生成":"每次确认提示词",[this,automatic,save] {
    choiceMenu("image_approval",{{"ask","每次确认提示词"},{"auto","允许模型直接生成"}},
      automatic?"auto":"ask",[save](const std::string &value){save("automatic",value=="auto");});
  });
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
      db_.setting("chat_memory_notice",true);db_.setting(MemoryEnabled,true);build();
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
