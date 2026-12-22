#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>

struct SearchEngine {
  QString name;           // "My SearXNG"  как показывать в UI и в промпте
  QString urlTemplate;    // "https://searx.be/search?q={query}&format=json"
  QString method = "GET"; // "GET" или "POST"
  QString bodyTemplate;   // дл¤ POST: {"q":"{query}","count":{count}}
  QStringList headers;    // "X-Subscription-Token: {key}"
  QString apiKey;         // подставл¤етс¤ вместо {key}

  QString format = "json"; // "json" или "html"

  // ƒл¤ JSON: путь к массиву результатов и имена полей
  QString jsonResultsPath = "results";  // "results" или "web.results"
  QString jsonTitle = "title";
  QString jsonUrl = "url";
  QString jsonSnippet = "content";

  // ƒл¤ HTML: regex с именованными группами (?<url>...), (?<title>...), (?<snippet>...)
  QString htmlBlockRe;

  QString folderId;            // Yandex: идентификатор каталога Yandex Cloud
  bool base64Response = false; // true: ответ — JSON {"rawData": "<base64>"}


  QJsonObject toJson() const {
    return {
        {"name", name}, {"url", urlTemplate}, {"method", method},
        {"body", bodyTemplate}, {"headers", QJsonArray::fromStringList(headers)},
        {"key", apiKey}, {"format", format},
        {"resultsPath", jsonResultsPath}, {"title", jsonTitle},
        {"urlField", jsonUrl}, {"snippet", jsonSnippet},
        {"htmlBlockRe", htmlBlockRe},
        {"folderId", folderId},    
        {"base64", base64Response}
    };
  }

  static SearchEngine fromJson(const QJsonObject& o) {
    SearchEngine e;
    e.name = o["name"].toString();
    e.urlTemplate = o["url"].toString();
    e.method = o["method"].toString("GET");
    e.bodyTemplate = o["body"].toString();
    for (const auto& v : o["headers"].toArray()) e.headers << v.toString();
    e.apiKey = o["key"].toString();
    e.format = o["format"].toString("json");
    e.jsonResultsPath = o["resultsPath"].toString("results");
    e.jsonTitle = o["title"].toString("title");
    e.jsonUrl = o["urlField"].toString("url");
    e.jsonSnippet = o["snippet"].toString("content");
    e.htmlBlockRe = o["htmlBlockRe"].toString();
    e.folderId = o["folderId"].toString();
    e.base64Response = o["base64"].toBool();
    return e;
  }
};

// Таблица известных конфигураций - пользователь выбирает из неё и добавляет в свой список
namespace SearchPresets {
  inline QVector<SearchEngine> all() {
    QVector<SearchEngine> v;
    {   // Yandex Search API v2 (Yandex Cloud) — нужны API-ключ и folderId каталога
      SearchEngine e;
      e.name = "Yandex Search API v2";
      e.urlTemplate = "https://searchapi.api.cloud.yandex.net/v2/web/search";
      e.method = "POST";
      e.headers << "Content-Type: application/json" << "Authorization: Api-Key {key}";
      e.bodyTemplate =
        R"({"query":{"searchType":"SEARCH_TYPE_RU","queryText":"{query}"},)"
        R"("folderId":"{folderId}","responseFormat":"FORMAT_XML","pagesCount":1})";
      e.format = "xml";          // внутри rawData — XML формата yandexsearch
      e.base64Response = true;   // снаружи — JSON-конверт с Base64
      v << e;
    }
    {   // Wikipedia (ru)  часто достаточно
      SearchEngine e;
      e.name = "Wikipedia (ru)";
      e.urlTemplate = "https://ru.wikipedia.org/w/api.php?action=query&list=search&srsearch={query}&srlimit={count}&format=json";
      e.format = "json";
      e.jsonResultsPath = "query.search";
      e.jsonTitle = "title";
      e.jsonSnippet = "snippet";
      v << e;
    }
    {   // DuckDuckGo Lite Ч HTML, без ключа
      SearchEngine e;
      e.name = "DuckDuckGo Lite";
      e.urlTemplate = "https://lite.duckduckgo.com/lite/?q={query}";
      e.format = "html";
      //  используем стандартный R"(...)" без кастомных делителей
      e.htmlBlockRe = R"re(<a[^>]+class="result-link"[^>]+href="(?<url>[^"]+)"[^>]*>(?<title>.*?)</a>)re";

      v << e;
    }
    {   // SearXNG Ч любой публичный инстанс или свой
      SearchEngine e;
      e.name = "SearXNG";
      e.urlTemplate = "https://searx.be/search?q={query}&format=json";
      e.format = "json";
      e.jsonResultsPath = "results";
      v << e;
    }

    {   // Brave Search Ч нужен ключ
      SearchEngine e;
      e.name = "Brave Search";
      e.urlTemplate = "https://api.search.brave.com/res/v1/web/search?q={query}&count={count}";
      e.headers << "Accept: application/json" << "X-Subscription-Token: {key}";
      e.format = "json";
      e.jsonResultsPath = "web.results";
      e.jsonTitle = "title";
      e.jsonUrl = "url";
      e.jsonSnippet = "description";
      v << e;
    }
    {   // Tavily Ч POST, заточен под агентов
      SearchEngine e;
      e.name = "Tavily";
      e.urlTemplate = "https://api.tavily.com/search";
      e.method = "POST";
      e.headers << "Content-Type: application/json" << "Authorization: Bearer {key}";
      e.bodyTemplate = R"({"query":"{query}","max_results":{count}})";
      e.format = "json";
      e.jsonResultsPath = "results";
      e.jsonSnippet = "content";
      v << e;
    }
    return v;
  }
} // namespace SearchPresets

// Хранилище пользовательских движков
class SearchEngineStore {
public:
  static QVector<SearchEngine> load() {
    QSettings s;
    const QString raw = s.value("search/engines").toString();
    QVector<SearchEngine> out;
    if (!raw.isEmpty()) {
      const auto arr = QJsonDocument::fromJson(raw.toUtf8()).array();
      for (const auto& v : arr) out << SearchEngine::fromJson(v.toObject());
    }
    return out;
  }

  static void save(const QVector<SearchEngine>& engines) {
    QJsonArray arr;
    for (const auto& e : engines) arr.append(e.toJson());
    QSettings s;
    s.setValue("search/engines",
      QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
  }

  static int activeIndex() {
    QSettings s;
    return s.value("search/activeEngine", 0).toInt();
  }

  static void setActiveIndex(int idx) {
    QSettings s;
    s.setValue("search/activeEngine", idx);
  }
};
