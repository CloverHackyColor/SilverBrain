#pragma once
#include <QtCore>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QSettings>
#include <QStandardPaths>
#include <QString>
#include <QThread>
#include <QTimer>
#include <QVariantList>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "llama.h" // достаточно одного include: таргет llama сам экспортирует
// нужные include-директории через target_include_directories
#include "common.h"
#include "mtmd-helper.h"
#include "mtmd.h"
#include "sampling.h"
#include "speculative.h"

struct HistMsg {
  std::string role;
  std::string text;
  int rating = 0; // 0 = не оценено, 1 = «+», -1 = «−»
  int seq = 0;

  HistMsg() = default;
  // rating и seq по умолчанию — старые двухаргументные вызовы продолжают работать
  HistMsg(std::string r, std::string t, int rt = 0, int sq = 0)
    : role(std::move(r)), text(std::move(t)), rating(rt), seq(sq) {
  }
};

// ---------------------------------------------------------------------------
// Worker — живёт в отдельном QThread и держит ВСЁ состояние llama.cpp.
// Никакого прямого доступа к нему из QML: только слоты и сигналы.
// ---------------------------------------------------------------------------
class LlamaWorker : public QObject {
  Q_OBJECT
public:
  ~LlamaWorker() override;
  std::atomic<bool> stopRequested{false};

public slots:
  Q_INVOKABLE void clearHistory();
  Q_INVOKABLE void unload(); 
  Q_INVOKABLE void compactHistory(); 

  bool saveHistory(const QString &path);
  bool loadHistory(const QString &path);

  bool load(const QString &modelPath, QString mmprojPath, int nCtx, int nGpuLayers);
  void generateAsync(const QString &prompt, const QString &imagePath,
                     bool isContinuation,
                     float temperature, float repeatPenalty,
                     float presencePenalty, float frequencyPenalty);
  
  void setSpeculationMode(int mode);   // 0 = off, 1 = MTP, 2 = ngram-simple     
  void appendToolResult(const QString &toolName, const QString &result);
 // void generateFromHistory(); // Для возобновления без нового пользовательского промпта     
  bool checkForToolCall(const std::string &text, QString &name, QString &args);    
  bool tryParseToolCall(const QString &jsonStr, QString &name, QString &args);

signals:
  void modelLoaded(bool ok, const QString &error);
  void modelUnloaded();
  void tokenReceived(const QString &piece); // стриминг по токенам
  void reasoningReceived(const QString &piece);
  void generationFinished(const QString &fullText);
  void generationError(const QString &message);
  void loadProgress(float progress);
  void promptProgress(int percent); // 0..100 — обработка промпта
  void genSpeed(double tokensPerSec); // ток/с в реальном времени
  void contextFree(int cellsLeft); // свободные ячейки KV-кэша
  void statsAppended(const QString &line); // строка статистики хода
  void historySaved(bool ok);
  void historyRestored(const QVariantList &messages);
  void historyLoaded(bool ok);
  void tokensGenerated(int count);
  void mtpAvailableChanged(bool available);
  //void mtpEnabledChanged(bool enabled);
  void specModeActiveChanged(int mode); // фактически активный режим после применения
  void specRequestedChanged(int mode);  // выбранный режим (в т.ч. авто-выбор при загрузке)
  void toolCallRequested(const QString &name, const QString &argumentsJson);
  //void imageReceived(const QString &originalPath);
  void generationStarted();
  void liveStats(int generated, double tokensPerSec, int freeContext);

private:
  bool ensureLoaded();
  static constexpr bool kDebugTokens = true;
  QElapsedTimer m_genClock;      // с начала генерации
  QElapsedTimer m_statsClock;    // троттлинг обновлений
  int m_decodedTotal = 0;
  int m_lastStatsBucket = -1;

  std::string buildPrompt() const;

  QVariantList historyToVariant() const;

  // --- Новые вспомогательные методы для рефакторинга generateAsync ---
  bool
  processImagePrompt(const QString &imagePath, const std::string &userText,
                     int32_t nCtx, llama_pos &nextPos, int32_t &nPromptTokens,
                     double &promptSec,
                     const std::chrono::steady_clock::time_point &promptStart,
                     mtmd_bitmap *&bmp,
                     llama_tokens *prompt_tokens = nullptr,
                     llama_token *id_last = nullptr);
  bool
  processTextPrompt(const std::string &userText, int32_t nCtx,
                    llama_pos &nextPos, int32_t &nPromptTokens,
                    double &promptSec,
                    const std::chrono::steady_clock::time_point &promptStart,
                    llama_tokens *specPrompt = nullptr,
                    llama_token *specLast = nullptr);

  // Обрабатывает один принятый токен (декодирование, UTF-8, stripChannels).
  // Возвращает true, если достигнут EOG и генерацию нужно остановить.
  bool handleAcceptedToken(llama_token tok, std::string &full,
                           std::string &pending, int &nGen);
                           
  bool decodeTokens(llama_context *ctx, const llama_token *tokens, int32_t n,
                  llama_pos firstPos);

  bool tryParseGemmaToolCall(const QString &text, QString &name, QString &args);                

  QString stripChannels(const QString &incoming); 

  // Эмитит сигналы статистики каждые 16 токенов
  void
  emitGenerationStats(int nGen,
                      const std::chrono::steady_clock::time_point &genStart);

  // Финальная сборка ответа, обновление истории и отправка сигналов завершения
  void
  finalizeGeneration(std::string &full, std::string &pending, int nGen,
                     const std::chrono::steady_clock::time_point &genStart,
                    bool isSegment);          // true = будет автопродолжение                

  std::string m_segmentBuffer;   // накопленный текст текущего (склеенного) ответа
  llama_model *model = nullptr;
  llama_context *context = nullptr;
  common_sampler *sampler = nullptr;
  const llama_vocab *vocab = nullptr;
  mtmd_context *mctx = nullptr;

  QString currentModelPath;
  QString currentMmprojPath;
 

  std::string channelHold;
  bool insideChannel = false;
  std::string channelParseHold;
  bool inGemmaChannel = false;

  // Память диалога: пары (роль, текст, оценка). Именно это позволяет модели
  // «помнить» предыдущие ходы, а не начинать каждый ответ с нуля.
  //std::vector<std::pair<std::string, std::string>> history; // role, content


  std::vector<HistMsg> history;

  // Лимит генерации за один ход и запас под ответ в контексте.
  static constexpr int kMaxNewTokens = 2048;
  static constexpr int kCtxReserve = 8;

  bool think = false; // Флаг, что модель «думает», этот текст должен
                      // отправляться в reasoning

  void emitDecoded(const QString &raw, std::string &full);   
  QString m_rawAccum; // сырой накопитель декодированного текста    
  llama_token m_thinkOpenToken = -1;
  llama_token m_thinkCloseToken = -1;           

  // Спекулятивная декодировка: хранит состояние между вызовами generateAsync()
  struct common_speculative *spec = nullptr;
  common_speculative_init_result_ptr spec_init;

  // Состояние, нужное для повторной инициализации без перечитывания GGUF
  enum class SpecMode : int {
     Off = 0,
      Mtp = 1,
      NgramSimple = 2,      
      NgramMap = 3,
      NgramCache = 4
    };
  
    // Один и тот же метод теперь обслуживает оба режима
  void initSpeculative(SpecMode mode, const QString &mtpPath);
  SpecMode m_requestedMode = SpecMode::Off; // выбранный в UI режим
  SpecMode m_activeMode    = SpecMode::Off; // что реально создано
  bool m_hasBuiltInMTP = false;
  QString m_mtpDraftPath;  
  QString m_plePath;

  std::set<llama_token> m_stopTokens;
  bool m_gpuEnabled = false;

  int  m_totalTokens = 0;
  std::chrono::steady_clock::time_point m_chainStart{};
  bool toolCallEmitted = false;  // защита от двойного вызова
};

// ---------------------------------------------------------------------------
// LlamaEngine — фасад для QML. Живёт в главном потоке, всю тяжёлую работу
// перекидывает в worker через queued-сигналы.
// ---------------------------------------------------------------------------
class LlamaEngine : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
  Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
  Q_PROPERTY(qreal loadProgress READ loadProgress NOTIFY loadProgressChanged)
  Q_PROPERTY(int contextSize READ contextSize WRITE setContextSize NOTIFY
                 contextSizeChanged)
  Q_PROPERTY(qreal temperature READ temperature WRITE setTemperature NOTIFY
                 temperatureChanged)
  Q_PROPERTY(qreal repeatPenalty READ repeatPenalty WRITE setRepeatPenalty
                 NOTIFY repeatPenaltyChanged)
  Q_PROPERTY(qreal presencePenalty READ presencePenalty WRITE setPresencePenalty
                 NOTIFY presencePenaltyChanged)
  Q_PROPERTY(qreal frequencyPenalty READ frequencyPenalty WRITE
                 setFrequencyPenalty NOTIFY frequencyPenaltyChanged)
  Q_PROPERTY(QString mmprojPath READ mmprojPath WRITE setMmprojPath NOTIFY
                 mmprojPathChanged)
  Q_PROPERTY(QString imagePath READ imagePath WRITE setImagePath NOTIFY
                 imagePathChanged)
  
  Q_PROPERTY(bool mtpAvailable READ mtpAvailable NOTIFY mtpAvailableChanged)
  //Q_PROPERTY(bool mtpEnabled READ mtpEnabled NOTIFY mtpEnabledChanged)     
  Q_PROPERTY(int speculationMode READ speculationMode WRITE setSpeculationMode
               NOTIFY speculationModeChanged)
  Q_PROPERTY(int specActive READ specActive NOTIFY specActiveChanged)      
  Q_PROPERTY(int nGpuLayers READ nGpuLayers WRITE setNGpuLayers NOTIFY nGpuLayersChanged)
    

public:
  explicit LlamaEngine(QObject *parent = nullptr);
  ~LlamaEngine() override;

  Q_INVOKABLE void loadModel(const QString &modelPath,
                             const QString &mmprojPath = "");
  Q_INVOKABLE void generateAsync(const QString &prompt, bool isContinuation);
  Q_INVOKABLE void clearHistory();
  Q_INVOKABLE void stopGeneration();
  Q_INVOKABLE QString readFile(const QString &path);
  Q_INVOKABLE void saveHistoryAs(const QUrl &url);
  Q_INVOKABLE void loadHistoryFrom(const QUrl &url);
  Q_INVOKABLE void setSpeculationMode(int mode);
  Q_INVOKABLE void reloadModel();


  bool busy() const { return m_busy; }
  bool loading() const { return m_loading; }
  qreal loadProgress() const { return m_loadProgress; }
  int contextSize() const { return m_contextSize; }
  qreal temperature() const { return m_temperature; }
  qreal repeatPenalty() const { return m_repeatPenalty; }
  qreal presencePenalty() const { return m_presencePenalty; }
  qreal frequencyPenalty() const { return m_frequencyPenalty; }
  QString mmprojPath() const { return m_mmprojPath; }
  QString imagePath() const { return m_imagePath; }

      // Есть ли в загруженном GGUF MTP-голова (напр. qwen35.nextn_count)
  bool mtpAvailable() const { return m_mtpAvailable; }
  // Включён ли MTP-режим прямо сейчас
  //bool mtpEnabled()  const { return m_mtpEnabled; }
  int speculationMode() const { return m_speculationMode; }
  int specActive() const { return m_specActive; }
 
  int nGpuLayers() const { return m_nGpuLayers; }
  void setNGpuLayers(int layers);

  void setContextSize(int v) {
    if (v == m_contextSize)
        return;
    if (m_busy || m_loading)     // нельзя во время генерации/загрузки
        return;

    m_contextSize = v;
    emit contextSizeChanged();
    // Применится при следующей загрузке — т.е. по кнопке Reload model
  }
  void setTemperature(qreal v) {
    if (v != m_temperature) {
      m_temperature = v;
      emit temperatureChanged();
    }
  }
  void setRepeatPenalty(qreal v) {
    if (v != m_repeatPenalty) {
      m_repeatPenalty = v;
      emit repeatPenaltyChanged();
    }
  }
  void setPresencePenalty(qreal v) {
    if (v != m_presencePenalty) {
      m_presencePenalty = v;
      emit presencePenaltyChanged();
    }
  }
  void setFrequencyPenalty(qreal v) {
    if (v != m_frequencyPenalty) {
      m_frequencyPenalty = v;
      emit frequencyPenaltyChanged();
    }
  }
  void setMmprojPath(const QString &v) {
    if (v != m_mmprojPath) {
      m_mmprojPath = v;
      emit mmprojPathChanged();
    }
  }
  void setImagePath(const QString &v) {
    if (v != m_imagePath) {
      m_imagePath = v;
      emit imagePathChanged();
    }
  }

signals:
  // Публичные сигналы для QML (просто ретрансляция сигналов worker'а)
  void modelLoaded(bool ok, const QString &error);
  void modelUnloaded();
  void tokenReceived(const QString &piece);
  void reasoningReceived(const QString &piece);
  void addAssistantBubble();
  void generationFinished(const QString &fullText);
  void generationError(const QString &message);
  void busyChanged();
  void loadingChanged();
  void loadProgressChanged();
  void contextSizeChanged();
  void temperatureChanged();
  void repeatPenaltyChanged();
  void presencePenaltyChanged();
  void frequencyPenaltyChanged();
  void historyRestored(const QVariantList &messages);
  void promptProgress(int);
  void genSpeed(double);
  void contextFree(int);
  void statsAppended(QString);
  void saveHistoryRequested(const QString &path);
  void loadHistoryRequested(const QString &path);
  void historySaved(bool ok); // re-emit подтверждения от worker'а
  void tokensGenerated(int count);
  void historyLoaded(bool ok); 
  // Внутренние: уводят работу в поток
  void clearHistoryRequested();
  void loadRequested(const QString &modelPath, const QString &mmprojPath,
                     int nCtx, int nGpuLayers);
  void generateRequested(const QString &prompt, const QString &imagePath,
                         bool isContinuation,
                         float temperature, float repeatPenalty,
                         float presencePenalty, float frequencyPenalty);
  void generationStarted();
  void liveStats(int generated, double tokensPerSec, int freeContext);

  // Для зрения
  void mmprojPathChanged();
  void imagePathChanged();

  void mtpAvailableChanged();
  void speculationModeChanged();
  void specActiveChanged();
  void speculationRequested(int mode); // внутренний: уводит команду в поток
  void nGpuLayersChanged();

private slots:
  void onWorkFinished(); // снимает busy по завершении любой операции
  void setLoadProgress(float progress);
  void onToolCallRequested(const QString &name,
                           const QString &argumentsJson);
  // Внутренний метод для возобновления генерации после выполнения инструмента.
  // Вызывается только из onToolCallRequested, UI о нем не знает.
  void resumeGeneration();

  //void onModelLoaded(bool ok, const QString &error);

private:
  void resumeGenerationAfterTool();
  QString readFileChunked(const QString &path, int offset, int limit);
  
  void deliverToolResult(const QString &name, const QString &result);  

  QThread m_thread;
  QNetworkAccessManager* m_networkManager = nullptr;
  QString searchWeb(const QString& query, int maxResults);
  QHash<QString, QString> m_searchCache;

  LlamaWorker *m_worker = nullptr;
  bool m_busy = false;
  bool m_loading = false;
  qreal m_loadProgress = 0.0;
  int m_contextSize = 8192;
  qreal m_temperature = 0.2;
  qreal m_repeatPenalty = 1.15;
  qreal m_presencePenalty = 0.0;
  qreal m_frequencyPenalty = 0.0;
  QString m_mmprojPath;
  QString m_imagePath;
  QString m_modelPath;        // путь последней модели (свой, а не из воркера!)
  bool    m_pendingReload = false;
  int m_nGpuLayers = 99; 

  void detectMtp();          // вызывать после загрузки модели
  void applyMtpState();      // создаёт/убивает спекулятор по флагу

  bool m_mtpAvailable = false;
  //bool m_mtpEnabled   = false;
  int m_speculationMode = 0;
  int m_specActive = 0;
};
