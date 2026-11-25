#pragma once
#include <lvgl/lvgl.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace penchat {
struct EmojiUnit {
  std::string text;
  int image = -1;
};
struct EmojiImage {
  std::vector<uint8_t> pixels;
  lv_image_dsc_t descriptor{};
};
struct EmojiGroup {
  std::string title;
  std::vector<std::string> items;
};
void initializeEmoji(const std::string &directory);
const std::vector<EmojiGroup> &emojiKeyboard();
std::vector<EmojiUnit> emojiUnits(const std::string &text, bool enabled);
std::shared_ptr<const EmojiImage> emojiImage(int index, int size);
int emojiIndex(const std::string &sequence);
std::string emojiEditorText(const std::string &text);
int emojiGlyphIndex(uint32_t codepoint);
constexpr uint32_t emojiContinuation = 0xf1000;
}
