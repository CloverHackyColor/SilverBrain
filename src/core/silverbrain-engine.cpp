// src/core/silverbrain-engine.cpp
#include "silverbrain-engine.h"
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <utility>

SilverBrainEngine::SilverBrainEngine(LlamaEngine *llm, EmbeddingEngine *emb,
                                     QObject *parent)
    : QObject(parent), m_llm(llm), m_emb(emb) {
  // Проксирование сигналов LlamaEngine
  connect(m_llm, &LlamaEngine::modelLoaded, this,
          &SilverBrainEngine::modelLoaded);
  connect(m_llm, &LlamaEngine::tokenReceived, this,
          &SilverBrainEngine::tokenReceived);
  connect(m_llm, &LlamaEngine::reasoningReceived, this,
          &SilverBrainEngine::reasoningReceived);
  connect(m_llm, &LlamaEngine::generationFinished, this,
          &SilverBrainEngine::generationFinished);
  connect(m_llm, &LlamaEngine::generationError, this,
          &SilverBrainEngine::generationError);
  connect(m_llm, &LlamaEngine::busyChanged, this,
          &SilverBrainEngine::busyChanged);
  connect(m_llm, &LlamaEngine::loadingChanged, this,
          &SilverBrainEngine::loadingChanged);
  connect(m_llm, &LlamaEngine::loadProgressChanged, this,
          &SilverBrainEngine::loadProgressChanged);
  connect(m_llm, &LlamaEngine::contextSizeChanged, this,
          &SilverBrainEngine::contextSizeChanged);
  connect(m_llm, &LlamaEngine::temperatureChanged, this,
          &SilverBrainEngine::temperatureChanged);
  connect(m_llm, &LlamaEngine::repeatPenaltyChanged, this,
          &SilverBrainEngine::repeatPenaltyChanged);
  connect(m_llm, &LlamaEngine::presencePenaltyChanged, this,
          &SilverBrainEngine::presencePenaltyChanged);
  connect(m_llm, &LlamaEngine::frequencyPenaltyChanged, this,
          &SilverBrainEngine::frequencyPenaltyChanged);
  connect(m_llm, &LlamaEngine::imagePathChanged, this,
          &SilverBrainEngine::imagePathChanged);
  connect(m_llm, &LlamaEngine::historyRestored, this,
          &SilverBrainEngine::historyRestored);

  connect(m_llm, &LlamaEngine::promptProgress, this,
          &SilverBrainEngine::promptProgress);
  connect(m_llm, &LlamaEngine::genSpeed, this, &SilverBrainEngine::genSpeed);
  connect(m_llm, &LlamaEngine::contextFree, this,
          &SilverBrainEngine::contextFree);
  connect(m_llm, &LlamaEngine::statsAppended, this,
          &SilverBrainEngine::statsAppended);
  connect(m_llm, &LlamaEngine::historySaved, this,
          &SilverBrainEngine::historySaved);
  connect(m_llm, &LlamaEngine::mtpAvailableChanged,
        this,    &SilverBrainEngine::mtpAvailableChanged);
  // connect(m_llm, &LlamaEngine::mtpEnabledChanged,
  //       this,    &SilverBrainEngine::mtpEnabledChanged);
  connect(m_llm, &LlamaEngine::speculationModeChanged,
        this,  &SilverBrainEngine::speculationModeChanged);
  connect(m_llm, &LlamaEngine::specActiveChanged,
        this,  &SilverBrainEngine::specActiveChanged);
  connect(m_llm, &LlamaEngine::liveStats, this,
          &SilverBrainEngine::liveStats);

  // Indexer
  m_indexer = new CodeIndexer(m_emb);
  m_indexer->moveToThread(&m_indexerThread);
  connect(&m_indexerThread, &QThread::finished, m_indexer,
          &QObject::deleteLater);
  connect(this, &SilverBrainEngine::indexBuildRequested, m_indexer,
          &CodeIndexer::buildIndex, Qt::QueuedConnection);
  m_indexerThread.start();
  connect(m_indexer, &CodeIndexer::progress, this,
          &SilverBrainEngine::onIndexerProgress);
  connect(m_indexer, &CodeIndexer::finished, this,
          &SilverBrainEngine::onIndexerFinished);

  // Retriever
  m_retriever = new CodeRetriever(m_emb, this);
  m_retriever->setIndex(&m_index);
  connect(m_retriever, &CodeRetriever::searchFinished, this,
          &SilverBrainEngine::onRetrievalFinished);
  connect(m_retriever, &CodeRetriever::searchError, this,
          &SilverBrainEngine::onRetrievalError);
  connect(m_emb, &EmbeddingEngine::modelLoaded, this,
          &SilverBrainEngine::onEmbeddingModelLoaded);
  connect(m_llm, &LlamaEngine::historyLoaded, this, &SilverBrainEngine::historyLoaded);  
  connect(m_llm, &LlamaEngine::addAssistantBubble, this, &SilverBrainEngine::addAssistantBubble); 
  connect(m_llm, &LlamaEngine::nGpuLayersChanged, this, &SilverBrainEngine::nGpuLayersChanged);
  
  connect(m_llm, &LlamaEngine::generationStarted, this, &SilverBrainEngine::generationStarted);    
  connect(m_llm, &LlamaEngine::tokensGenerated, this,
        &SilverBrainEngine::tokensGenerated);


    // Восстанавливаем проект и индекс прошлой сессии
  QSettings settings;
  m_projectPath = settings.value("rag/projectPath").toString();

  // Пытаемся загрузить существующий индекс
  const QString path = indexPath();
  if (QFile::exists(path)) {
    if (m_index.load(path))
      qDebug() << "[SilverBrain] Code index loaded from" << path
               << "(project:" << m_projectPath << ")";
    else
      qWarning() << "[SilverBrain] Code index load FAILED:" << path;
  } else {
    qDebug() << "[SilverBrain] No saved code index at" << path;
  }
  emit indexReadyChanged();
        
}

SilverBrainEngine::~SilverBrainEngine() {
  m_indexerThread.quit();
  m_indexerThread.wait();
}

QString SilverBrainEngine::indexPath() const {
  QString dir =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  QDir().mkpath(dir);
  return dir + "/code_index.bin";
}


// void SilverBrainEngine::onLlmModelLoaded(bool ok, const QString &error) {
//   emit modelLoaded(ok, error);
// }

void SilverBrainEngine::onEmbeddingModelLoaded(bool, const QString &) {
  m_embeddingLoading = false;
  emit loadingChanged();
}

void SilverBrainEngine::generateAsync(const QString &prompt, bool isContinuation) {
  if (m_projectPath.isEmpty() || !m_index.isBuilt()) {
    // Проект не указан или индекс не построен — работаем как обычный чат
    m_llm->generateAsync(prompt, isContinuation);
    return;
  }

  if (!m_emb->loaded()) {
    emit generationError(
        "The embedding model is not loaded; RAG cannot search the project.");
    return;
  }

  // Запускаем retrieval
  m_pendingPrompt = prompt;
  m_retriever->searchAsync(prompt, 5);
}

void SilverBrainEngine::onRetrievalFinished(const QStringList &relevantChunks) {
  qDebug() << "[SilverBrain] RAG retrieved" << relevantChunks.size() << "chunks";
  for (const auto &c : relevantChunks)
    qDebug() << "[SilverBrain] chunk:"
             << c.left(120).replace(QStringLiteral("\n"), QStringLiteral(" | "));
  // Формируем обогащённый промпт
  QString enrichedPrompt = buildEnrichedPrompt(m_pendingPrompt, relevantChunks);

  // Отправляем в LLM — дальше работает существующий pipeline
  m_llm->generateAsync(enrichedPrompt, true);
}

void SilverBrainEngine::onRetrievalError(const QString &error) {
  emit generationError("RAG retrieval failed: " + error);
}

QString SilverBrainEngine::buildEnrichedPrompt(const QString &userQuery,
                                               const QStringList &chunks) {
  QString result;
  result += "You're a code assistant. The relevant code snippets from the "
            "project are shown below.\n\n";
  result += "<relevant_code>\n";
  for (const auto &chunk : chunks) {
    result += chunk + "\n";
  }
  result += "</relevant_code>\n\n";
  result += "Use this code to answer the user's question. ";
  result += "Reference specific files and lines.\n\n";
  result += "Question: " + userQuery;
  return result;
}

void SilverBrainEngine::buildIndex() {
  if (m_projectPath.isEmpty()) {
    emit generationError("Project path not set");
    return;
  }
  if (!m_emb->loaded()) {
    emit generationError("Load an embedding model before indexing a project.");
    return;
  }
  if (m_isIndexing) {
    return;
  }

  m_isIndexing = true;
  m_indexProgress = 0.0f;
  m_indexingStatus = "Starting...";
  emit isIndexingChanged();
  emit indexProgressChanged();
  emit indexingStatusChanged();

  emit indexBuildRequested(m_projectPath, indexPath());
}

void SilverBrainEngine::rebuildIndex() {
  deleteIndex();
  buildIndex();
}

void SilverBrainEngine::deleteIndex() {
  QString path = indexPath();
  if (QFile::exists(path)) {
    QFile::remove(path);
  }
  if (QFile::exists(path + ".hnsw")) {
    QFile::remove(path + ".hnsw");
  }
  if (QFile::exists(path + ".meta")) {
    QFile::remove(path + ".meta");
  }
  m_index.clear();
  emit indexReadyChanged();
}

void SilverBrainEngine::onIndexerProgress(float percent,
                                          const QString &currentFile) {
  m_indexProgress = percent;
  m_indexingStatus = currentFile;
  emit indexProgressChanged();
  emit indexingStatusChanged();
}

void SilverBrainEngine::onIndexerFinished(bool success, const QString &error) {
  m_isIndexing = false;
  emit isIndexingChanged();

  if (success) {
    CodeIndex loadedIndex;
    if (loadedIndex.load(indexPath())) {
      m_index.clear();
      m_index = std::move(loadedIndex);
      emit indexReadyChanged();
      m_indexingStatus = "Index built successfully";

      // Запоминаем, какой embedding-моделью построен индекс
      QFile meta(indexPath() + ".meta");
      if (meta.open(QIODevice::WriteOnly | QIODevice::Truncate))
        meta.write(m_embeddingModelPath.toUtf8());
    } else {
      m_indexingStatus = "Error: Failed to load the generated index";
      emit generationError(m_indexingStatus);
    }
  } else {
    m_indexingStatus = "Error: " + error;
    emit generationError("Failed to build index: " + error);
  }
  emit indexingStatusChanged();
}

void SilverBrainEngine::loadModel(const QString &modelPath) {
  if (busy() || loading() || modelPath.isEmpty()) {
    return;
  }

  m_llm->loadModel(modelPath);
}

void SilverBrainEngine::loadEmbeddingModel(const QString &modelPath) {
  if (busy() || loading() || m_isIndexing || modelPath.isEmpty()) {
    return;
  }

  const QString indexFile = indexPath();
  const bool indexExists = m_index.isBuilt() || QFile::exists(indexFile);
  if (indexExists) {
    QString builtWith;
    QFile meta(indexFile + ".meta");
    if (meta.open(QIODevice::ReadOnly))
      builtWith = QString::fromUtf8(meta.readAll().trimmed());

    // Удаляем только если индекс построен другой моделью.
    // Пустая метка (старый индекс до этого патча) — консервативно удаляем.
    if (builtWith.isEmpty() || builtWith != modelPath)
      deleteIndex();
  }
  m_embeddingModelPath = modelPath;
  m_embeddingLoading = true;
  emit loadingChanged();
  m_emb->loadModel(modelPath);
}

void SilverBrainEngine::ask(const QString &prompt) { generateAsync(prompt, true); }

void SilverBrainEngine::debugCosine(const QString &a, const QString &b) {
  try {
    const auto va = m_emb->encode(a);
    const auto vb = m_emb->encode(b);
    float dot = 0.0f;
    for (size_t i = 0; i < va.size(); ++i)
      dot += va[i] * vb[i];   // векторы уже L2-нормализованы в encode()
    qDebug() << "[SilverBrain] cosine =" << dot << "dims =" << va.size()
             << "\n  A:" << a.left(60) << "\n  B:" << b.left(60);
  } catch (const std::exception &e) {
    qWarning() << "[SilverBrain] debugCosine failed:" << e.what();
  }
}

void SilverBrainEngine::setProjectPath(const QString &path) {
  if (path != m_projectPath) {
    m_projectPath = path;
    QSettings().setValue("rag/projectPath", path);
    if (m_index.isBuilt()) {
      m_index.clear();
      emit indexReadyChanged();
    }
    emit projectPathChanged();
  }
}
