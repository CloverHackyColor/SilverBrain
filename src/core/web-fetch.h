#pragma once

#include <QString>

class WebFetch {
public:
  // Выполняет HTTP GET к указанному URL и извлекает текст из HTML
  // Возвращает отформатированный текст для добавления в историю как "tool"
  static QString fetch(const QString& url, int maxChars = 100000);
};
