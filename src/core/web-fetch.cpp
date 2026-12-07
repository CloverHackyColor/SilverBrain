#include "web-fetch.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QEventLoop>
#include <QTimer>
#include <QUrl>
#include <QRegularExpression>

// Удаление HTML-тегов, скриптов, стилей и декодирование entities
static QString extractTextFromHtml(const QString& html) {
  QString text = html;

  // Удаляем <script> и <style> блоки целиком
  text.remove(QRegularExpression(R"(<script[^>]*>[\s\S]*?<\/script>)",
    QRegularExpression::CaseInsensitiveOption));
  text.remove(QRegularExpression(R"(<style[^>]*>[\s\S]*?<\/style>)",
    QRegularExpression::CaseInsensitiveOption));

  // Удаляем HTML-теги
  text.remove(QRegularExpression("<[^>]*>"));

  // Декодируем HTML entities
  text.replace("&amp;", "&")
    .replace("&lt;", "<")
    .replace("&gt;", ">")
    .replace("&quot;", "\"")
    .replace("&#39;", "'")
    .replace("&nbsp;", " ")
    .replace("&mdash;", "—")
    .replace("&ndash;", "–")
    .replace("&hellip;", "…");

  // Нормализуем пробелы и переносы строк
  text = text.simplified();

  return text;
}

QString WebFetch::fetch(const QString& url, int maxChars) {
  QNetworkAccessManager nam;

  QUrl qurl(url);
  if (!qurl.isValid()) {
    return QStringLiteral("Error: invalid URL '%1'").arg(url);
  }

  QNetworkRequest req(qurl);
  req.setHeader(QNetworkRequest::UserAgentHeader, "SilverBrain/1.0");
  req.setTransferTimeout(15000);

  QNetworkReply* reply = nam.get(req);

  // Синхронное ожидание с таймаутом
  QEventLoop loop;
  QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  QTimer::singleShot(15000, &loop, &QEventLoop::quit);
  loop.exec();

  if (reply->error() != QNetworkReply::NoError) {
    QString err = reply->errorString();
    reply->deleteLater();
    return QStringLiteral("Error: fetch failed - %1").arg(err);
  }

  QByteArray data = reply->readAll();
  reply->deleteLater();

  // Определяем content-type
  QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString();

  QString text;
  if (contentType.contains("html", Qt::CaseInsensitive)) {
    text = extractTextFromHtml(QString::fromUtf8(data));
  }
  else {
    // Для text/plain, application/json и т.д. — просто читаем как есть
    text = QString::fromUtf8(data);
  }

  // Ограничиваем размер
  if (text.length() > maxChars) {
    text = text.left(maxChars) + "\n\n[... truncated at " + QString::number(maxChars) + " chars ...]";
  }

  if (text.isEmpty()) {
    return QStringLiteral("No content extracted from: %1").arg(url);
  }

  return QStringLiteral("📄 **Page content from: %1**\n\n%2").arg(url, text);
}