#include "chat-model.h"
#include <QUrl>
#include <QDir>
#include <QDateTime>
#include <QImageReader>
#include <QStandardPaths>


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
    return msg.imagePath.isEmpty() ? QVariant() : QUrl::fromLocalFile(msg.imagePath);
  default:
    break;
  }
  return {};
}

QHash<int, QByteArray> ChatModel::roleNames() const {
  return {{RoleRole, "role"}, {TextRole, "text"}, {ReasoningRole, "reasoning"}, {StreamingRole, "streaming"}, {ImageRole, "image"}};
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
  QImageReader reader(srcPath);
  reader.setAutoTransform(true); // уважать EXIF-поворот с фотографий
  QImage img = reader.read();
  if (img.isNull())
    return {};

  QImage thumb = img.height() > 96
      ? img.scaledToHeight(96, Qt::SmoothTransformation)
      : img; // маленькую не растягиваем

  QDir dir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
           + "/thumbs");
  dir.mkpath(".");

  const QString out = dir.filePath(
      QStringLiteral("t%1.png").arg(QDateTime::currentMSecsSinceEpoch()));
  thumb.save(out, "PNG");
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

