#pragma once
#include "web-search.h"
#include "search-engine.h"
#include <QString>
#include <QStringList>
#include <QVector>

struct ToolDefinition {
  QString name;
  QStringList triggers; // Ключевые слова или теги, активирующие инструмент
  QString instruction;  // Инструкция, которая будет динамически добавлена в промпт
};

// read_file - статическая инструкция
const ToolDefinition kReadFileTool = {
    "read_file",
    {"<read_file>", "прочитай файл", "read file", "проанализируй файл",
     "открой файл", "читай файл", "посмотри в файле", "прочитай частями"},
    "DYNAMIC TOOL AVAILABLE: read_file(path: str, offset: int, limit: int).\n"
    "This tool reads a file in chunks. You MUST manually manage the 'offset' to read sequential parts.\n"
    "MANDATORY WORKFLOW FOR LARGE FILES:\n"
    "1. FIRST CALL: Always start with offset=0. Example: {\"name\": \"read_file\", \"arguments\": {\"path\": \"/path/to/file\", \"offset\": 0, \"limit\": 512000}}\n"
    "2. ANALYZE: After receiving the chunk, write your analysis in <think>...</think> tags.\n"
    "3. NEXT CALL: If you need more data, you MUST increment the offset by the 'limit' value from the previous call.\n"
    "   FORMULA: new_offset = previous_offset + limit\n"
    "   EXAMPLE PROGRESSION:\n"
    "   - Call 1: {\"offset\": 0, \"limit\": 512000}\n"
    "   - Call 2: {\"offset\": 512000, \"limit\": 512000}\n"
    "   - Call 3: {\"offset\": 1024000, \"limit\": 512000}\n"
    "4. STOP: If the tool returns 'Info: end of file.' or you have enough information, provide your final answer AFTER the </think> tag.\n"
    "CRITICAL RULES:\n"
    "- NEVER leave offset at 0 for subsequent calls. You will read the same chunk infinitely.\n"
    "- Stop generating text IMMEDIATELY after the </tool_call> tag. Wait for the tool result."
};


// search_web - инструкция формируется динамически
inline QString searchWebInstruction() {
  auto engines = SearchEngineStore::load();
  int idx = 0;

  QString engineNote;
  if (engines.isEmpty()) {
    engineNote = QStringLiteral(
      "No user-configured engines. Built-in fallback engines "
      "(keyless) will be tried automatically.");
  }
  else {
    const int activeIdx = SearchEngineStore::activeIndex();
    idx = (activeIdx >= 0 && activeIdx < engines.size()) ? activeIdx : 0;
    engineNote = QStringLiteral(
      "ACTIVE SEARCH ENGINE: %1. If it returns no results or fails, "
      "the system automatically retries other engines — "
      "just call the tool once.").arg(engines[idx].name);
  }

  QString base = QStringLiteral(
    "DYNAMIC TOOL AVAILABLE: search_web(query: str, max_results: int = 5).\n"
    "ACTIVE SEARCH ENGINE: %1\n"
    "MANDATORY WORKFLOW:\n"
    "1. Call EXACTLY: <tool_call>{\"name\": \"search_web\", \"arguments\": {\"query\": \"...\", \"max_results\": 5}}</tool_call>\n"
    "2. After receiving results, analyze them in <think>...</think>.\n"
    "3. If you need more info, call search_web again with refined query.\n"
    "4. Provide final answer AFTER </think>.\n"
    "CRITICAL: Stop generating immediately after </tool_call>."
  ).arg(engines[idx].name);

  return base + engineNote;
}

inline QString toolInstruction(const ToolDefinition& t) {
  return (t.name == "search_web") ? searchWebInstruction() : t.instruction;
}

const ToolDefinition kSearchWebTool = {
    "search_web",
    {"<search_web>", "найди в интернете", "поиск в web", "погугли",
     "search web", "найди информацию", "что говорит интернет"},
    "" // instruction заполняется динамически через searchWebInstruction()
};

// fetch_url - статическая инструкция
const ToolDefinition kFetchUrlTool = {
    "fetch_url",
    {"<fetch_url>", "прочитай страницу", "открой ссылку", "fetch url",
     "read page", "прочитай по ссылке", "что на этой странице"},
    "DYNAMIC TOOL AVAILABLE: fetch_url(url: str, max_chars: int = 100000).\n"
    "MANDATORY WORKFLOW:\n"
    "1. Call EXACTLY: <tool_call>{\"name\": \"fetch_url\", \"arguments\": {\"url\": \"https://...\", \"max_chars\": 100000}}</tool_call>\n"
    "2. After receiving the page content, analyze it in <think>...</think>.\n"
    "3. Provide final answer AFTER </think>.\n"
    "CRITICAL: Stop generating immediately after </tool_call>."
};

// Глобальный реестр доступных инструментов.
const QVector<ToolDefinition> kAvailableTools = { kReadFileTool, kSearchWebTool, kFetchUrlTool };
