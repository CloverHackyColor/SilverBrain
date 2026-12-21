#pragma once

#include "search-engine.h"
#include <QString>

class WebSearch {
public:
  // Выполняет поиск через указанный движок
  // Возвращает отформатированный текст для добавления в историю как "tool"
  static QString run(const SearchEngine& engine, const QString& query, int count);
  static QString runWithFallback(const QString& query, int count);
private:
  // Парсинг ответа от поискового движка
  static QString parseResponse(const SearchEngine& engine, const QByteArray& data,
    const QString& query, int maxCount);
  static QString parseBody(const SearchEngine& engine, const QByteArray& data,
    const QString& query, int maxCount);
};
