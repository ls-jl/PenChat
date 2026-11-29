#pragma once
#include "common.hpp"

namespace penchat {
constexpr const char *ChatMemoryKey = "chat_memory";
constexpr const char *ChatMemoryEnabledKey = "chat_memory_enabled";
bool chatMemoryEnabled(const Json &settings);
void validateChatMemory(const Json &entries);
Json chatMemoryEntries(const Json &settings);
std::string normalizeMemoryText(const std::string &text);
Json memoryMatches(const Json &entries, const std::string &query, size_t tokenBudget=800);
void changeMemory(Json &entries, const std::string &operation, const std::string &id,
                  const std::string &text, bool user, const std::string &sourceMessage={});
bool mergeMemoryChanges(Json &current, const Json &baseline, const Json &updated);
}
