#include "chat-model.h"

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
  default:
    break;
  }
  return {};
}

QHash<int, QByteArray> ChatModel::roleNames() const {
  return {{RoleRole, "role"}, {TextRole, "text"}, {ReasoningRole, "reasoning"}, {StreamingRole, "streaming"}};
}

bool ChatModel::empty() const { return m_messages.empty(); }

void ChatModel::addMessage(const QString &role, const QString &text) {
  const int row = static_cast<int>(m_messages.size());
  beginInsertRows({}, row, row);
  m_messages.push_back({role, text, QString(), false});
  endInsertRows();
  emit emptyChanged();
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

