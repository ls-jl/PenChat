#include "editor.hpp"
#include "emoji.hpp"
#include "markdown.hpp"
#include "theme.hpp"
#include <cassert>
using namespace penchat;

int main(int argc, char **argv) {
  assert(argc==4);
  initializeEmoji(argv[3]);
  RichText rich(argv[1],argv[2]);
  const std::string emoji=u8"🙂 👍🏽 ❤️ 👨‍👩‍👧 🇨🇳 1️⃣";
  auto document=parseMarkdown(u8"中文 "+emoji);
  const auto &block=document.blocks.at(0);
  const auto layout=rich.layout(block,96,21,true);
  int icons=0;
  const auto raw=blockPlainText(block);
  for(const auto &hit:layout.textHits) {
    if(!hit.atomic)continue;
    const auto segment=raw.substr(hit.begin,hit.end-hit.begin);
    assert(emojiIndex(segment)>=0);
    assert(editBoundaries(segment).size()==2);
    ++icons;
  }
  assert(icons==6);
  for(const auto mode:{theme::Mode::Dark,theme::Mode::Light}) {
    theme::setMode(mode);
    const auto bitmap=rich.paint(block,96,0,layout.height,21);
    size_t colorful=0;
    for(size_t i=0;i<bitmap.pixels.size();i+=4)
      if(bitmap.pixels[i+3]>180 && bitmap.pixels[i+2]>bitmap.pixels[i]+25)++colorful;
    assert(colorful>100);
  }
  const auto explicitText=emojiUnits(u8"☀︎",true);
  assert(std::none_of(explicitText.begin(),explicitText.end(),[](const EmojiUnit &part){return part.image>=0;}));
  assert(emojiIndex(u8"👍🏽")==emojiIndex(u8"👍"));
  for(const auto &unit:emojiUnits(emoji,true)) {
    if(unit.image<0)continue;
    const auto visual=emojiEditorText(unit.text);
    assert(editLength(visual)==editLength(unit.text));
    EditorState editor;
    assert(editor.insert("a"+unit.text));
    editor.erase();
    assert(editor.text=="a");
  }
  auto streamed=parseMarkdown(u8"输入 **1️",true);
  assert(!streamed.blocks.empty());
  const auto completed=parseMarkdown(u8"输入 **1️⃣**",true);
  const auto completeLayout=rich.layout(completed.blocks.at(0),200,21,true);
  assert(std::any_of(completeLayout.textHits.begin(),completeLayout.textHits.end(),
                     [](const RichLayout::TextHit &hit){return hit.atomic;}));
}
