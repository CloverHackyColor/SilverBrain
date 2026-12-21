#include "web-search.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QEventLoop>
#include <QTimer>
#include <QUrl>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QXmlStreamReader>

// Подстановка плейсхолдеров {query}, {count}, {key}
static QString subst(const QString& tmpl, const QString& query, int count, const QString& key) {
  QString s = tmpl;
  s.replace("{query}", QString::fromUtf8(QUrl::toPercentEncoding(query)));
  s.replace("{count}", QString::number(count));
  s.replace("{key}", key);
  return s;
}

// Для URL и заголовков: query — URL-encoded
static QString substUrl(const SearchEngine& e, const QString& tmpl,
  const QString& query, int count) {
  QString s = tmpl;
  s.replace("{query}", QString::fromUtf8(QUrl::toPercentEncoding(query)));
  s.replace("{count}", QString::number(count));
  s.replace("{key}", e.apiKey);
  s.replace("{folderId}", e.folderId);
  return s;
}

// Для тела POST: query без процент-кодирования, но с JSON-экранированием кавычек
static QString substBody(const SearchEngine& e, const QString& tmpl,
  const QString& query, int count) {
  QString q = query;
  q.replace('\\', "\\\\").replace('"', "\\\"");
  QString s = tmpl;
  s.replace("{query}", q);
  s.replace("{count}", QString::number(count));
  s.replace("{key}", e.apiKey);
  s.replace("{folderId}", e.folderId);
  return s;
}

// Навигация по JSON-пути: "web.results" → doc["web"]["results"]
static QJsonArray dig(const QJsonObject& root, const QString& path) {
  if (path.isEmpty()) return {};
  QJsonValue cur = root;
  const QStringList parts = path.split('.', Qt::SkipEmptyParts);
  for (int i = 0; i < parts.size(); ++i) {
    if (!cur.isObject()) return {};
    cur = cur.toObject()[parts[i]];
    if (i == parts.size() - 1 && cur.isArray()) return cur.toArray();
  }
  return {};
}

// Удаление HTML-тегов
static QString cleanHtml(QString s) {
  s.remove(QRegularExpression("<[^>]*>"));
  s.replace("&amp;", "&").replace("&lt;", "<").replace("&gt;", ">")
    .replace("&quot;", "\"").replace("&#39;", "'").replace("&nbsp;", " ");
  return s.simplified();
}

static QString formatResults(const QString& query, const QString& out) {
  return QStringLiteral("🔍 **Search results for: '%1'**\n\n%2").arg(query, out);
}

static QString parseYandexXml(const QByteArray& data, const QString& query, int maxCount) {
  QXmlStreamReader r(data);
  QString out;
  int n = 0;
  bool inDoc = false;
  QString url, title, snippet;

  while (!r.atEnd()) {
    r.readNext();
    if (r.isStartElement()) {
      if (r.name() == QLatin1String("doc")) {
        inDoc = true; url.clear(); title.clear(); snippet.clear();
      }
      else if (inDoc && r.name() == QLatin1String("url")) {
        url = r.readElementText().simplified();
      }
      else if (inDoc && r.name() == QLatin1String("title")) {
        title = r.readElementText().simplified();
      }
      else if (inDoc && (r.name() == QLatin1String("passage") ||
        r.name() == QLatin1String("headline"))) {
        snippet += r.readElementText().simplified() + " ";
      }
    }
    else if (r.isEndElement() && r.name() == QLatin1String("doc")) {
      inDoc = false;
      if (n < maxCount && (!title.isEmpty() || !snippet.isEmpty())) {
        out += QStringLiteral("%1. %2\n%3\n%4\n\n")
          .arg(++n).arg(title.left(100), snippet.left(300), url);
      }
    }
  }
  if (r.hasError())
    return QStringLiteral("Error: XML parse failed - %1").arg(r.errorString());
  if (out.isEmpty())
    return QStringLiteral("No results for: %1").arg(query);
  return formatResults(query, out);
}

QString WebSearch::parseResponse(const SearchEngine& engine, const QByteArray& data,
  const QString& query, int maxCount) {
  // Конверт Yandex v2: JSON {"rawData": "<base64>"} → декодируем и парсим тело
  if (engine.base64Response) {
    auto doc = QJsonDocument::fromJson(data);
    if (!doc.isObject()) return "Error: invalid JSON envelope";
    const QByteArray raw = QByteArray::fromBase64(
      doc.object()["rawData"].toString().toUtf8());
    return parseBody(engine, raw, query, maxCount);
  }
  return parseBody(engine, data, query, maxCount);
}

QString WebSearch::parseBody(const SearchEngine& engine, const QByteArray& data,
  const QString& query, int maxCount) {
  QString out;
  int n = 0;

  if (engine.format == "xml") {
    return parseYandexXml(data, query, maxCount);
  }
  else if (engine.format == "json") {
    auto doc = QJsonDocument::fromJson(data);
    if (!doc.isObject()) return "Error: invalid JSON response";

    QJsonArray items = dig(doc.object(), engine.jsonResultsPath);
    for (const auto& v : items) {
      if (n >= maxCount) break;
      auto o = v.toObject();
      QString title = o[engine.jsonTitle].toString();
      QString snippet = o[engine.jsonSnippet].toString();
      QString link = o[engine.jsonUrl].toString();

      if (title.isEmpty() && snippet.isEmpty()) continue;
      out += QStringLiteral("%1. %2\n%3\n%4\n\n")
        .arg(++n)
        .arg(cleanHtml(title).left(100),
          cleanHtml(snippet).left(300),
          link);
    }
  }
  else { // html
    QRegularExpression re(engine.htmlBlockRe,
      QRegularExpression::DotMatchesEverythingOption |
      QRegularExpression::CaseInsensitiveOption);
    auto it = re.globalMatch(QString::fromUtf8(data));
    while (it.hasNext() && n < maxCount) {
      auto m = it.next();
      QString link = m.captured("url");
      QString title = m.captured("title");

      // ИСПРАВЛЕНИЕ: просто берем значение. Если группы "snippet" нет в regex 
      // или она не совпала, Qt вернет пустую строку. Проверка isEmpty() не нужна.
      QString snippet = m.captured("snippet");

      if (title.isEmpty()) continue;

      out += QStringLiteral("%1. %2\n%3\n%4\n\n")
        .arg(++n)
        .arg(cleanHtml(title).left(100),
          cleanHtml(snippet).left(300),
          link);
    }
  }

  if (out.isEmpty()) return QStringLiteral("No results for: %1").arg(query);
  return QStringLiteral("🔍 Search results for \"%1\":\n\n%2").arg(query, out);
}

QString WebSearch::run(const SearchEngine& engine, const QString& query, int count) {
  QNetworkAccessManager nam;

  //QUrl url(subst(engine.urlTemplate, query, count, engine.apiKey));
  QUrl url(substUrl(engine, engine.urlTemplate, query, count));

  QNetworkRequest req(url);
  req.setHeader(QNetworkRequest::UserAgentHeader, "SilverBrain/1.0");
  req.setTransferTimeout(15000);

  // Добавляем кастомные заголовки
  for (const QString& h : engine.headers) {
    int c = h.indexOf(':');
    if (c > 0) {
      req.setRawHeader(h.left(c).trimmed().toUtf8(),
        substUrl(engine, h.mid(c + 1).trimmed(), query, count).toUtf8());  // было: subst(...)
    }
  }

  // Выполняем запрос (GET или POST)
  QNetworkReply* reply;
  if (engine.method.compare("POST", Qt::CaseInsensitive) == 0) {
    const QString body = substBody(engine, engine.bodyTemplate, query, count);
    reply = nam.post(req, body.toUtf8());
  }
  else {
    reply = nam.get(req);
  }

  // Синхронное ожидание с двумя таймаутами:
  // 15 с — бездействие (transferTimeout на запросе),
  // 16 с — общий бюджет на весь запрос (запасной предохранитель)
  QEventLoop loop;
  QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  QTimer::singleShot(16000, &loop, &QEventLoop::quit);
  loop.exec();

  if (!reply->isFinished())
    reply->abort();  // гарантируем finished и корректный error()

  if (reply->error() != QNetworkReply::NoError) {
    QString err = reply->errorString();
    reply->deleteLater();
    return QStringLiteral("Error: search failed - %1").arg(err);
  }

  QByteArray data = reply->readAll();
  reply->deleteLater();

  // Парсим ответ
  return parseResponse(engine, data, query, count);
}

// Неудачный результат: ошибка сети или пустая выдача.
static bool searchFailed(const QString& res) {
  return res.startsWith(QStringLiteral("Error:"))
    || res.startsWith(QStringLiteral("No results"));
}

QString WebSearch::runWithFallback(const QString& query, int count) {
  QVector<SearchEngine> engines = SearchEngineStore::load();

  // Порядок обхода: активный движок первым, дальше по списку.
  int start = 0;
  if (!engines.isEmpty()) {
    const int ai = SearchEngineStore::activeIndex();
    start = (ai >= 0 && ai < engines.size()) ? ai : 0; // невалидный индекс → первый
  }
  else {
    // Движков нет — встроенные пресеты без ключей.
    for (const auto& p : SearchPresets::all())
      if (!p.urlTemplate.contains(QStringLiteral("{key}"))
        && !p.bodyTemplate.contains(QStringLiteral("{key}"))
        && !p.headers.join(' ').contains(QStringLiteral("{key}")))
        engines.append(p);
    if (engines.isEmpty()) {
      qWarning() << "[SilverBrain] web-search: no engines and no keyless presets";
      return QStringLiteral("Error: no search engine configured. "
        "Answer from your own knowledge and mention that a search engine is not set up.");
    }
    qDebug() << "[SilverBrain] web-search: no configured engines,"
      "falling back to keyless presets:" << engines.size();
  }

  QString last;
  for (int i = 0; i < engines.size(); ++i) {
    const int idx = (start + i) % engines.size();
    qDebug() << "[SilverBrain] web-search: trying engine" << engines[idx].name;
    const QString res = run(engines[idx], query, count);
    if (!searchFailed(res))
      return res;
    qWarning() << "[SilverBrain] web-search:" << engines[idx].name
      << "failed:" << res.left(120);
    last = res;
  }

  return QStringLiteral("Error: all %1 engines returned no results or failed. "
    "Last: ").arg(engines.size()) + last.left(120);
}

