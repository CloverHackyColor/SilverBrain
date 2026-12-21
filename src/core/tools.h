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
     "открой файл", "читай файл", "посмотри в файле"},
    "DYNAMIC TOOL AVAILABLE: read_file(path: str, offset: int = 0, limit: int = 512000).\n"
    "MANDATORY WORKFLOW:\n"
    "1. Call EXACTLY: <tool_call>{\"name\": \"read_file\", \"arguments\": {\"path\": \"...\", \"offset\": 0, \"limit\": 512000}}</tool_call>\n"
    "2. After receiving the chunk, write analysis in <think>...</think>.\n"
    "3. Decide if you need more data. If yes, call read_file with next offset. If no, provide final answer AFTER </think>.\n"
    "CRITICAL: Stop generating immediately after </tool_call>."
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
