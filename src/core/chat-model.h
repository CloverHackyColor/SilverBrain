#pragma once

#include <QAbstractListModel>
#include <QString>
#include <QGuiApplication>
#include <QClipboard>
#include <vector>

// Одно сообщение чата: роль ("user"/"assistant") и текст.
// Текст ассистента при стриминге дозаполняется по мере прихода токенов.
struct ChatMessage {
  QString role;
  QString text;
  QString reasoning; // рассуждения модели (для отладки)
  QString imagePath; // превью картинки юзера (путь к файлу-миниатюре)
  int rating = 0;    // 0 = не оценивалось, 1 = «+», -1 = «−»
  bool streaming = false;
};

class ChatModel : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(bool empty READ empty NOTIFY emptyChanged)

public:
  enum Roles {
    RoleRole = Qt::UserRole + 1, // кто говорит
    TextRole,                    // текст сообщения
    ReasoningRole,
    StreamingRole,               // true, если ассистент стримит
    ImageRole,                   // превью пользовательской картинки
    RatingRole 
  };

  explicit ChatModel(QObject *parent = nullptr);

  // --- QAbstractListModel ---
  int rowCount(const QModelIndex &parent = {}) const override;
  QVariant data(const QModelIndex &index, int role) const override;
  QHash<int, QByteArray> roleNames() const override;

  bool empty() const;

  // --- QML API ---
  Q_INVOKABLE void addMessage(const QString &role, const QString &text);
  Q_INVOKABLE void setLastImage(const QString &thumbPath);      
  Q_INVOKABLE QString makeThumbnail(const QString &srcPath);    
  Q_INVOKABLE void appendToLast(const QString &piece); // для стриминга
  Q_INVOKABLE void appendReasoningToLast(const QString &piece);
  Q_INVOKABLE void clear();
  Q_INVOKABLE void copyToClipboard(const QString &text) const;
  Q_INVOKABLE void markStreaming();     // последняя assistant-реплика стримится
  Q_INVOKABLE void finishStreaming();   // генерация завершена
  Q_INVOKABLE void setRating(int row, int rating);  // рейтинг ответа
  Q_INVOKABLE int lastMessageIndex() const {
    return static_cast<int>(m_messages.size()) - 1;
  }
  Q_INVOKABLE void appendTo(int row, const QString &piece);
  Q_INVOKABLE void appendReasoningTo(int row, const QString &piece);


signals:
  void emptyChanged();

private:
  std::vector<ChatMessage> m_messages;
  void emitChangedAt(int row, int role);

};
