#include "emoji.hpp"
#include "common.hpp"
#include "editor.hpp"
#include <cairo.h>
#include "stb_image.h"
#include <cstring>
#include <fcntl.h>
#include <list>
#include <sys/stat.h>
#include <unordered_map>
#include <unistd.h>

namespace penchat {
namespace {
constexpr uint32_t glyphBase = 0xf0000;
struct Entry { size_t offset, bytes; };
struct Catalog {
  std::unordered_map<std::string,int> aliases;
  std::vector<Entry> entries;
  std::vector<EmojiGroup> keyboard;
  int fd = -1;
  ~Catalog() { if(fd >= 0) close(fd); }
};
std::unique_ptr<Catalog> catalog;
using CacheKey = std::pair<int,int>;
std::list<std::pair<CacheKey,std::shared_ptr<const EmojiImage>>> bitmapCache;
size_t cacheBytes = 0;

std::shared_ptr<const EmojiImage> decode(const Entry &entry, int size) {
  std::vector<unsigned char> png(entry.bytes);
  size_t read = 0;
  while (read < png.size()) {
    const auto count = pread(catalog->fd,png.data()+read,png.size()-read,entry.offset+read);
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) return {};
    read += static_cast<size_t>(count);
  }
  if (png.size() < 24 || std::memcmp(png.data(), "\211PNG\r\n\032\n", 8)) return {};
  const auto dimension = [&](size_t at) {
    return (uint32_t(png[at])<<24)|(uint32_t(png[at+1])<<16)|(uint32_t(png[at+2])<<8)|png[at+3];
  };
  const auto width = dimension(16), height = dimension(20);
  if (!width || !height || width > 128 || height > 128) return {};
  int decodedWidth=0,decodedHeight=0,components=0;
  std::unique_ptr<stbi_uc,decltype(&stbi_image_free)> rgba(
      stbi_load_from_memory(png.data(),int(png.size()),&decodedWidth,&decodedHeight,&components,4),stbi_image_free);
  if(!rgba || decodedWidth!=int(width) || decodedHeight!=int(height))return {};
  std::vector<uint8_t> argb(size_t(width)*height*4);
  for(size_t i=0;i<argb.size();i+=4) {
    const auto alpha=rgba.get()[i+3];
    argb[i]=uint8_t((rgba.get()[i+2]*alpha+127)/255);
    argb[i+1]=uint8_t((rgba.get()[i+1]*alpha+127)/255);
    argb[i+2]=uint8_t((rgba.get()[i]*alpha+127)/255);
    argb[i+3]=alpha;
  }
  using Surface = std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)>;
  Surface source(cairo_image_surface_create_for_data(argb.data(),CAIRO_FORMAT_ARGB32,width,height,width*4),
                 cairo_surface_destroy);
  if(cairo_surface_status(source.get())!=CAIRO_STATUS_SUCCESS)return {};
  auto image = std::make_shared<EmojiImage>();
  image->pixels.resize(size_t(size)*size*4);
  Surface target(cairo_image_surface_create_for_data(image->pixels.data(),CAIRO_FORMAT_ARGB32,size,size,size*4),cairo_surface_destroy);
  std::unique_ptr<cairo_t,decltype(&cairo_destroy)> draw(cairo_create(target.get()),cairo_destroy);
  const auto scale = double(size)/std::max(width,height);
  cairo_translate(draw.get(),(size-width*scale)/2,(size-height*scale)/2);
  cairo_scale(draw.get(),scale,scale);
  cairo_set_source_surface(draw.get(),source.get(),0,0);
  cairo_paint(draw.get());
  cairo_surface_flush(target.get());
  auto &descriptor = image->descriptor;
  descriptor.header.magic = LV_IMAGE_HEADER_MAGIC;
  descriptor.header.cf = LV_COLOR_FORMAT_ARGB8888;
  descriptor.header.flags = LV_IMAGE_FLAGS_PREMULTIPLIED;
  descriptor.header.w = descriptor.header.h = size;
  descriptor.header.stride = size*4;
  descriptor.data = image->pixels.data();
  descriptor.data_size = image->pixels.size();
  return image;
}
}

void initializeEmoji(const std::string &directory) {
  try {
    auto next = std::unique_ptr<Catalog>(new Catalog);
    const auto index = Json::parse(fileText(join(directory,"index.json"),512*1024));
    next->fd = open(join(directory,"pixels.dat").c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    struct stat st{};
    if(next->fd < 0 || fstat(next->fd,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size>16*1024*1024) return;
    const auto length = static_cast<size_t>(st.st_size);
    for (const auto &row : index.at("entries")) {
      Entry entry{row.at(0).get<size_t>(),row.at(1).get<size_t>()};
      if (entry.offset > length || !entry.bytes || entry.bytes > 64*1024 ||
          entry.bytes > length-entry.offset || next->entries.size() >= emojiContinuation-glyphBase) return;
      next->entries.push_back(entry);
    }
    const auto &aliases = index.at("aliases");
    for (auto i=aliases.begin(); i!=aliases.end(); ++i) {
      const auto id=i.value().get<size_t>();
      if(i.key().empty() || i.key().size()>128 || id>=next->entries.size()) return;
      next->aliases.emplace(i.key(),static_cast<int>(id));
    }
    for (const auto &group : index.at("keyboard")) {
      auto items=group.at(1).get<std::vector<std::string>>();
      if(items.empty()||items.size()>48||next->keyboard.size()>=8) return;
      for(const auto &item:items)if(!next->aliases.count(item))return;
      next->keyboard.push_back({group.at(0).get<std::string>(),std::move(items)});
    }
    catalog = std::move(next);
    bitmapCache.clear();
    cacheBytes=0;
  } catch (const std::exception &) {
    // Missing optional resources leave the existing text renderer available.
  }
}

const std::vector<EmojiGroup> &emojiKeyboard() {
  static const std::vector<EmojiGroup> empty;
  return catalog ? catalog->keyboard : empty;
}

int emojiIndex(const std::string &sequence) {
  if (!catalog) return -1;
  const auto found = catalog->aliases.find(sequence);
  return found == catalog->aliases.end() ? -1 : found->second;
}

std::vector<EmojiUnit> emojiUnits(const std::string &text, bool enabled) {
  std::vector<EmojiUnit> out;
  const auto split = [&out](const std::string &part) {
    for (auto &character:characters(part))out.push_back({std::move(character),-1});
  };
  if (!enabled || !catalog || std::none_of(text.begin(),text.end(),[](unsigned char ch){return ch>=128;})) {
    split(text);
    return out;
  }
  const auto boundaries = editBoundaries(text);
  size_t start = 0;
  for (size_t i=1;i<boundaries.size();++i) {
    auto end=start;
    for(size_t remaining=boundaries[i]-boundaries[i-1];remaining&&end<text.size();--remaining) {
      ++end;
      while(end<text.size()&&(static_cast<unsigned char>(text[end])&192)==128)++end;
    }
    auto sequence = text.substr(start,end-start);
    const auto image = emojiIndex(sequence);
    if (image>=0) out.push_back({std::move(sequence),image});
    else split(sequence);
    start=end;
  }
  return out;
}

std::shared_ptr<const EmojiImage> emojiImage(int index, int size) {
  if (!catalog || index < 0 || size_t(index)>=catalog->entries.size() || size<1 || size>128) return {};
  const CacheKey key{index,size};
  for (auto i=bitmapCache.begin();i!=bitmapCache.end();++i) {
    if (i->first==key) {
      bitmapCache.splice(bitmapCache.begin(),bitmapCache,i);
      return bitmapCache.front().second;
    }
  }
  auto image = decode(catalog->entries[index],size);
  if (!image) return {};
  cacheBytes+=image->pixels.size();
  bitmapCache.push_front({key,image});
  while(cacheBytes>2*1024*1024 || bitmapCache.size()>160) {
    cacheBytes-=bitmapCache.back().second->pixels.size();
    bitmapCache.pop_back();
  }
  return image;
}

std::string emojiEditorText(const std::string &text) {
  if(!catalog||std::none_of(text.begin(),text.end(),[](unsigned char ch){return ch>=128;}))return text;
  std::string out;
  out.reserve(text.size());
  for(const auto &unit:emojiUnits(text,true)) {
    if(unit.image<0){out+=unit.text;continue;}
    out+=utf8(glyphBase+unit.image);
    for(size_t i=1,count=editLength(unit.text);i<count;++i)out+=utf8(emojiContinuation);
  }
  return out;
}

int emojiGlyphIndex(uint32_t cp) {
  return catalog && cp>=glyphBase && cp-glyphBase<catalog->entries.size()
      ? static_cast<int>(cp-glyphBase) : -1;
}
}
