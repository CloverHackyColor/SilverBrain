#include "chat-model.h"
#include <QUrl>
#include <QDir>
#include <QDateTime>
#include <QImageReader>
#include <QStandardPaths>
#include <QDebug>


ChatModel::ChatModel(QObject *parent) : QAbstractListModel(parent) {}

int ChatModel::rowCount(const QModelIndex &parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_messages.size());
}

QVariant ChatModel::data(const QModelIndex &index, int role) const {
  if (!hasIndex(index.row(), 0, QModelIndex()))
    return {};

  const ChatMessage &msg = m_messages[index.row()];
  switch (role) {
  case RoleRole:
    return msg.role;
  case TextRole:
    return msg.text;
  case ReasoningRole:
    return msg.reasoning;
  case StreamingRole :
    return msg.streaming;
  case ImageRole:
    // QML-Image ждёт URL, а не голый путь
    //qDebug() << "[ImageRole] row" << index.row() << "->" << msg.imagePath;
    return msg.imagePath.isEmpty() ? QVariant() : QUrl::fromLocalFile(msg.imagePath);
  case RatingRole:
    return msg.rating;
  default:
    break;
  }
  return {};
}

QHash<int, QByteArray> ChatModel::roleNames() const {
  return {{RoleRole, "role"}, {TextRole, "text"}, {ReasoningRole, "reasoning"}, {StreamingRole, "streaming"}, {ImageRole, "image"}, { RatingRole, "rating" } };
}

bool ChatModel::empty() const { return m_messages.empty(); }

void ChatModel::addMessage(const QString &role, const QString &text) {
  const int row = static_cast<int>(m_messages.size());
  beginInsertRows({}, row, row);
  m_messages.push_back({role, text, QString(), QString(), false});
  endInsertRows();
  emit emptyChanged();
}

void ChatModel::setLastImage(const QString &thumbPath) {
  if (m_messages.empty())
    return;
  m_messages.back().imagePath = thumbPath;
  emitChangedAt(static_cast<int>(m_messages.size()) - 1, ImageRole);
}

QString ChatModel::makeThumbnail(const QString &srcPath) {
  qDebug() << "[thumb] exists:" << QFile::exists(srcPath) << srcPath;
  QImageReader reader(srcPath);
  reader.setAutoTransform(true); // уважать EXIF-поворот с фотографий
  QImage img = reader.read();
  if (img.isNull()) {
    qWarning() << "Cannot read image for thumbnail:" << srcPath
    << reader.errorString();
    return {};
  }
  qDebug() << "[thumb] image read successfully:" << srcPath;
  QImage thumb = img.height() > 96
      ? img.scaledToHeight(96, Qt::SmoothTransformation)
      : img; // маленькую не растягиваем

  const QString appDataPath =
    QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  if (appDataPath.isEmpty()) {
    qWarning() << "AppDataLocation is empty";
    return {};
  }

  const QString thumbsPath = QDir(appDataPath).filePath(QStringLiteral("thumbs"));
  if (!QDir().mkpath(thumbsPath)) {
    qWarning() << "Cannot create thumbnails directory:" << thumbsPath;
    return {};
  }

  QDir dir(thumbsPath);
  const QString out = dir.filePath(
    QStringLiteral("t%1.png").arg(QDateTime::currentMSecsSinceEpoch()));

  if (!thumb.save(out, "PNG")) {
    qWarning() << "Cannot save thumbnail:" << out;
    return {};
  }
  return out;
}

void ChatModel::appendToLast(const QString &piece) {
  if (m_messages.empty())
    return;

  m_messages.back().text += piece;
  emitChangedAt(static_cast<int>(m_messages.size()) - 1, TextRole);
}

void ChatModel::appendReasoningToLast(const QString &piece) {
  if (m_messages.empty())
    return;

  m_messages.back().reasoning += piece;
  emitChangedAt(static_cast<int>(m_messages.size()) - 1, ReasoningRole);
}

void ChatModel::appendTo(int row, const QString &piece) {
  if (row < 0 || row >= static_cast<int>(m_messages.size()))
    return;
  m_messages[row].text += piece;
  emitChangedAt(row, TextRole);
}

void ChatModel::appendReasoningTo(int row, const QString &piece) {
  if (row < 0 || row >= static_cast<int>(m_messages.size()))
    return;
  m_messages[row].reasoning += piece;
  emitChangedAt(row, ReasoningRole);
}


void ChatModel::clear() {
  beginResetModel();
  m_messages.clear();
  endResetModel();
  emit emptyChanged();
}

void ChatModel::copyToClipboard(const QString &text) const {
  if (QClipboard *cb = QGuiApplication::clipboard())
    cb->setText(text);
}

void ChatModel::markStreaming() {
  if (m_messages.empty() || m_messages.back().role != "assistant")
    return;
  m_messages.back().streaming = true;
  emitChangedAt(static_cast<int>(m_messages.size()) - 1, StreamingRole);
}

void ChatModel::finishStreaming() {
  for (int i = static_cast<int>(m_messages.size()) - 1; i >= 0; --i) {
    if (m_messages[i].streaming) {
      m_messages[i].streaming = false;
      emitChangedAt(i, StreamingRole);
      return;
    }
  }
}

void ChatModel::emitChangedAt(int row, int role) {
  const QModelIndex idx = index(row);
  emit dataChanged(idx, idx, {role});
}

void ChatModel::setRating(int row, int rating)
{
    if (row < 0 || row >= rowCount())
        return;
    auto &msg = m_messages[row];
    int newVal = (msg.rating == rating) ? 0 : rating; // повторный клик снимает оценку
    if (msg.rating == newVal)
        return;
    msg.rating = newVal;
    emit dataChanged(index(row), index(row), { RatingRole });
}