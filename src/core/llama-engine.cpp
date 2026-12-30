#include "llama-engine.h"
#include "tools.h"
#include "mtmd-helper.h"
#include "mtmd.h"
#include "web-fetch.h"
#include "web-search.h"
#include "gguf-helper.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <optional>
#include <QUrlQuery>

extern "C" {
#include "ggml.h"
#include "gguf.h"
}

int m_autoContinueCount = 0;
static constexpr int kMaxAutoContinues = 3;


namespace {

// Из буфера забирает самый длинный корректный UTF-8 префикс, остаток
// возвращается в буфер до следующего токена. Нужно потому, что один токен
// может обрезать кириллицу посимвольно (байты UTF-8 приходят по частям).
QString takeDecodableUtf8(std::string &buf) {
  if (buf.empty())
    return {};
  for (int len = static_cast<int>(buf.size()); len > 0; --len) {
    QString s = QString::fromUtf8(buf.data(), len);
    if (!s.contains(QChar(0xFFFD))) { // нет замещающих символов
      buf.erase(0, len);
      return s;
    }
  }
  return {}; // некорректных байтов пока недостаточно — ждём следующий токен
}

const HistMsg  kSystemMessage = {
"system", 
R"(You are SilverBrain, a helpful and precise coding assistant.
CRITICAL RULES:
- Use <think>...</think> tags for ALL intermediate reasoning and analysis before giving a final answer.
- Final answer goes AFTER the </think> tag.
- If dynamic tool instructions are provided in the context, follow them exactly.)", 0
};
  

// Fallback-шаблон Gemma: turn-маркеры, роль assistant → model.
// BOS в шаблон не включаем — его добавит llama_tokenize (add_special).
constexpr const char *kGemmaTemplate =
    "{% for message in messages %}"
    "{% if message['role'] == 'system' %}{{ message['content'] }}"
    "{% else %}{{ '<start_of_turn>' + "
    "('model' if message['role'] == 'assistant' else message['role']) + "
    "'\\n' + message['content'] | trim + '<end_of_turn>\\n' }}"
    "{% endif %}{% endfor %}"
    "{% if add_generation_prompt %}{{ '<start_of_turn>model\\n' }}{% endif %}";

// constexpr std::string_view kChannelTags[] = {"<|channel>thought",
// "<|channel>",
//                                              "<channel|>"};
constexpr std::string_view kChannelTags[] = {"<|channel|>", "<|im_start|>",
                                             "<|im_end|>", "<|im_sep|>"};

// Fallback ChatML: общий формат для Qwen/GLM/Yi и прочих, если шаблон
// из GGUF не применился. Gemma-шаблон не годится как замена: чужие
// маркеры модель не узнает и чаще всего отвечает сразу EOG.
constexpr const char *kChatMLTemplate =
    "{% for message in messages %}"
    "{{ '<|im_start|>' + message['role'] + '\\n' + message['content'] | trim "
    "+ '<|im_end|>\\n' }}"
    "{% endfor %}"
    "{% if add_generation_prompt %}{{ '<|im_start|>assistant\\n' }}{% endif %}";



// Сколько позиций занимает последовательность 0 в памяти контекста.
// В новых llama.cpp подсчёт ячеек заменён на позиции памяти.
int32_t usedTokens(llama_context *ctx) {
  llama_pos pmax = llama_memory_seq_pos_max(llama_get_memory(ctx), 0);
  return pmax < 0 ? 0 : static_cast<int32_t>(pmax) + 1;
}

} // namespace

namespace MmprojAutoDetect {

// Универсальное чтение uint32/uint64 из метаданных GGUF
// Универсальное чтение uint32/uint64 из метаданных GGUF без аллокации весов
static std::optional<uint32_t> getGgufDim(const QString & path,
                                          const QStringList & keys) {
    GgufFile f(path);
    if (!f.valid())
        return std::nullopt;

    for (const QString & key : keys)
        if (auto v = f.u32Loose(key.toUtf8().constData()))
            return v;

    return std::nullopt;
}


// "Очищает" имя файла от mmproj и суффиксов квантования
static QString coreName(const QString &s) {
  QString lower = s.toLower();
  lower.replace(QStringLiteral("mmproj"), QStringLiteral(""));

  QStringList quantSuffixes = {"bf16",   "f16",     "f32",  "q4_0",   "q4_1",
                               "q5_0",   "q5_1",    "q8_0", "quasar", "iq2_xxs",
                               "iq3_xs", "q2_k",    "q3_k", "q4_k",   "q5_k",
                               "q6_k",   "imatrix", "gguf"};
  for (const QString &suffix : quantSuffixes) {
    lower.replace("-" + suffix, "");
    lower.replace("_" + suffix, "");
    lower.replace(suffix, "");
  }

  QString cleaned;
  for (const QChar &c : lower) {
    if (c.isLetterOrNumber())
      cleaned.append(c);
  }
  return cleaned;
}

struct Candidate {
  QString path;
  int priority; // чем меньше — тем лучше (0 = идеал)
};

// Возвращает список кандидатов, отсортированный по приоритету.
// priority 0: точное совпадение имени + совпадение размеров
// priority 1: нечёткое совпадение имени + совпадение размеров
// priority 2: точное совпадение имени, но размеры не удалось проверить
// priority 3: нечёткое совпадение имени, но размеры не удалось проверить
static QList<Candidate> findCandidates(const QString &modelPath) {
  QList<Candidate> result;

  // 1. Ручной override
  QSettings settings;
  settings.beginGroup(QStringLiteral("mmprojOverride"));
  QString override = settings.value(modelPath).toString();
  settings.endGroup();
  if (!override.isEmpty()) {
    // qDebug() << "[SilverBrain] Using mmproj override from settings:"
    //          << override;
    result.append({override, 0});
    return result;
  }

  QFileInfo fi(modelPath);
  QString modelName = coreName(fi.completeBaseName());
  qDebug() << "[SilverBrain] Searching for mmproj. Model core name:"
           << modelName;

  if (modelName.isEmpty()) {
    qDebug() << "[SilverBrain] Model core name is empty, skipping autodetect.";
    return result;
  }

  QDir dir = fi.dir();
  QFileInfoList files =
      dir.entryInfoList({QStringLiteral("*.gguf")}, QDir::Files);

  // Размер эмбеддинга основной модели — читаем один раз
  auto modelEmb = getGgufDim(
      modelPath, {"embedding_length", "llama.embedding_length", "n_embd"});
  qDebug() << "[SilverBrain] Model embedding dimension:"
           << (modelEmb ? QString::number(*modelEmb) : "UNKNOWN");

  for (const QFileInfo &file : files) {
    if (!file.fileName().toLower().contains(QStringLiteral("mmproj")))
      continue;

    QString candidateCore = coreName(file.completeBaseName());

    // Игнорируем файлы с пустыми/слишком короткими именами
    if (candidateCore.isEmpty() || candidateCore.length() < 4) {
      qDebug() << "[SilverBrain] Skipping generic/short mmproj:"
               << file.fileName();
      continue;
    }

    // Нечёткое сравнение имён
    bool exactMatch = (candidateCore == modelName);
    bool fuzzyMatch =
        modelName.contains(candidateCore) || candidateCore.contains(modelName);

    if (!exactMatch && !fuzzyMatch)
      continue;

    qDebug() << "[SilverBrain] Candidate:" << file.fileName()
             << "(core:" << candidateCore << ", exact:" << exactMatch << ")";

    // Проверяем размеры
    auto projDim =
        getGgufDim(file.absoluteFilePath(),
                   {"projection_dim", "llama.projection_dim", "n_embd"});
    qDebug() << "[SilverBrain]   MMProj projection_dim:"
             << (projDim ? QString::number(*projDim) : "UNKNOWN");

    int priority = 99; // по умолчанию — низкий приоритет
    if (modelEmb && projDim) {
      if (*modelEmb == *projDim) {
        // Размеры совпали — это хороший кандидат
        priority = exactMatch ? 0 : 1;
      } else {
        qDebug() << "[SilverBrain]   HARD MISMATCH (" << *modelEmb
                 << " != " << *projDim << "). Skipping.";
        continue; // mismatch — сразу отбрасываем, даже не пробуем
      }
    } else {
      // Размеры не удалось прочитать — понижаем приоритет, но не отбрасываем
      priority = exactMatch ? 2 : 3;
    }

    result.append({file.absoluteFilePath(), priority});
  }

  // Сортируем по приоритету (меньше = лучше)
  std::sort(result.begin(), result.end(),
            [](const Candidate &a, const Candidate &b) {
              return a.priority < b.priority;
            });

  return result;
}
} // namespace MmprojAutoDetect

namespace SpecAutoDetect {

// Быстрое чтение uint32 из метаданных GGUF без аллокации весов
static std::optional<uint32_t> getGgufUInt32(const QString & path,
                                             const QString & key) {
    GgufFile f(path);
    return f.valid() ? f.u32(key.toUtf8().constData()) : std::nullopt;
}

// Быстрое чтение string из метаданных GGUF
static std::optional<std::string> getGgufString(const QString & path,
                                                const QString & key) {
    GgufFile f(path);
    return f.valid() ? f.str(key.toUtf8().constData()) : std::nullopt;
}

// Проверка наличия встроенного MTP в модели
static bool modelHasMTP(const QString &path) {
  auto arch = getGgufString(path, QStringLiteral("general.architecture"));
  if (!arch || arch->empty()) {
    return false;
  }

  const QString key =
      QString::fromStdString(*arch) + QStringLiteral(".nextn_predict_layers");

  auto layers = getGgufUInt32(path, key);
  fprintf(stderr,
        "[SilverBrain] MTP: architecture=%s, key=%s, layers=%u\n",
        arch->c_str(),
        key.toStdString().c_str(),
        layers.value_or(0));
  return layers && *layers > 0;
}

// Улучшенная очистка имени файла от маркеров MTP, "distill", "head" и
// квантования
static QString mtpStem(const QString &fileName) {
  QString s = fileName.toLower();
  if (s.endsWith(".gguf"))
    s.chop(5);
  s.replace(".mtp.", "-mtp-");
  if (s.endsWith(".mtp")) {
    s = s.left(s.length() - 4) + "-mtp";
  }

  // Расширенный список маркеров для удаления
  QStringList markers = {
      "mtp",    "nextn",  "shared",  "draft",  "distill", "head", "of",
      "f16",    "f32",    "bf16",    "mxfp4",  "ud",      "xl",   "xs",
      "s",      "m",      "l",       "k",      "q4_0",    "q4_1", "q5_0",
      "q5_1",   "q8_0",   "q2_k",    "q3_k",   "q4_k",    "q5_k", "q6_k",
      "q4_k_m", "q8_k_m", "iq2_xxs", "iq3_xs", "imatrix"};

  for (const QString &marker : markers) {
    // Удаляем маркер, если он окружен дефисами/подчеркиваниями или является
    // началом/концом строки
    s.replace(QRegularExpression(QString("[-_]") + marker + QString("[-_]")),
              "-");
    if (s.endsWith("-" + marker))
      s.chop(marker.length() + 1);
    if (s.startsWith(marker + "-"))
      s.remove(0, marker.length() + 1);
    if (s == marker)
      s = "";
  }

  // Очищаем от множественных разделителей и обрезаем края
  s = s.replace(QRegularExpression("[-_]+"), "-");
  s = s.replace(QRegularExpression("^-+|-+$"), "");

  return s;
}

// Проверка совместимости MTP head и base model
static bool mtpHeadMatches(const QString &headPath, const QString &modelPath) {
  auto headArch =
      getGgufString(headPath, QStringLiteral("general.architecture"));
  auto baseArch =
      getGgufString(modelPath, QStringLiteral("general.architecture"));

  if (headArch && baseArch) {
    if (*headArch != *baseArch && *headArch != *baseArch + "_assistant") {
      return false;
    }
  }

  auto headEmbd = getGgufUInt32(headPath, QStringLiteral("embedding_length"));
  auto baseEmbd = getGgufUInt32(modelPath, QStringLiteral("embedding_length"));
  if (headEmbd && baseEmbd && *headEmbd != *baseEmbd) {
    return false;
  }

  auto headVocab = getGgufUInt32(headPath, QStringLiteral("vocab_size"));
  auto baseVocab = getGgufUInt32(modelPath, QStringLiteral("vocab_size"));
  if (headVocab && baseVocab && *headVocab != *baseVocab) {
    return false;
  }

  QFileInfo headInfo(headPath);
  QFileInfo baseInfo(modelPath);
  if (headInfo.exists() && baseInfo.exists()) {
    auto layers =
        getGgufUInt32(headPath, QStringLiteral("nextn_predict_layers"));
    if (layers && *layers > 0) {
      // Если это отдельный head, он должен занимать меньше половины размера
      // базовой модели
      if (headInfo.size() > baseInfo.size() / 2) {
        return false;
      }
    }
  }

  auto layers = getGgufUInt32(headPath, QStringLiteral("nextn_predict_layers"));
  if (layers) {
    return *layers >= 1;
  }

  return true;
}

// Поиск пути к MTP draft модели
static QString findDraft(const QString &modelPath) {
  if (modelPath.isEmpty())
    return QString();

  QFileInfo fi(modelPath);
  QDir dir = fi.dir();
  QString modelStem = mtpStem(fi.fileName());

  qDebug() << "[SilverBrain] MTP Autodetect: modelStem =" << modelStem;

  QStringList files;
  // 1. Файлы в той же директории
  for (const QFileInfo &file :
       dir.entryInfoList({QStringLiteral("*.gguf")}, QDir::Files)) {
    files.append(file.absoluteFilePath());
  }

  // 2. Файлы в поддиректориях MTP или mtp
  for (const QString &sub : {QStringLiteral("MTP"), QStringLiteral("mtp")}) {
    QDir subDir(dir);
    if (subDir.cd(sub)) {
      for (const QFileInfo &file :
           subDir.entryInfoList({QStringLiteral("*.gguf")}, QDir::Files)) {
        files.append(file.absoluteFilePath());
      }
    }
  }

  QStringList candidates;
  for (const QString &filePath : files) {
    if (filePath == modelPath)
      continue;
    QFileInfo fiFile(filePath);
    QString name = fiFile.fileName().toLower();

    bool looksLikeHead = name.startsWith("mtp-") || name.contains(".mtp.") ||
                         name.contains("-mtp-") || name.endsWith("-mtp.gguf") ||
                         name.contains("nextn");
    if (!looksLikeHead)
      continue;

    QString stem = mtpStem(fiFile.fileName());
    // qDebug() << "[SilverBrain] MTP Autodetect: candidate stem =" << stem
    //          << "for" << fiFile.fileName();

    // Более мягкое сравнение: одно должно содержаться в другом (например,
    // "qwen3.8-9b" в "dirk-qwen3.8-9b")
    if (stem != modelStem && !modelStem.contains(stem) &&
        !stem.contains(modelStem)) {
      continue;
    }

    if (mtpHeadMatches(filePath, modelPath)) {
      candidates.append(filePath);
    }
  }

  // Фильтруем точные совпадения
  QStringList exact;
  for (const QString &c : candidates) {
    if (mtpStem(QFileInfo(c).fileName()) == modelStem) {
      exact.append(c);
    }
  }

  QStringList pool = exact.isEmpty() ? candidates : exact;

  if (pool.count() > 1) {
    qWarning() << "[SilverBrain] MTP: multiple heads match" << fi.fileName()
               << ", none selected to avoid ambiguity";
    return QString();
  }

  if (!pool.isEmpty()) {
    qDebug() << "[SilverBrain] MTP Autodetect: SUCCESS! Selected:"
             << pool.first();
  }

  return pool.isEmpty() ? QString() : pool.first();
}

struct GgufMeta {
    QString arch;
    QString name;
    size_t  nTensors        = 0;
    size_t  vocabSize       = 0;
    size_t  embeddingLength = 0;
    int64_t nextnPredictLayers = -1; // kv <arch>.nextn_predict_layers
    int64_t splitTensorsCount = -1;  // kv split.tensors.count
    int64_t splitNo           = -1;
    int64_t splitCount        = -1;

    struct Tensor { QString name; enum ggml_type type; size_t bytes; };
    QVector<Tensor> tensors;
    QStringList     tensorNames;
};

// Считываем только метаданные GGUF (заголовок + имена тензоров), без данных.
static bool readGgufMeta(const QString & path, GgufMeta & out)
{
    GgufFile f(path);
    if (!f.valid())
        return false;

    out.nTensors = f.nTensors();
    out.tensorNames = f.tensorNames();

    if (auto arch = f.str("general.architecture"))
        out.arch = QString::fromStdString(*arch);
    if (auto name = f.str("general.name"))
        out.name = QString::fromStdString(*name);

    if (auto v = f.arrLen("tokenizer.ggml.tokens"))
        out.vocabSize = *v;

    if (!out.arch.isEmpty()) {
        const QByteArray a = out.arch.toUtf8();
        if (auto e = f.u64Loose(qPrintable(a + ".embedding_length")))
            out.embeddingLength = size_t(*e);
        if (auto n = f.u64Loose(qPrintable(a + ".nextn_predict_layers")))
            out.nextnPredictLayers = *n;
    }

    out.splitNo           = f.i64Loose("split.no").value_or(-1);
    out.splitCount        = f.i64Loose("split.count").value_or(-1);
    out.splitTensorsCount = f.i64Loose("split.tensors.count").value_or(-1);

    for (const QString & tn : out.tensorNames) {
        const QByteArray n = tn.toUtf8();
        if (auto t = f.tensor(n.constData()))
            out.tensors.append({ tn, t->type, t->bytes });
    }

    return !out.arch.isEmpty() || out.nTensors > 0;
}


// Файл является PLE-таблицей ngram-table: ровно один тензор
// per_layer_token_embd.* и companion-метаданные split.
bool isPleTable(const GgufMeta & m)
{
    return m.nTensors == 1
        && m.tensors.size() == 1
        && m.tensors[0].name.startsWith(QStringLiteral("per_layer_token_embd"))
        && m.splitTensorsCount >= 0;
}

bool pleCompatible(const GgufMeta & main, const GgufMeta & ple)
{
    if (!isPleTable(ple))
        return false;

    // Главный файл не должен сам нести таблицу — тогда он самодостаточен.
    for (const GgufMeta::Tensor & t : main.tensors)
        if (t.name.startsWith(QStringLiteral("per_layer_token_embd")))
            return false;
    // Парность. Главный файл ключей split.* не несёт (это норма для
    // несPLIT-ованного GGUF), поэтому сверяем с фактическим числом тензоров:
    // сайдкар декларирует полный комплект main.nTensors + ple.nTensors.
    if (ple.splitTensorsCount != int64_t(main.nTensors) + int64_t(ple.nTensors))
        return false;

    // Если главный файл всё же сплит-контейнер (split.* присутствуют) —
    // сверяем напрямую.
    if (main.splitTensorsCount >= 0
        && ple.splitTensorsCount != main.splitTensorsCount)
        return false;

    return true;
}


// Насколько имя сайдкара похоже на имя модели: общий префикс базовых имён.
int nameAffinity(const QString & modelPath, const QString & plePath)
{
    const QString m = QFileInfo(modelPath).completeBaseName();
    const QString p = QFileInfo(plePath).completeBaseName();
    int common = 0;
    while (common < m.size() && common < p.size() && m[common] == p[common])
        ++common;
    return common;
}

static QString findPleFile(const QString & modelPath)
{
    if (modelPath.isEmpty())
        return QString();

    QFileInfo fi(modelPath);
    const QDir dir = fi.dir();
    const QString canonicalModel = fi.canonicalFilePath();

    GgufMeta mainMeta;
    if (!readGgufMeta(modelPath, mainMeta)) {
        qWarning() << "[SilverBrain] PLE: cannot read model metadata:" << modelPath;
        return QString();
    }

    // Модель уже несёт per-layer таблицу — она самодостаточна, сайдкар не нужен.
    for (const auto & t : mainMeta.tensors) {
        if (t.name.startsWith(QStringLiteral("per_layer_token_embd"))) {
            qDebug() << "[SilverBrain] PLE Autodetect: model is self-contained,"
                        "sidecar not needed";
            return QString();
        }
    }

    struct Candidate {
        QFileInfo fi;
        GgufMeta  meta;
        int       score = 0;
    };
    QVector<Candidate> candidates;

    for (const QFileInfo & f : dir.entryInfoList({ QStringLiteral("*.gguf") },
                                                 QDir::Files, QDir::Name)) {
        if (f.canonicalFilePath() == canonicalModel)
            continue;
        if (!f.fileName().contains(QStringLiteral("ngram"), Qt::CaseInsensitive))
            continue;

        GgufMeta m;
        if (!readGgufMeta(f.absoluteFilePath(), m))
            continue;
        if (!pleCompatible(mainMeta, m))
            continue;

        int score = nameAffinity(modelPath, f.absoluteFilePath());

        // Бонус, если general.name согласован (у PLE-таблицы его нет —
        // бонус просто не сработает).
        if (!mainMeta.name.isEmpty() && !m.name.isEmpty()
            && (m.name.startsWith(mainMeta.name) || mainMeta.name.startsWith(m.name)))
            score += 16;

        qDebug() << "[SilverBrain] PLE candidate:" << f.fileName()
                 << "score" << score
                 << "tensors" << qint64(m.nTensors);
        candidates.append({ f, m, score });
    }

    if (candidates.isEmpty()) {
        qDebug() << "[SilverBrain] PLE Autodetect: no compatible sidecar";
        return QString();
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate & a, const Candidate & b) { return a.score > b.score; });

    // Отсекаем совсем непохожие имена: сайдкар должен быть явно «родным».
    // Родная пара вида "Model-Q5_0" / "Model-ngram-table-Q5_0" набирает
    // аффинность почти в полный префикс, чужая модель той же архитектуры
    // и тем же числом тензоров даст короткий общий префикс.
    const QString mainBase = fi.completeBaseName();
    const int minScore = qMax(8, mainBase.size() / 2);
    if (candidates.first().score < minScore) {
        qWarning() << "[SilverBrain] PLE: only weakly matching sidecar found,"
                   << candidates.first().fi.fileName() << "- none selected";
        return QString();
    }

    // Неоднозначность: два кандидата с одинаковым счётом — не рискуем.
    // С учётом строгой pleCompatible (сверка split.tensors.count) это
    // практически невозможно, но страховка остаётся.
    if (candidates.size() > 1 && candidates[0].score == candidates[1].score) {
        qWarning() << "[SilverBrain] PLE: ambiguous sidecars:" << candidates[0].fi.fileName()
                   << "vs" << candidates[1].fi.fileName() << "- none selected";
        return QString();
    }

    qDebug() << "[SilverBrain] PLE Autodetect: SUCCESS!" << candidates.first().fi.fileName();
    return candidates.first().fi.absoluteFilePath();
}


}  // specAutoDetect

// ============================ LlamaWorker ==================================

LlamaWorker::~LlamaWorker() {
  if (sampler)
    common_sampler_free(sampler);
  // 2. Спекулятивный слой: сначала spec, потом его драфт-контекст
  if (spec) {
      common_speculative_free(spec);
      spec = nullptr;
  }

  if (spec_init) {
    spec_init.reset();   // draft-модель/контекст не переживают выгрузку
  }
  // 3. mtmd ссылается на контекст — освобождаем ДО llama_free
  if (mctx)
      mtmd_free(mctx);

  if (context) {
    llama_free(context);
    context = nullptr;
  }

  if (model)
    llama_model_free(model);
}

  const std::string markers_all[] = {
      "<|channel>", "<channel|>",
      "<|channel|>", "<|im_start|>", "<|im_end|>", "<|im_sep|>"
  };

// Убирает маркеры каналов из потока; если маркер разрезан между токенами,
// хвост придерживается в hold до следующего куска.
QString LlamaWorker::stripChannels(const QString &incoming)
{
    channelParseHold += incoming.toStdString();

    QString out;

    const std::string marker = "<channel|>";
    const std::string opening = "<|channel>";

    while (!channelParseHold.empty()) {
        // Ищем начало заголовка канала.
        if (!inGemmaChannel) {
          const size_t pos = channelParseHold.find(opening);
          if (pos != std::string::npos) {
              if (pos > 0) {
                  out += QString::fromUtf8(
                      channelParseHold.data(), static_cast<int>(pos));
              }
              channelParseHold.erase(0, pos + opening.size());
              inGemmaChannel = true;
              continue;
          }

          // Маркера нет — выдаём весь текст, кроме возможного
          // незавершённого префикса маркера в конце.
          size_t keep = 0;
          const size_t maxKeep = std::min(
              channelParseHold.size(), opening.size() - 1);
          for (size_t k = maxKeep; k > 0; --k) {
              if (channelParseHold.compare(
                      channelParseHold.size() - k,
                      k,
                      opening, 0, k) == 0) {
                  keep = k;
                  break;
              }
          }

          const size_t safe = channelParseHold.size() - keep;
          if (safe == 0)
              break;

          out += QString::fromUtf8(
              channelParseHold.data(), static_cast<int>(safe));

          channelParseHold.erase(0, safe);
          break;
        }

        // Внутри заголовка канала: ищем его закрытие.
        const size_t pos = channelParseHold.find(marker);

        if (pos != std::string::npos) {
            // До закрывающего маркера находится имя канала,
            // например "thought". Это метаданные, не текст ответа.
            channelParseHold.erase(0, pos + marker.size());
            inGemmaChannel = false;
            continue;
        }

        // Удерживаем возможный частичный закрывающий маркер.
        const size_t keep = marker.size() - 1;

        if (channelParseHold.size() <= keep)
            break;

        const size_t safe = channelParseHold.size() - keep;
        channelParseHold.erase(0, safe);
        break;
    }
    return out;
}

void LlamaWorker::initSpeculative(SpecMode mode, const QString &mtpPath) {
  if (mode == SpecMode::Mtp && !m_hasBuiltInMTP && mtpPath.isEmpty()) {
    qDebug() << "[SilverBrain] No MTP detected (neither built-in nor "
                "external).";
    emit specModeActiveChanged(0);
    return;
  }

  common_params spec_params;
  spec_params.model.path = currentModelPath.toStdString();
  spec_params.speculative.draft.probabilistic = true;

  if (mode == SpecMode::Mtp) {
    if (m_hasBuiltInMTP) {
      qDebug() << "[SilverBrain] Model has built-in MTP "
                  "(nextn_predict_layers > 0).";
    } else {
      qDebug() << "[SilverBrain] Autodetect: found external MTP draft:"
               << mtpPath;
    }
    spec_params.speculative.types = {COMMON_SPECULATIVE_TYPE_DRAFT_MTP};
    spec_params.speculative.draft.n_max = 5;
    if (!mtpPath.isEmpty()) {
      spec_params.speculative.draft.mparams.path = mtpPath.toStdString();
    }

  } else if (mode == SpecMode::NgramSimple){
    // ngram-simple: черновик строится по совпадениям n-грамм в истории
    // токенов. Никакой draft-модели и draft-контекста не нужно.
    qDebug() << "[SilverBrain] Initializing ngram-simple speculative "
                "decoding (size_n=12, size_m=48, min_hits=1, n_max=64)";
    spec_params.speculative.types = {COMMON_SPECULATIVE_TYPE_NGRAM_SIMPLE};
    spec_params.speculative.ngram_simple.size_n = 12;  // длина lookup n-грамма
    spec_params.speculative.ngram_simple.size_m = 48;  // длина черновика
    spec_params.speculative.ngram_simple.min_hits = 1;
    spec_params.speculative.draft.n_max = 64; // в docs для ngram рекомендуют до 64
   
  } else if (mode == SpecMode::NgramMap) {
    qDebug() << "[SilverBrain] Initializing ngram-map-k speculative decoding";
    spec_params.speculative.types = {COMMON_SPECULATIVE_TYPE_NGRAM_MAP_K};
    spec_params.speculative.ngram_map_k.size_n = 12;
    spec_params.speculative.ngram_map_k.size_m = 48;
    spec_params.speculative.ngram_map_k.min_hits = 1;
    spec_params.speculative.draft.n_max = 64;
  } else if (mode == SpecMode::NgramCache) {
    qDebug() << "[SilverBrain] Initializing ngram-cache speculative decoding";
    spec_params.speculative.types = {COMMON_SPECULATIVE_TYPE_NGRAM_CACHE};
    // ngram-cache в llama.cpp по умолчанию использует n_draft = 8
    spec_params.speculative.draft.n_max = 8; 
  }

  try {
    spec_init = common_speculative_init_from_params(spec_params, model, context);
    // Для MTP draft-контекст обязателен. Для ngram его нет вовсе:
    // spec_init может остаться пустым — это норма, а не ошибка.
    if (mode == SpecMode::Mtp && !spec_init) {
      qWarning() << "[SilverBrain] common_speculative_init_from_params failed";
    } else {
      spec_params.speculative.draft.ctx_tgt = context;
      if (spec_init)
        spec_params.speculative.draft.ctx_dft = spec_init->context();

      spec = common_speculative_init(spec_params.speculative, 1);
      if (spec) {
        m_activeMode = mode;
        qDebug() << "[SilverBrain]"
                 << (mode == SpecMode::Mtp
                         ? "MTP speculative decoding initialized"
                         : "ngram-simple speculative decoding initialized");
        // currentMtpPath =
        //     (mode == SpecMode::Mtp)
        //         ? (m_hasBuiltInMTP ? QStringLiteral("(built-in)") : mtpPath)
        //         : QStringLiteral("(ngram-simple)");
        emit specModeActiveChanged(static_cast<int>(mode));
        return;
      }
      qWarning() << "[SilverBrain] common_speculative_init returned nullptr";
      spec_init.reset();
      spec = nullptr;
    }
  } catch (const std::exception &e) {
    qWarning() << "[SilverBrain] Failed to init speculation:" << e.what();
    spec = nullptr;
    if (spec_init)
      spec_init.reset();
  }

  emit specModeActiveChanged(0);
}

void LlamaWorker::setSpeculationMode(int mode) {
  m_requestedMode = static_cast<SpecMode>(mode);

  if (!model) {           // модель ещё не загружена — просто запоминаем выбор
    emit specModeActiveChanged(mode);
    return;
  }
  // Сносим текущий спекулятор любого типа. Дёшево: MTP пересоздаётся
  // без перечитывания GGUF, у ngram состояния почти нет.
  if (spec) {
    common_speculative_free(spec);
    spec = nullptr;
  }
  if (spec_init) {
    spec_init.reset();
  }
  //currentMtpPath = "";

  if (m_requestedMode == SpecMode::Off) {
    qDebug() << "[SilverBrain] Speculation disabled by user";
    emit specModeActiveChanged(0);
    return;
  }
  initSpeculative(m_requestedMode, m_mtpDraftPath);
}


bool LlamaWorker::ensureLoaded() {
  if (model && context)
    return true;
  emit generationError(QStringLiteral("Model is not loaded"));
  return false;
}

bool LlamaWorker::load(const QString &modelPath, QString mmprojPath, int nCtx, int nGpuLayers)
{

  if (model && currentModelPath == modelPath) { // защита от повторной загрузки
    emit modelLoaded(true, {});
    return true;
  }

  // ГАРАНТИРОВАННАЯ ОЧИСТКА ПЕРЕД ЗАГРУЗКОЙ НОВОГО
  if (model) {
    unload();
  }

  stopRequested.store(false);

  llama_backend_init(); // один раз на процесс — вызов тут, где он единственный

  llama_model_params modelParams = llama_model_default_params();
  modelParams.n_gpu_layers = nGpuLayers; // задействовать GPU, если он есть =99
  modelParams.split_mode = LLAMA_SPLIT_MODE_LAYER; 
  // Сохраняем, какой бэкенд используется
  m_gpuEnabled = (modelParams.n_gpu_layers > 0);
  qDebug() << "[SilverBrain] Requesting n_gpu_layers =" << modelParams.n_gpu_layers
         << "split_mode =" << modelParams.split_mode
         << "gpu_enabled =" << m_gpuEnabled;

  modelParams.progress_callback = [](float progress, void *user) -> bool {
    auto *w = static_cast<LlamaWorker *>(user);
    emit w->loadProgress(progress);
    return !w->stopRequested.load();
  };
  modelParams.progress_callback_user_data = this;
  // 1. Определяем наличие встроенного MTP до загрузки модели.
  m_hasBuiltInMTP  = SpecAutoDetect::modelHasMTP(modelPath);
  modelParams.load_mtp = m_hasBuiltInMTP;

  QString plePath = SpecAutoDetect::findPleFile(modelPath);
  if (!plePath.isEmpty()) {
      QByteArray modelPathUtf8 = modelPath.toUtf8();
      QByteArray plePathUtf8 = plePath.toUtf8();

      const char * paths[] = {
          modelPathUtf8.constData(),
          plePathUtf8.constData()
      };

      model = llama_model_load_from_splits(paths, 2, modelParams);
      if (!model) {
        qWarning() << "[SilverBrain] PLE: split load failed for"
                   << plePath << "- falling back to single-file load";
      }
  } 
  if (!model) {
      model = llama_model_load_from_file(
          modelPath.toStdString().c_str(), modelParams);
  } 

  if (!model) {
    emit modelLoaded(false, QStringLiteral("Failed to load model"));
    return false;
  }
  vocab = llama_model_get_vocab(model);
    // в load(), после vocab:
  m_thinkOpenToken = m_thinkCloseToken = -1;
  auto resolveTok = [&](const char *s) -> llama_token {
    llama_token t[4];
    return llama_tokenize(vocab, s, std::strlen(s), t, 4, false, true) == 1
               ? t[0] : -1;
  };
  m_thinkOpenToken  = resolveTok("<think>");
  m_thinkCloseToken = resolveTok("</think>");
  qDebug() << "[SilverBrain] think tokens: open =" << m_thinkOpenToken
           << "close =" << m_thinkCloseToken;


  const llama_token eos = llama_vocab_eos(vocab);
  qDebug() << "[SilverBrain] EOS id =" << eos
           << "text =" << llama_vocab_get_text(vocab, eos);

  m_stopTokens.clear();
  // Формальный EOS из метаданных GGUF — как есть:
  if (const llama_token e = llama_vocab_eos(vocab); e >= 0)
    m_stopTokens.insert(e);
  // Плюс известные маркеры конца ответа: у разных сборок metadata
  // не совпадает с тем, что модель реально пишет.
  for (const char *s : {"<|EOT|>", "<|im_end|>", "<|endoftext|>",
                        "<|end_of_sentence|>"}) {
    llama_token buf[8];
    const int n = llama_tokenize(vocab, s, std::strlen(s), buf, 8,
                                 /*add_special=*/false, /*parse_special=*/true);
    if (n == 1)
      m_stopTokens.insert(buf[0]);
  }

  llama_context_params ctxParams = llama_context_default_params();
  ctxParams.n_ctx = static_cast<uint32_t>(nCtx);
  ctxParams.n_batch = 512;
  ctxParams.n_ubatch = 512;
  ctxParams.n_rs_seq = 64;  // MTP: rollback up to 5 speculative tokens, ngram до 48–64
  // ЯВНО ОТКЛЮЧАЕМ Flash Attention, чтобы избежать бага с fallback на CPU
  ctxParams.flash_attn_type = LLAMA_FLASH_ATTN_TYPE_DISABLED;  
  ctxParams.n_threads = std::max(1u, std::thread::hardware_concurrency());
  ctxParams.n_threads_batch = 15;

qDebug() << "[SilverBrain] Context flash_attn explicitly set to false, threads =" << ctxParams.n_threads
         << "threads_batch =" << ctxParams.n_threads_batch
         << "n_ctx =" << ctxParams.n_ctx
         << "n_batch =" << ctxParams.n_batch
         << "n_ubatch =" << ctxParams.n_ubatch
         << "n_rs_seq =" << ctxParams.n_rs_seq;
  context = llama_init_from_model(model, ctxParams);
  //..qDebug() << "[MTP] target n_rs_seq =" << llama_n_rs_seq(context);
  if (!context) {
    llama_model_free(model);
    model = nullptr;
    vocab = nullptr;
    emit modelLoaded(false, QStringLiteral("Failed to create context"));
    return false;
  }

  // =========================================================
  // АВТОМАТИЧЕСКИЙ ПОИСК MMPOJ С ПЕРЕБОРОМ КАНДИДАТОВ
  // =========================================================
  if (mmprojPath.isEmpty()) {
    auto candidates = MmprojAutoDetect::findCandidates(modelPath);

    for (const auto &cand : candidates) {

      mtmd_context_params mparams = mtmd_context_params_default();
      mparams.use_gpu = m_gpuEnabled;
      mparams.media_marker = mtmd_default_marker();
      
      qDebug() << "[SilverBrain] mmproj use_gpu ="
              << mparams.use_gpu
              << "(forced CPU test)";
      mtmd_context *trial =
          mtmd_init_from_file(cand.path.toStdString().c_str(), model, mparams);
      if (trial) {
        mctx = trial;
        mmprojPath = cand.path;
        qDebug() << "[SilverBrain] Successfully loaded mmproj:" << mmprojPath;
        break; // первый успешный — выходим из цикла
      } else {
        qDebug() << "[SilverBrain] Failed to load" << cand.path
                 << "(mismatch or error). Trying next...";
      }
    }

    if (mctx == nullptr) {
      qDebug() << "[SilverBrain] All candidates failed. Loading in text mode.";
    }
  }

  // =========================================================
  // подключение PLE файла, если есть
  // =========================================================
  //m_plePath = SpecAutoDetect::findPleFile(modelPath);
 
  // =========================================================
  // ЛОГИКА ВКЛЮЧЕНИЯ MTP (ВСТРОЕННЫЙ ИЛИ ВНЕШНИЙ)
  // =========================================================

  QString mtpPath;

  if (!m_hasBuiltInMTP)
    mtpPath = SpecAutoDetect::findDraft(modelPath);
  m_mtpDraftPath = mtpPath;

  // Доступность MTP — свойство модели: встроенная голова или внешний draft
  const bool mtpAvailable = m_hasBuiltInMTP || !mtpPath.isEmpty();
  emit mtpAvailableChanged(mtpAvailable);

  // Автовключение: пользователь ещё ничего не выбирал (Off), а MTP есть —
  // включаем MTP. Явный выбор «N-gram» или «Off» перезагрузкой не сбивается.
  if (m_requestedMode == SpecMode::Off) {
    m_requestedMode = mtpAvailable ? SpecMode::Mtp : SpecMode::NgramSimple;
    qDebug() << "[SilverBrain] Auto-selected"
             << (mtpAvailable ? "MTP" : "ngram-simple");
  }
  emit specRequestedChanged(static_cast<int>(m_requestedMode));
 
  initSpeculative(m_requestedMode, mtpPath); // Применяем РЕЖИМ, выбранный в комбобоксе

  // Сохраняем текущие пути в переменные класса (если они у вас есть)
  currentModelPath = modelPath;
  currentMmprojPath = mmprojPath;
  //currentMtpPath = mtpPath;

 // qDebug() << "[SilverBrain] ABOUT TO EMIT modelLoaded(true)"; // <-- ДОБАВИТЬ
  emit modelLoaded(true, QString()); // <-- ИСПРАВИТЬ {} на QString()
 // qDebug() << "[SilverBrain] EMITTED modelLoaded(true)"; // <-- ДОБАВИТЬ
  
  return true;
}

std::string LlamaWorker::buildPrompt() const {
  std::vector<llama_chat_message> msgs;
  msgs.reserve(history.size());
  for (const auto &[role, content, value, seq] : history) {
    if (role == "stats")
      continue; // статистику в контекст модели не отдаём
    msgs.push_back({role.c_str(), content.c_str()});
  }

  std::vector<char> buf(1 << 16);
  const char *tmpl = nullptr;

  // 1. Определяем имя модели из метаданных
  std::string modelName;
  modelName.resize(256);
  int len = llama_model_meta_val_str(model, "general.name", modelName.data(),
                                     modelName.size());
  if (len > 0) {
    modelName.resize(len);
  } else {
    modelName = "unknown";
  }

  // Приводим к нижнему регистру для надежного поиска
  std::string lowerName = modelName;
  std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(),
                 ::tolower);

  // // 2. Логика выбора шаблона
  bool isQwenFamily = (lowerName.find("qwen") != std::string::npos ||
                       lowerName.find("qwythos") != std::string::npos);


  if (llama_model_meta_val_str(model, "tokenizer.chat_template", buf.data(),
                               buf.size()) > 0) {
    tmpl = buf.data();
  } else {
    tmpl = kChatMLTemplate;
  }
  if constexpr (kDebugTokens) {
    qDebug().noquote() << "[ChatTemplate] Source:"
                      << (isQwenFamily ? "forced ChatML" : "GGUF/fallback")
                      << "\n[ChatTemplate] Length:" << strlen(tmpl)
                      << "\n[ChatTemplate] Full template:\n"
                      << QString::fromUtf8(tmpl);
  }
 
  // 3. Пробуем применить выбранный шаблон
  int32_t n = llama_chat_apply_template(tmpl, msgs.data(), msgs.size(), true,
                                        nullptr, 0);
  if constexpr (kDebugTokens) {
     fprintf(stderr,
        "[ChatTemplate] GGUF apply result: n=%d, template_len=%zu\n",
        n, strlen(tmpl));   
  }                                
  // 4. Если даже выбранный шаблон не сработал (крайне редкий случай), пробуем
  // Gemma как последний шанс
  if (n < 0) {
    if constexpr (kDebugTokens) {
      fprintf(stderr,
            "[ChatTemplate] GGUF template rejected; switching to Gemma fallback\n");
    }
    tmpl = kGemmaTemplate;
    n = llama_chat_apply_template(tmpl, msgs.data(), msgs.size(), true, nullptr, 0);
  }

  if (n < 0) {
    fprintf(stderr, "[buildPrompt] FATAL: All chat templates failed!\n");
    return {};
  }

  // 5. Формируем итоговую строку
  std::string out(static_cast<size_t>(n), '\0');
  llama_chat_apply_template(tmpl, msgs.data(), msgs.size(), true, out.data(),
                            n);
  // === НОВАЯ ОТЛАДКА: показываем ВСЮ историю и итоговый промпт ===
  if constexpr (kDebugTokens) {
    qDebug() << "\n========== BUILD PROMPT DEBUG ==========";
    qDebug() << "History size:" << history.size();
    for (size_t i = 0; i < history.size(); ++i) {
      qDebug() << "[" << i << "] role:" << QString::fromStdString(history[i].role)
        << "content length:" << history[i].text.length()
        << "preview:" << QString::fromStdString(history[i].text).left(100);
    }
    qDebug() << "\nFinal rendered prompt length:" << out.size();
    qDebug() << "Final rendered prompt:\n" << QString::fromStdString(out);
    qDebug() << "========================================\n";
  }   
  return out;
}

void LlamaWorker::generateAsync(const QString &prompt, const QString &imagePath,
                                bool isContinuation,
                                float temperature, float repeatPenalty,
                                float presencePenalty, float frequencyPenalty)
{
    if (!ensureLoaded())
        return;
    bool toolCallPossible = false;
    m_genClock.start();
    m_statsClock.start();
    m_decodedTotal = 0;

    // 2. Подготовка состояния генерации
    // ИСПРАВЛЕНИЕ: Добавляем в историю только если промпт не пустой, и делаем это ОДИН раз.
    std::string userText = prompt.toStdString();

    // 1. Инициализация сэмплера
    if (!isContinuation) {          // пересоздаём только на новом ходе
      if (sampler)
          common_sampler_free(sampler);

      common_params_sampling samplingParams;
      samplingParams.temp = temperature;
      samplingParams.penalty_repeat = repeatPenalty;
      samplingParams.penalty_freq = frequencyPenalty;
      samplingParams.penalty_present = presencePenalty;
      samplingParams.samplers.clear();

      if (repeatPenalty != 1.0f || presencePenalty != 0.0f || frequencyPenalty != 0.0f) {
          samplingParams.samplers.push_back(COMMON_SAMPLER_TYPE_PENALTIES);
      }
      samplingParams.samplers.push_back(COMMON_SAMPLER_TYPE_TEMPERATURE);
      sampler = common_sampler_init(model, samplingParams);

      // ГАРАНТИРУЕМ наличие системного промпта в самом начале истории.
      // Это критически важно для первого старта или после clearHistory().
      if (history.empty() || history.front().role != "system") {
          history.insert(history.begin(), kSystemMessage);
      }

      m_autoContinueCount = 0;   // новый ход пользователя — счётчик заново
      m_segmentBuffer.clear();    // новый вопрос — начинаем новый ответ
      m_totalTokens = 0;

      toolCallEmitted = false;
      stopRequested.store(false);
      m_lastStatsBucket = -1;
    }


    if (!prompt.isEmpty()) {

      // === ДИНАМИЧЕСКАЯ ИНЪЕКЦИЯ ИНСТРУМЕНТОВ ===
      QString dynamicToolPrompt = "";
      QString lowerPrompt = prompt.toLower();
      bool toolsNeeded = false;

      for (const auto& tool : kAvailableTools) {
        for (const auto& trigger : tool.triggers) {
          if (lowerPrompt.contains(trigger.toLower())) {
            QString instr = toolInstruction(tool);
            dynamicToolPrompt += "--- DYNAMIC TOOL INSTRUCTIONS ---\n" + instr + "\n";
            toolsNeeded = true;
            break;
          }
        }
      }

      // Если инструменты нужны, добавляем их инструкцию как отдельное "system" 
      // сообщение ПРЯМО ПЕРЕД сообщением пользователя. 
      // Шаблон llama_chat_apply_template (ChatML/Qwen) корректно это обработает.
      if (toolsNeeded) {
        qDebug() << "[SilverBrain] Injecting dynamic tool instructions for this turn.";
        history.emplace_back("system", dynamicToolPrompt.toStdString(), 0, static_cast<int>(history.size()));
      }
      // ============================================
      history.emplace_back("user", userText);
    }
    
  

    const int32_t nCtx = static_cast<int32_t>(llama_n_ctx(context));
    llama_pos nextPos = usedTokens(context);
    int32_t nPromptTokens = 0;
    double promptSec = 0.0;

    const auto promptStart = std::chrono::steady_clock::now();
    const auto genStart = std::chrono::steady_clock::now();

    mtmd_bitmap *bmp = nullptr;
    bool hasImage = !imagePath.isEmpty();
    llama_seq_id seq_id = 0;
    llama_token id_last = 0;
    llama_tokens prompt_tokens;

    // 3. Обработка промпта (выбор ветки)
    if (!isContinuation) {
      bool promptOk = false;
      if (hasImage) {
          // Превью для истории чата: 96 px по вертикали, гладкое масштабирование.
          // Делаем до токенизации — быстрое (~десятки мс) и путь ещё точно жив
          //emit imageReceived(imagePath);  
          promptOk = processImagePrompt(imagePath, userText, nCtx, nextPos,
                                        nPromptTokens, promptSec, promptStart, bmp,
                                        spec ? &prompt_tokens : nullptr,
                                        spec ? &id_last : nullptr);
      } else {
          if (prompt.isEmpty() && history.empty()) {
              emit generationError(QStringLiteral("Empty request"));
              return;
          }
          promptOk = processTextPrompt(userText, nCtx, nextPos, nPromptTokens,
                                      promptSec, promptStart,
                                      spec ? &prompt_tokens : nullptr,
                                      spec ? &id_last : nullptr);
      }

      if (!promptOk)
          return; // Ошибка уже заэмитчена внутри функций
          
      m_chainStart = std::chrono::steady_clock::now();  // начало всей цепочки
      emit generationStarted();   // QML создаёт якорь — один раз на цепочку
      emit liveStats(0, 0.0, static_cast<int>(nCtx - usedTokens(context)));
    }



    // 4. Цикл генерации
    std::string full = "";
    std::string pending = "";
    int nGen = 0;
    bool finish_requested = false; // Вынесли объявление выше, чтобы использовать в обеих ветках

    if (isContinuation && stopRequested.load()) {
      // пользователь нажал Stop между сегментами —
      // финализируем накопленное как обычный конец
      finalizeGeneration(full, pending, nGen, genStart, false);
      return;
    }
   
    if (!isContinuation)
      channelHold.clear();
  
    if (spec && isContinuation) {
        qDebug() << "[SilverBrain] Speculation skipped: continuation (no prompt rebuild)";
    } else if (spec && prompt_tokens.empty()) {
        qDebug() << "[SilverBrain] Speculation skipped: no token array for image prompt";
    }

    if (spec && !prompt_tokens.empty()) {
        // --- ВЕТКА SPECULATIVE DECODING ---
        qDebug() << "[SilverBrain] Using speculative decoding, mode ="
                 << (m_activeMode == SpecMode::Mtp ? "MTP" : "ngram");

        common_speculative_begin(spec, seq_id, prompt_tokens);

     //   qDebug() << "[FLOWDBG] AFTER speculative_begin\n";


        llama_tokens draft;
        int n_past = hasImage
            ? static_cast<int>(usedTokens(context)) - 1   // позиция последнего текстового токена
            : static_cast<int>(prompt_tokens.size());

        // Картинка: eval_chunks декодировал якорь в позицию U-1.
        // Для семантики текстового пути ("KV содержит 0..U-2, якорь
        // декодирует verify-батч") освобождаем эту ячейку —
        // пере-декодирование в занятую ячейку llama_decode не прощает.
        if (hasImage) {
            llama_memory_seq_rm(llama_get_memory(context), seq_id, n_past, -1);
        }
    
        // qDebug() <<
        //   "[FLOWDBG] BEFORE while: nGen=" << nGen << "max =" << kMaxNewTokens << "stop ="
        //   << (int)stopRequested.load() << "finish =" << (int)finish_requested;

        
        while (nGen < kMaxNewTokens && !stopRequested.load() && !finish_requested) {

            //fprintf(stderr,
            //  "[FLOWDBG] ENTER while: nGen=%d stop=%d finish=%d\n",
            //  nGen, (int)stopRequested.load(), (int)finish_requested);
            //fflush(stderr);

            const int32_t rsBudget = llama_n_rs_seq(context) - 2;
            int n_draft_max = std::max(
                std::min({nCtx - n_past - 2, kMaxNewTokens - nGen - 1, rsBudget}), 0
            );
            common_speculative_get_draft_params(spec, seq_id) = {
                true, n_draft_max, n_past, id_last, &prompt_tokens, &draft};

            llama_pos dft_pos_max_before = 0;
            llama_memory_t mem_dft = nullptr;
            if (spec_init) {   // только MTP имеет draft-контекст
                mem_dft = llama_get_memory(spec_init->context());
                dft_pos_max_before = llama_memory_seq_pos_max(mem_dft, seq_id);
            }

            // qDebug() <<
            //   "[FLOWDBG] BEFORE draft: n_draft_max=" << n_draft_max << "n_past ="
            //   << n_past << "id_last=" << (int)id_last << "draft_size = " << draft.size();

            common_speculative_draft(spec);

            // qDebug() << "[FLOWDBG] AFTER draft:"
            //   << "draft_size=" << draft.size()
            //   << "n_draft_max=" << n_draft_max
            //   << "n_past=" << n_past;
            
            // Откатываем draft-KV к состоянию до генерации черновика
            if (spec_init && dft_pos_max_before >= 0) {
                llama_memory_seq_rm(mem_dft, seq_id, dft_pos_max_before + 1, -1);
            }

            common_batch batch_tgt(context);
            batch_tgt.add(id_last, n_past++, seq_id, true);

            for (size_t i = 0; i < draft.size(); ++i) {
                batch_tgt.add(draft[i], n_past + static_cast<int>(i), seq_id, true);
            }

            // qDebug() << "[SilverBrain] verify: n_past =" << n_past
            //         << "| nextPos =" << nextPos
            //         << "| used =" << usedTokens(context)
            //         << "| id_last =" << id_last
            //         << "| ptoks =" << prompt_tokens.size()
            //         << "| draft =" << draft.size();


            if (llama_process(context, LLAMA_PROCESS_TYPE_DECODE, batch_tgt.get()) != 0) {
                emit generationError(QStringLiteral("Speculative verification failed"));
                return;
            }
            
            if (spec_init && !common_speculative_process(spec, batch_tgt)) {
                emit generationError(QStringLiteral("Speculative batch processing failed"));
                return;
            }

            std::vector<int> idxs;
            idxs.reserve(draft.size() + 1);
            for (size_t i = 0; i <= draft.size(); ++i) {
                idxs.push_back(static_cast<int>(i));
            }

            auto accepted_ids = common_sampler_sample_and_accept_n(
                sampler, context, idxs, draft, false);

            //qDebug() << "[VERIFYDBG] accepted_ids.size() =" << accepted_ids.size();

            for (size_t i = 0; i < accepted_ids.size(); ++i) {
              const llama_token id = accepted_ids[i];

              char piece[256] = {};
              const int n = llama_token_to_piece(
                  vocab, id, piece, sizeof(piece), 0, true
              );

              const char * token_text = llama_vocab_get_text(vocab, id);
              const auto token_attr = llama_vocab_get_attr(vocab, id);

              // if (i < 10) {
              //   qDebug() << "[TOKENDBG]"
              //         << "id=" << id
              //         << "text=" << (token_text ? token_text : "<null>")
              //         << "attr=" << static_cast<int>(token_attr)
              //         << "control=" << ((token_attr & LLAMA_TOKEN_ATTR_CONTROL) != 0)
              //         << "unused=" << ((token_attr & LLAMA_TOKEN_ATTR_UNUSED) != 0)
              //         << "byte=" << ((token_attr & LLAMA_TOKEN_ATTR_BYTE) != 0)
              //         << "EOG=" << llama_vocab_is_eog(vocab, id);
              // }

            }

            if (accepted_ids.empty()) {
                emit generationError(QStringLiteral("No tokens accepted in speculative step"));
                return;
            }

            // Сообщаем speculative subsystem о принятых draft-токенах.
            common_speculative_accept(spec, seq_id, static_cast<uint16_t>(accepted_ids.size() - 1));

            // Обновляем историю и последний токен.
            for (size_t i = 0; i < accepted_ids.size(); ++i) {
                prompt_tokens.push_back(id_last);
                id_last = accepted_ids[i];

                // qDebug() << "[VERIFYDBG] handleAcceptedToken:"
                //   << "id_last =" << id_last
                //   << "nGen before =" << nGen
                //   << "full.size =" << full.size();
                
                const bool token_finished =
                  handleAcceptedToken(id_last, full, pending, nGen);

                // qDebug() << "[VERIFYDBG] handleAcceptedToken returned:"
                //   << token_finished
                //   << "nGen after =" << nGen
                //   << "full.size =" << full.size();

                if (token_finished) {
                  finish_requested = true;
                  break;
                }

                    // Быстрая проверка: есть ли '{' в последних 50 символах?
                if (!toolCallPossible && full.size() > 0) {
                    // Проверяем только последний токен
                    char piece[64];
                    int n = llama_token_to_piece(vocab, id_last, piece, sizeof(piece), 0, true);
                    if (n > 0 && memchr(piece, '{', n) != nullptr) {
                        toolCallPossible = true;
                    }
                }

                // === НОВАЯ ЛОГИКА: ПРОВЕРКА НА TOOL CALL (SPECULATIVE) ===
//                QString toolName, toolArgs;
                // Полную проверку делаем только если '{' появился
                //if (toolCallPossible) {
                //  if (checkForToolCall(full, toolName, toolArgs)) {
                //    if (!toolCallEmitted) { 
                //      qDebug() << "[SilverBrain] Tool call detected (Speculative):" << toolName << toolArgs;
                //      emit toolCallRequested(toolName, toolArgs);
                //      toolCallEmitted = true;
                //      finish_requested = true;
                //      break; // Прерываем внутренний цикл, внешний прервется из-за !finish_requested
                //    }
                //  }
                //}
                // ============================================================
            }

            // Учитываем только принятые draft-токены.
            n_past += static_cast<int>(accepted_ids.size()) - 1;
            draft.clear();

            // qDebug() << "[FLOWDBG] AFTER accepted:"
            //   << "accepted=" << accepted_ids.size()
            //   << "n_past=" << n_past
            //   << "nGen=" << nGen
            //   << "stop=" << stopRequested.load()
            //   << "finish=" << finish_requested;

            // Удаляем из KV cache отвергнутые токены.
            auto * mem_tgt = llama_get_memory(context);

            // qDebug() << "[FLOWDBG] TARGET BEFORE ROLLBACK:"
            //   << "n_past=" << n_past
            //   << "seq=" << seq_id
            //   << "pos_min=" << llama_memory_seq_pos_min(mem_tgt, seq_id)
            //   << "pos_max=" << llama_memory_seq_pos_max(mem_tgt, seq_id)
            //   << "usedTokens=" << usedTokens(context);

            const bool tgt_rm = llama_memory_seq_rm(mem_tgt, seq_id, n_past, -1);

            // qDebug() << "[FLOWDBG] TARGET AFTER ROLLBACK:"
            //   << "result=" << tgt_rm
            //   << "pos_min=" << llama_memory_seq_pos_min(mem_tgt, seq_id)
            //   << "pos_max=" << llama_memory_seq_pos_max(mem_tgt, seq_id);

            if (!tgt_rm) {
              if constexpr (kDebugTokens) {
                qWarning() << "[SilverBrain] Target rollback REFUSED at n_past ="
                  << n_past << ", n_rs_seq =" << llama_n_rs_seq(context)
                  << "- stopping generation to avoid corrupted state";
              }
              break;
            }

            if (spec_init && spec_init->context()) {
              auto* mem_dft = llama_get_memory(spec_init->context());

              const bool draft_rb = llama_memory_seq_rm(
                mem_dft, seq_id, n_past, -1
              );

              // qDebug() << "[FLOWDBG] DRAFT ROLLBACK:"
              //   << "result=" << draft_rb
              //   << "pos_max=" << llama_memory_seq_pos_max(mem_dft, seq_id);

              if (!draft_rb) {
                if constexpr (kDebugTokens) {
                  qWarning() << "[SilverBrain] Draft rollback REFUSED at n_past =" << n_past;
                }
              }
            }

            emitGenerationStats(nGen, genStart);

            // qDebug() << "[FLOWDBG] END ITERATION:"
            //   << "nGen=" << nGen
            //   << "n_past=" << n_past
            //   << "stop=" << stopRequested.load()
            //   << "finish=" << finish_requested;

        } // while (nGen < kMaxNewTokens && !stopRequested.load() && !finish_requested)
        if constexpr (kDebugTokens) {
          qDebug() << "[SilverBrain] Speculative decoding completed. Generated" << nGen << "tokens";
        }
    } else {
        // --- ВЕТКА ОБЫЧНОЙ ГЕНЕРАЦИИ ---
        for (int i = 0; i < kMaxNewTokens; ++i) {
            if (stopRequested.load()) {
                fprintf(stderr, "[Generation] Stop requested by user, i=%d\n", i);
                stopRequested.store(false);
                finish_requested = true;
                break;
            }

            llama_token tok = common_sampler_sample(sampler, context, -1);
            common_sampler_accept(sampler, tok, true);

            if (handleAcceptedToken(tok, full, pending, nGen)) {
                finish_requested = true;
                break;
            }

            // === НОВАЯ ЛОГИКА: ПРОВЕРКА НА TOOL CALL (STANDARD) ===
            //QString toolName, toolArgs;
            //if (checkForToolCall(full, toolName, toolArgs)) {
            //    if constexpr (kDebugTokens) {
            //      qDebug() << "[SilverBrain] Tool call detected (Standard):" << toolName << toolArgs;
            //    }
            //    emit toolCallRequested(toolName, toolArgs);
            //    toolCallEmitted = true;
            //    finish_requested = true;
            //    break;
            //}
            // ========================================================

            if (!decodeTokens(context, &tok, 1, nextPos)) {
                emit generationError(QStringLiteral("llama_process failed"));
                finish_requested = true;
                break;
            }
            ++nextPos;
            emitGenerationStats(nGen, genStart);
        }
    }

    // Обрыв по лимиту: лимит исчерпан, но ни EOS, ни tool call, ни Stop не случились.
    // (в стандартной ветке stopRequested уже перевёл finish_requested в true)
    const bool hitTokenLimit = (nGen >= kMaxNewTokens) && !finish_requested;
    const bool isSegment = hitTokenLimit && (m_autoContinueCount < kMaxAutoContinues);

    // 5. Сохраняем копию полного текста ДО финализации для диагностики и поиска инструментов
    std::string rawFullText = full;

    if constexpr (kDebugTokens) {
      qDebug() << "[SilverBrain] Raw full text length:" << rawFullText.length();
      qDebug() << "[SilverBrain] Raw tail:" << QString::fromStdString(rawFullText).right(300);
    }

    finalizeGeneration(full, pending, nGen, genStart, isSegment);

    // 6. ПОСТ-ПРОВЕРКА: если модель завершила генерацию (EOG), 
    qDebug() << "[SilverBrain] Post-check: full length =" << full.length()
            << "tail:" << QString::fromStdString(full).right(200);

    // но в финальном тексте есть tool call — активируем его.
    // Это нужно, потому что handleAcceptedToken прерывает цикл до checkForToolCall.
    // пост-проверка tool call — как было, но только на финальном тексте
    if (!isSegment) {
      QString toolName, toolArgs;
      // Отладка: показываем, что именно передаем в парсер
      if constexpr (kDebugTokens) {
        qDebug() << "[SilverBrain] Post-check: Attempting to parse rawFullText...";
      }
      if (checkForToolCall(rawFullText, toolName, toolArgs)) {
        if (!toolCallEmitted) {  
          qDebug() << "[SilverBrain] Tool call detected in FINAL text:" << toolName;
          emit toolCallRequested(toolName, toolArgs);
          toolCallEmitted = true;
        }
      }
      else {
        if constexpr (kDebugTokens) {
          qDebug() << "[SilverBrain] No tool call found in post-check.";
        }
      }
    }

    if (hitTokenLimit) {
      if (m_autoContinueCount < kMaxAutoContinues) {
        ++m_autoContinueCount;
        qDebug() << "[SilverBrain] Token limit hit, auto-continue"
                << m_autoContinueCount << "/" << kMaxAutoContinues;
        QMetaObject::invokeMethod(this, "generateAsync",
            Qt::QueuedConnection,
            Q_ARG(QString, QString()),
            Q_ARG(QString, QString()),
            Q_ARG(bool, true),
            Q_ARG(float, temperature),
            Q_ARG(float, repeatPenalty),
            Q_ARG(float, presencePenalty),
            Q_ARG(float, frequencyPenalty));
        return;
      }
      // Счётчик исчерпан — это уже финал (finalizeGeneration отработал
      // с isSegment=false и записал историю). Остаётся предупредить и прибраться.
      emit statsAppended(QStringLiteral("⚠ Limit of auto-continue is ended — the answer is cutted"));
      m_segmentBuffer.clear();
      m_totalTokens = 0;
      return;      
    }
    // нормальный конец — сброс счётчика
    m_autoContinueCount = 0;
    m_segmentBuffer.clear();   // ответ завершён — буфер отработал
}

bool LlamaWorker::saveHistory(const QString &path) {
  QJsonArray arr;
  for (const auto &m : history) {
    QJsonObject o;
    o["role"] = QString::fromStdString(m.role);
    o["text"] = QString::fromStdString(m.text);
    arr.append(o);
  }
  qDebug() << "[SilverBrain] saveHistory called:" << path;
  QJsonObject root;
  root["version"] = 1; // должен совпадать с проверкой в loadHistory
  root["messages"] = arr;

  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    emit historySaved(false);
    return false;
  }
  f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
  f.close();

  emit historySaved(true);
  return true;
}


bool LlamaWorker::loadHistory(const QString &path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return false;

  const QByteArray raw = f.readAll();
  QJsonParseError perr;
  const QJsonDocument doc = QJsonDocument::fromJson(raw, &perr);
  if (doc.isNull() || !doc.isObject()) {
    emit historyLoaded(false);
    emit generationError(
        QStringLiteral("Not a chat history file: %1").arg(perr.errorString()));
    return false;
  }

  // Пункт 3: версия нового JSON-формата
  const QJsonObject root = doc.object();
  const int ver = root["version"].toInt(1);
  if (ver != 1) {
    emit generationError(
        QStringLiteral("Unsupported history version: %1").arg(ver));
    emit historyLoaded(false);
    return false;
  }

  const auto arr = root["messages"].toArray();
  if (arr.isEmpty()) {
    emit generationError(QStringLiteral("History file contains no messages"));
    emit historyLoaded(false);
    return false;
  }

  history.clear();
  history.reserve(static_cast<size_t>(arr.size()));
  for (const auto &v : arr) {
    const auto o = v.toObject();
    history.push_back({o["role"].toString().toStdString(),
                       o["text"].toString().toStdString()});
  }
  if (history.front().role != "system")
    history.insert(history.begin(), kSystemMessage);

  if (context)
    llama_memory_clear(llama_get_memory(context), true);

  emit historyRestored(historyToVariant());
  emit historyLoaded(true);
  return true;
}


QVariantList LlamaWorker::historyToVariant() const {
  QVariantList out;
  out.reserve(static_cast<int>(history.size()));
  for (const auto &[role, text, rate, seq] : history) {
    QVariantMap m;
    m["role"] = QString::fromStdString(role);
    m["text"] = QString::fromStdString(text);
    out.append(m);
  }
  return out;
}

void LlamaWorker::unload() {
  // 1. Останавливаем любые текущие вычисления
  stopRequested.store(true);

  if (sampler) {
    common_sampler_free(sampler);
    sampler = nullptr;
  }

  // 2. Освобождаем контекст проектора
  if (mctx) {
    mtmd_free(mctx);
    mctx = nullptr;
  }

  // 3. Освобождаем контекст и модель llama.cpp
  if (context) {
    llama_free(context);
    context = nullptr;
  }
  if (model) {
    llama_model_free(model);
    model = nullptr;
    vocab = nullptr;
  }
  // 4. Освобождаем спекуляции
  if (spec) {
    common_speculative_free(spec);
    spec = nullptr;
  }
  if (spec_init) {
    spec_init.reset();   // draft-модель/контекст не переживают выгрузку
  }

  // 5. Сбрасываем внутренние переменные состояния
  currentModelPath = "";
  currentMmprojPath = "";
  //currentMtpPath = "";

  emit modelUnloaded(); // Сигнал в QML, что можно обновить UI (например, скрыть
                        // кнопку "Загрузить изображение")
  emit mtpAvailableChanged(false);
  emit specModeActiveChanged(0);                   
}

bool LlamaWorker::processImagePrompt(
    const QString &imagePath, const std::string &userText, int32_t nCtx,
    llama_pos &nextPos, int32_t &nPromptTokens, double &promptSec,
    const std::chrono::steady_clock::time_point &promptStart,
    mtmd_bitmap *&bmp,
    llama_tokens *prompt_tokens,   
    llama_token *id_last) {
  if (!mctx) {
    emit generationError(QStringLiteral("mmproj is not loaded"));
    return false;
  }

  QImage img(imagePath);
  if (img.isNull()) {
    emit generationError(QStringLiteral("Cannot decode image"));
    return false;
  }

  QImage rgb = img.convertToFormat(QImage::Format_RGB888);
  if (rgb.width() <= 0 || rgb.height() <= 0) {
    emit generationError(QStringLiteral("Empty image"));
    return false;
  }

  const int w = rgb.width();
  const int h = rgb.height();
  std::vector<unsigned char> packed(static_cast<size_t>(w) * h * 3);
  for (int y = 0; y < h; ++y) {
    memcpy(packed.data() + static_cast<size_t>(y) * w * 3, rgb.constScanLine(y),
           static_cast<size_t>(w) * 3);
  }

  bmp = mtmd_bitmap_init(static_cast<uint32_t>(w), static_cast<uint32_t>(h),
                         packed.data());
  if (!bmp) {
    emit generationError(QStringLiteral("Failed to create bitmap"));
    return false;
  }

  mtmd_context_params mparams = mtmd_context_params_default();
  mparams.use_gpu = m_gpuEnabled;  
  mparams.media_marker = mtmd_default_marker();

  history.back().text += " " + std::string(mtmd_get_marker(mctx));
  const std::string formatted = buildPrompt();
  history.back().text = userText; // маркер из истории убрали

  if (formatted.empty()) {
    mtmd_bitmap_free(bmp);
    bmp = nullptr;
    emit generationError(QStringLiteral("Failed to build chat template"));
    return false;
  }

  const bool hasSystem = !history.empty() && history.front().role == "system";
  const bool firstTurn = (history.size() == (hasSystem ? 2u : 1u));
  const bool addSpecial = firstTurn && formatted.rfind("<bos>", 0) != 0;

  mtmd_input_text text{};
  text.text = formatted.c_str();
  text.text_len = formatted.size();
  text.add_special = addSpecial;
  text.parse_special = true;

  mtmd_input_chunks *chunks = mtmd_input_chunks_init();
  const mtmd_bitmap *bitmaps[1] = {bmp};

  if (mtmd_tokenize(mctx, chunks, &text, bitmaps, 1) != 0) {
    mtmd_bitmap_free(bmp);
    bmp = nullptr;
    mtmd_input_chunks_free(chunks);
    emit generationError(QStringLiteral("mtmd_tokenize failed"));
    return false;
  }
  if (prompt_tokens) {
    prompt_tokens->clear();
    for (size_t i = 0; i < mtmd_input_chunks_size(chunks); ++i) {
      const mtmd_input_chunk *chunk = mtmd_input_chunks_get(chunks, i);
      if (mtmd_input_chunk_get_type(chunk) != MTMD_INPUT_CHUNK_TYPE_TEXT)
        continue; // image-чанк: реальные token id отсутствуют
      size_t n_tok = 0;
      const llama_token *toks =
          mtmd_input_chunk_get_tokens_text(chunk, &n_tok);
      if (toks && n_tok)
        prompt_tokens->insert(prompt_tokens->end(), toks, toks + n_tok);
    }
    if (id_last && !prompt_tokens->empty())
      *id_last = prompt_tokens->back(); // последний токен заголовка assistant
      prompt_tokens->pop_back(); 
  }


  mtmd_bitmap_free(bmp);
  bmp = nullptr; // данные уже скопированы в чанки

  size_t total = 0;
  for (size_t i = 0; i < mtmd_input_chunks_size(chunks); ++i) {
    total += mtmd_input_chunk_get_n_tokens(mtmd_input_chunks_get(chunks, i));
  }

  nPromptTokens = static_cast<int32_t>(total);
  if (static_cast<int64_t>(total) + kMaxNewTokens > nCtx - kCtxReserve) {
    mtmd_input_chunks_free(chunks);
    emit generationError(
        QStringLiteral("Prompt with image too long: %1 tokens, ctx %2")
            .arg(total)
            .arg(nCtx));
    return false;
  }

  llama_memory_clear(llama_get_memory(context), true);
  llama_pos nPast = 0;
  const int32_t nBatch = static_cast<int32_t>(llama_n_batch(context));

  emit promptProgress(0);
  if (mtmd_helper_eval_chunks(mctx, context, chunks, 0, 0, nBatch, true,
                              &nPast) != 0) {
    mtmd_input_chunks_free(chunks);
    emit generationError(QStringLiteral("Image eval failed"));
    return false;
  }

  emit promptProgress(100);
  nextPos = usedTokens(context);
  promptSec = std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                            promptStart)
                  .count();

  int32_t freeCells =
      static_cast<int32_t>(llama_n_ctx(context)) - usedTokens(context);
  emit contextFree(freeCells);
  mtmd_input_chunks_free(chunks);

  return true;
}


bool LlamaWorker::processTextPrompt(
    const std::string &userText, int32_t nCtx, llama_pos &nextPos,
    int32_t &nPromptTokens, double &promptSec,
    const std::chrono::steady_clock::time_point &promptStart,
    llama_tokens *specPrompt,
    llama_token *specLast)
{
    std::vector<llama_token> tokens;

    while (true) {
        const std::string formatted = buildPrompt();

        if (formatted.empty()) {
            emit generationError(
                QStringLiteral("Failed to build chat template"));
            return false;
        }

        const bool hasSystem =
            !history.empty() && history.front().role == "system";
        const bool firstTurn =
            (history.size() == (hasSystem ? 2u : 1u));
        const bool addSpecial =
            firstTurn && formatted.rfind("<bos>", 0) != 0;

        tokens.resize(formatted.size() + 2);

        int n = llama_tokenize(
            vocab, formatted.c_str(),
            static_cast<int32_t>(formatted.size()),
            tokens.data(), static_cast<int32_t>(tokens.size()),
            addSpecial, true);

        if (n < 0) {
            tokens.resize(static_cast<size_t>(-n));

            n = llama_tokenize(
                vocab, formatted.c_str(),
                static_cast<int32_t>(formatted.size()),
                tokens.data(), static_cast<int32_t>(tokens.size()),
                addSpecial, true);

            if (n < 0) {
                emit generationError(
                    QStringLiteral("Tokenization failed"));
                return false;
            }
        }

        if (n == 0) {
            emit generationError(
                QStringLiteral("Empty prompt after template"));
            return false;
        }

        tokens.resize(static_cast<size_t>(n));

        const int64_t maxNew = kMaxNewTokens;

        if (static_cast<int64_t>(n) + maxNew <= nCtx - kCtxReserve) {
            break;
        }

        if (history.size() <= 1) {
            emit generationError(
                QStringLiteral("Prompt too long: %1 tokens, ctx %2")
                    .arg(n)
                    .arg(nCtx));
            return false;
        }

        const size_t eraseFrom =
            (history.front().role == "system") ? 1 : 0;

        history.erase(
            history.begin() + static_cast<long>(eraseFrom));
    }

    llama_memory_clear(llama_get_memory(context), true);
    if (specPrompt && specLast && spec_init) {
        llama_memory_clear(
            llama_get_memory(spec_init->context()), true);
    }
    nextPos = 0;

    const int32_t nBatch =
        static_cast<int32_t>(llama_n_batch(context));
    const int32_t nTok =
        static_cast<int32_t>(tokens.size());

    if (specPrompt && specLast) {
        // MTP: последний prompt token остаётся для speculative loop.
        if (nTok < 2) {
            emit generationError(
                QStringLiteral("Prompt is too short for speculative decoding"));
            return false;
        }

        specPrompt->assign(tokens.begin(), tokens.end() - 1);
        *specLast = tokens.back();

        common_batch batch_prompt(context);

        // MTP: последний prompt token остаётся для speculative loop.
        if (nTok < 2) {
            emit generationError(
                QStringLiteral("Prompt is too short for speculative decoding"));
            return false;
        }

        specPrompt->assign(tokens.begin(), tokens.end() - 1);
        *specLast = tokens.back();

        const int32_t nPrefill = nTok - 1;

        // Target и MTP обрабатывают prompt синхронными частями.
        for (int32_t pos = 0; pos < nPrefill;) {
            const int32_t chunk =
                std::min(nBatch, nPrefill - pos);

            common_batch batch_prompt(context);

            for (int32_t i = 0; i < chunk; ++i) {
                batch_prompt.add(
                    tokens[pos + i],
                    pos + i,
                    0,
                    false);
            }

            if (llama_process(
                    context,
                    LLAMA_PROCESS_TYPE_DECODE,
                    batch_prompt.get()) != 0) {
                emit generationError(
                    QStringLiteral("Prompt processing failed"));
                return false;
            }

            // Затем соответствующая часть для MTP. (у ngram draft-контекста нет).
            if (spec_init && !common_speculative_process(spec, batch_prompt)) {
                emit generationError(
                    QStringLiteral("Failed to process speculative prompt"));
                return false;
            }

            pos += chunk;
            emit promptProgress(
                static_cast<int>(
                    (static_cast<double>(pos) / nTok) * 100.0));
            
            if (m_statsClock.elapsed() >= 500) {
                m_statsClock.restart();
                // Префилл: токены ответа ещё не генерировались, показываем только
                // свободный контекст; скорость и счётчик — нулевые.
                emit liveStats(0, 0.0,
                              static_cast<int>(nCtx - usedTokens(context)));
            }      
        }
        nextPos = nTok - 1;

    } else {
        // Обычный режим: обрабатываем весь prompt частями.
        emit promptProgress(0);
        for (int32_t pos = 0; pos < nTok;) {
            const int32_t chunk =
                std::min(nBatch, nTok - pos);

            if (!decodeTokens(
                    context, tokens.data() + pos,
                    chunk, nextPos)) {
                emit generationError(
                    QStringLiteral("llama_process failed"));
                return false;
            }

            nextPos += chunk;
            pos += chunk;

            emit promptProgress(
                static_cast<int>(
                    (static_cast<double>(pos) / nTok) * 100.0));

            if (m_statsClock.elapsed() >= 500) {
                m_statsClock.restart();
                // Префилл: токены ответа ещё не генерировались, показываем только
                // свободный контекст; скорость и счётчик — нулевые.
                emit liveStats(0, 0.0,
                              static_cast<int>(nCtx - usedTokens(context)));
            }
        }
    }

    emit promptProgress(100);

    nPromptTokens = nTok;

    promptSec =
        std::chrono::duration<double>(
            std::chrono::steady_clock::now() - promptStart)
            .count();

    const int32_t freeCells =
        static_cast<int32_t>(llama_n_ctx(context)) -
        usedTokens(context);

    emit contextFree(freeCells);
    return true;
}

bool LlamaWorker::handleAcceptedToken(llama_token tok, std::string &full,
                                      std::string &pending, int &nGen) {

  char piece[512];
  // fprintf(stderr,
  //     "[DEBUG-TOKEN] id=%d text='%s' nGen=%d\n",
  //     (int) tok,
  //     llama_vocab_get_text(vocab, tok),
  //     nGen);
  // 1. Токен-стоп: словарный EOG или спец-токен из стоп-набора
  const bool eog = m_stopTokens.count(tok) || llama_vocab_is_eog(vocab, tok);
  auto tokenText = [&](llama_token id) -> QString {
    char piece[1024];
    const int n = llama_token_to_piece(
        vocab, id, piece, sizeof(piece), 0, true);

    if (n <= 0) {
        return QStringLiteral("<piece-error>");
    }

    return QString::fromUtf8(piece, n);
  };
  if (eog) {
    // qDebug().noquote()
    //   << "[Generation] EOG token detected:"
    //   << "id =" << tok
    //   << "piece =" << tokenText(tok)
    //   << "think =" << think
    //   << "is_eog =" << llama_vocab_is_eog(vocab, tok);
    
    // ВАЖНО: Сначала сбрасываем накопленный буфер в full, 
    // иначе JSON, который модель выдала прямо перед EOG, потеряется!      
    if (!m_rawAccum.isEmpty()) {
      emitDecoded(m_rawAccum, full);   // хвост должен доехать до истории
      m_rawAccum.clear();
    }
    if (!pending.empty()) {
        full += pending;
        pending.clear();
    }
    ++nGen;
    // if constexpr (kDebugTokens) {
    //   if (!llama_vocab_is_eog(vocab, tok))
    //     qDebug() << "[Generation] Stopped by stop-token:"
    //             << llama_vocab_get_text(vocab, tok) << tok;
    //   qDebug() << "[Generation] EOG: nGen =" << nGen << "think =" << think
    //           << "full length =" << full.size();
    // }
    return true;
  }

  // в handleAcceptedToken, до llama_token_to_piece:
  if (tok == m_thinkOpenToken || tok == m_thinkCloseToken) {
    // Хвост накопителя принадлежит старому потоку: выгружаем до
    // переключения think, иначе он уедет в новый (холдбэк-утечка).
    if (!m_rawAccum.isEmpty()) {
      emitDecoded(m_rawAccum, full);
      m_rawAccum.clear();
    }
    think = (tok == m_thinkOpenToken);
    ++nGen;
    return false;
  }

  const int n = llama_token_to_piece(vocab, tok, piece, sizeof(piece), 0, false);
  if (n > 0) {
    pending.append(piece, n);
  } 
  const QString text = takeDecodableUtf8(pending);
  if (text.isEmpty()) { ++nGen; return false; }

  m_rawAccum += text;

  // 2. Строковый стоп: маркер конца ответа, которого нет в словаре как
  //    спец-токена, приходит обычными кусками — ищем его в накопителе
  int stopPos = -1;
  for (const char *s : {"<|im_end|>", "<|im_start|>", "<|EOT|>"}) {
    const int p = m_rawAccum.indexOf(QString::fromLatin1(s));
    if (p >= 0 && (stopPos < 0 || p < stopPos))
      stopPos = p;
  }
  if (stopPos >= 0) {
    if constexpr (kDebugTokens) {
      qDebug() << "[Generation] Stop marker found at" << stopPos
          << ", accumulated tail:"
          << m_rawAccum.left(qMin(stopPos + 20, m_rawAccum.size()));
    }
    const QString before = m_rawAccum.left(stopPos);
    m_rawAccum.clear();
    pending.clear(); // иначе finalizeGeneration допишет хвост маркера в full
    if (!before.isEmpty())
      emitDecoded(before, full);
    if constexpr (kDebugTokens) {
      qDebug() << "[Generation] Stopped by string marker, nGen =" << nGen;
    }
    ++nGen;
    return true;
  }

  // 3. Холдбэк: хвост может оказаться началом разрезанного маркера —
  //    не выдаём его, пока не убедимся, что маркера не будет
  constexpr int kHoldback = 11; // длина "<|im_start|>" минус 1
  const int safeLen = qMax(0, m_rawAccum.size() - kHoldback);
  const QString safe = m_rawAccum.left(safeLen);
  m_rawAccum.remove(0, safeLen);
  if (!safe.isEmpty())
    emitDecoded(safe, full);

  ++nGen;
  return false;
}


void LlamaWorker::emitGenerationStats(
    int nGen, const std::chrono::steady_clock::time_point &genStart)
{
  if (nGen / 16 != m_lastStatsBucket) {
    m_lastStatsBucket = nGen / 16;
    const double sec = std::chrono::duration<double>(
                           std::chrono::steady_clock::now() - genStart)
                           .count();
    if (sec > 0.05) {
      emit genSpeed(nGen / sec);
    }
    emit contextFree(static_cast<int32_t>(llama_n_ctx(context)) -
                     usedTokens(context));
    emit tokensGenerated(nGen);
  }
}

void LlamaWorker::finalizeGeneration(
    std::string &full, std::string &pending, int nGen,
    const std::chrono::steady_clock::time_point &genStart, bool isSegment)
{
  if (!pending.empty()) {
    full += QString::fromUtf8(pending.data(), static_cast<int>(pending.size()))
                .toStdString();
  }
  if (!channelParseHold.empty() && !inGemmaChannel) {
    full += channelParseHold;
    channelParseHold.clear();
  }

  // Маркеры ChatML в тексте реплик — это галлюцинации модели или
  // остатки кривых GGUF-сборок. В истории им не место: они портят
  // структуру промпта и провоцируют модель на фейковые диалоги.
  static const QRegularExpression chatMlRe(
      QStringLiteral("<\\|im_(start|end|sep)\\|>|<\\|EOT\\|>"));
  QString clean = QString::fromStdString(full);
  clean.remove(chatMlRe);
  full = clean.toStdString();

  // === НОВАЯ ОТЛАДКА: показываем, что добавляем в историю ===
  if constexpr (kDebugTokens) {
    qDebug() << "\n========== FINALIZE GENERATION ==========";
    qDebug() << "full length:" << full.length();
    qDebug() << "full preview:" << QString::fromStdString(full).left(300);
    qDebug() << "full tail:" << QString::fromStdString(full).right(200);
    qDebug() << "========================================\n";
  }
  // ========================================================

  // Накопление склеенного ответа
  m_segmentBuffer += full;

    // Накопление статистики цепочки — на каждом сегменте
  if (m_totalTokens == 0)
    m_chainStart = genStart;          // первый сегмент задаёт начало цепочки
  m_totalTokens += nGen;

  const int32_t freeFinal =
      static_cast<int32_t>(llama_n_ctx(context)) - usedTokens(context);
  emit contextFree(freeFinal);

  if (!isSegment) {
    // Финал: единственная запись в историю, единственный generationFinished
    history.emplace_back("assistant", m_segmentBuffer, 0, static_cast<int>(history.size()));

    const double sec = m_genClock.elapsed() / 1000.0;
    emit liveStats(m_decodedTotal, sec > 0.0 ? m_decodedTotal / sec : 0.0,
                  static_cast<int>(m_totalTokens - usedTokens(context)));
    emit generationFinished(QString::fromStdString(m_segmentBuffer)); // полный текст, не last segment
  }
    const double chainSec =
        std::chrono::duration<double>(
            std::chrono::steady_clock::now() - m_chainStart).count();
    const double tps = chainSec > 0 ? m_totalTokens / chainSec : 0.0;

    emit statsAppended(QStringLiteral(
        "📊 Statistics: Generated %1 tokens at %2 s | Average speed: %3 tokens/s "
        "| Remaining: %4 tokens.")
        .arg(m_totalTokens)
        .arg(chainSec, 0, 'f', 1)
        .arg(tps, 0, 'f', 1)
        .arg(freeFinal));
  if (!isSegment) {
    m_segmentBuffer.clear();
    m_totalTokens  = 0;
  }
}

void LlamaWorker::clearHistory() {
  history.clear();
  channelHold.clear();
  channelParseHold.clear();

  insideChannel = false;
  inGemmaChannel = false;
  think = false;
  m_rawAccum.clear();


  if (context) {
      llama_memory_clear(llama_get_memory(context), true);
  }

  if (sampler) {
      common_sampler_reset(sampler);
  }

  if (spec_init && spec_init->context()) {
      llama_memory_clear(
          llama_get_memory(spec_init->context()), true);
  }
}

void LlamaWorker::emitDecoded(const QString &raw, std::string &full) {
  const QString clean = stripChannels(raw);
  if (clean.isEmpty())
    return;
 // qDebug() << "[DEBUG] emitDecoded: think =" << think << "text:" << clean.left(100);

  QString remaining = clean;
  while (!remaining.isEmpty()) {
    const QString marker = think ? "</think>" : "assistant";
    const int pos = remaining.indexOf(marker);
    if (pos < 0) {
      if (think) emit reasoningReceived(remaining);
      else emit tokenReceived(remaining);
      break;
    }
    const QString before = remaining.left(pos);
    if (!before.isEmpty()) {
      if (think) {
        emit reasoningReceived(before);
      } else {
        emit tokenReceived(before);
      }
    }
    remaining.remove(0, pos + marker.size());
    think = !think;
    qDebug() << "[THINK] now =" << (think ? "reasoning" : "answer")
             << "chunk tail:" << remaining.left(60);
  }
  full += clean.toStdString();
}

// Обработка токенов через новый ext-batch API. Позиции ставим явно:
// ext-батч не отслеживает их сам. Логиты выдаёт только последний токен
// группы — ровно так же, как раньше вёл себя llama_batch_get_one.
bool LlamaWorker::decodeTokens(llama_context *ctx, const llama_token *tokens, int32_t n,
                  llama_pos firstPos) {
  llama_batch_ext *b = llama_batch_ext_init(ctx);
  if (!b)
    return false;
  for (int32_t i = 0; i < n; ++i) {
    const int32_t idx = llama_batch_ext_add_token(b, 0, tokens[i]);
    llama_pos p = firstPos + i;
    llama_batch_ext_set_pos(b, idx, &p);
    if (i == n - 1)
      llama_batch_ext_set_output_logits(b, idx, true);
  }
  // fprintf(stderr,
  //   "\n[DECODE-BATCH] mode=%d n=%d\n",
  //   m_activeMode,
  //   n);
  const int32_t r = llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, b);
  llama_batch_ext_free(b);
  return r == 0;
}

bool LlamaWorker::checkForToolCall(const std::string &text, QString &name, QString &args) {
    QString qText = QString::fromStdString(text).trimmed();
    if constexpr (kDebugTokens) {
      // Отладочный вывод: показываем последние 200 символов текста
      qDebug() << "[SilverBrain] checkForToolCall: text length =" << qText.length()
             << "tail:" << qText.right(200);
    }
        // === Вариант 0: Gemma4 формат ===
    // <|tool_call>call:read_file{path: "...", offset: 0}<|tool_call|>
    if (tryParseGemmaToolCall(qText, name, args)) {
        if constexpr (kDebugTokens) {
            qDebug() << "[SilverBrain] Tool call detected via Gemma4 format:" << name;
        }
        return true;
    }
    
    // === Вариант 1: Явные теги <tool_call>...</tool_call> ===
    int tagStart = qText.indexOf("<tool_call>");
    int tagEnd = qText.indexOf("</tool_call>");
    
    if (tagStart != -1 && tagEnd != -1 && tagEnd > tagStart) {
        QString jsonStr = qText.mid(tagStart + 11, tagEnd - tagStart - 11).trimmed();
        if (tryParseToolCall(jsonStr, name, args)) {
            qDebug() << "[SilverBrain] Tool call detected via <tool_call> tags:" << name;
            return true;
        }
    }

    // === Вариант 2: Python-like формат (Qwen2.5) ===
    // read_file(path="...", offset=0)
    if (tryParsePythonCall(qText, name, args)) {
        if constexpr (kDebugTokens) {
            qDebug() << "[SilverBrain] Tool call detected via Python format:" << name;
        }
        return true;
    }
    
    // === Вариант 3: "Сырой" JSON в ответе (fallback) ===
    // Ищем первый '{' и последний '}' в тексте
    int jsonStart = qText.indexOf('{');
    int jsonEnd = qText.lastIndexOf('}');
    
    if (jsonStart != -1 && jsonEnd > jsonStart) {
        QString jsonStr = qText.mid(jsonStart, jsonEnd - jsonStart + 1);
        qDebug() << "[SilverBrain] Trying to parse raw JSON:" << jsonStr;
        if (tryParseToolCall(jsonStr, name, args)) {
            qDebug() << "[SilverBrain] Tool call detected via raw JSON:" << name;
            return true;
        }
    }
    if constexpr (kDebugTokens) {
      qDebug() << "[SilverBrain] No tool call detected";
    }
    return false;
}

// Вспомогательный метод для парсинга JSON с разными вариантами ключей
bool LlamaWorker::tryParseToolCall(const QString &jsonStr, QString &name, QString &args) {
    QString cleanJson = jsonStr;
    
    // 1. Исправление фатальной ошибки LLM: одиночные обратные слеши в Windows-путях.
    // Заменяем все '\' на '\\'. Если там уже было '\\', станет '\\\\' (что валидно в JSON).
    // Если там был одиночный '\P', станет '\\P' (что тоже валидно в JSON и означает literal '\P').
    cleanJson.replace("\\", "\\\\");
    
    // 2. Удаляем возможные markdown-обертки или мусорные префиксы, которые могли попасть внутрь { }
    cleanJson.remove(QRegularExpression("^\\s*```json\\s*", QRegularExpression::CaseInsensitiveOption));
    cleanJson.remove(QRegularExpression("\\s*```\\s*$", QRegularExpression::CaseInsensitiveOption));
    cleanJson.remove(QRegularExpression("^\\s*\\.SERVERS\\s*", QRegularExpression::CaseInsensitiveOption));

    // 3. "Грязный" парсинг: ищем первую '{' и последнюю '}'
    // Это отсекает любые префиксы вроде ".SERVERS", "Sure, here is the tool call:" и т.д.
    int firstBrace = cleanJson.indexOf('{');
    int lastBrace = cleanJson.lastIndexOf('}');
    
    if (firstBrace != -1 && lastBrace > firstBrace) {
        cleanJson = cleanJson.mid(firstBrace, lastBrace - firstBrace + 1);
    }

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(cleanJson.toUtf8(), &parseError);
    
    if (parseError.error != QJsonParseError::NoError) {
        if constexpr (kDebugTokens) {
            qDebug() << "[SilverBrain] JSON parse error:" << parseError.errorString() 
                     << "at offset" << parseError.offset;
            qDebug() << "[SilverBrain] Failed JSON string:" << cleanJson;
        }
        return false;
    }
    
    if (!doc.isObject()) {
        return false;
    }
    
    QJsonObject obj = doc.object();
    
    // Поддерживаем разные варианты ключей для имени инструмента
    name = obj["name"].toString();
    if (name.isEmpty()) name = obj["tool_name"].toString();
    if (name.isEmpty()) name = obj["function"].toString();
    if (name.isEmpty()) name = obj["tool"].toString();
    
    // Проверяем наличие аргументов
    QJsonValue argsValue = obj["arguments"];
    if (argsValue.isNull()) argsValue = obj["args"];
    if (argsValue.isNull()) argsValue = obj["parameters"];
    
    // Если нашли имя и аргументы - это tool call
    if (!name.isEmpty() && !argsValue.isNull()) {
        args = cleanJson; // Возвращаем исправленный JSON
        return true;
    }
    
    return false;
}

bool LlamaWorker::tryParseGemmaToolCall(const QString &text, QString &name, QString &args)
{
    // Ищем формат: call:TOOL_NAME{key1: value1, key2: value2}
    QRegularExpression re(R"(call:(\w+)\{([^}]*)\})");
    QRegularExpressionMatch match = re.match(text);
    if (!match.hasMatch()) return false;
    
    name = match.captured(1);
    QString argsStr = match.captured(2).trimmed();
    
    // Преобразуем в валидный JSON: добавляем кавычки вокруг ключей
    // "path: value" -> "\"path\": value"
    argsStr.replace(QRegularExpression(R"((\w+):)"), R"("\1":)");
    
    // Оборачиваем в JSON-объект
    QString jsonStr = "{" + argsStr + "}";
    
    // Парсим как обычный JSON
    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(jsonStr.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if constexpr (kDebugTokens) {
            qDebug() << "[SilverBrain] Gemma tool call parse failed:" << parseError.errorString();
            qDebug() << "[SilverBrain] Attempted JSON:" << jsonStr;
        }
        return false;
    }
    
    args = jsonStr;
    return true;
}

// Новый метод для парсинга Python-like вызовов: read_file(path="...", offset=0)
bool LlamaWorker::tryParsePythonCall(const QString &text, QString &name, QString &args) {
    // Ищем паттерн: имя_функции(аргументы)
    // Ограничиваем известными именами инструментов, чтобы не парсить случайные скобки
    static const QStringList knownTools = {"read_file", "search_web", "fetch_url"};
    
    for (const QString &toolName : knownTools) {
        // Ищем: toolName(...)
        int funcStart = text.indexOf(toolName + "(");
        if (funcStart == -1) continue;
        
        // Находим закрывающую скобку (с учётом вложенности)
        int parenStart = funcStart + toolName.length();
        int depth = 1;
        int parenEnd = -1;
        for (int i = parenStart + 1; i < text.length(); ++i) {
            if (text[i] == '(') depth++;
            else if (text[i] == ')') {
                depth--;
                if (depth == 0) {
                    parenEnd = i;
                    break;
                }
            }
        }
        
        if (parenEnd == -1) continue; // незакрытая скобка
        
        // Извлекаем аргументы
        QString argsStr = text.mid(parenStart + 1, parenEnd - parenStart - 1).trimmed();
        
        // Парсим аргументы в формате key=value
        QJsonObject argsObj;
        QStringList argPairs = argsStr.split(',', Qt::SkipEmptyParts);
        
        for (const QString &pair : argPairs) {
            int eqPos = pair.indexOf('=');
            if (eqPos == -1) continue;
            
            QString key = pair.left(eqPos).trimmed();
            QString value = pair.mid(eqPos + 1).trimmed();
            
            // Удаляем кавычки из значения, если есть
            if ((value.startsWith("\"") && value.endsWith("\"")) ||
                (value.startsWith("'") && value.endsWith("'"))) {
                value = value.mid(1, value.length() - 2);
                argsObj[key] = value;
            } else {
                // Пытаемся преобразовать в число
                bool ok;
                int intVal = value.toInt(&ok);
                if (ok) {
                    argsObj[key] = intVal;
                } else {
                    double doubleVal = value.toDouble(&ok);
                    if (ok) {
                        argsObj[key] = doubleVal;
                    } else {
                        // Оставляем как строку
                        argsObj[key] = value;
                    }
                }
            }
        }
        
        if (argsObj.isEmpty()) continue;
        
        // Формируем JSON в стандартном формате
        name = toolName;
        QJsonObject fullObj;
        fullObj["name"] = toolName;
        fullObj["arguments"] = argsObj;
        args = QString::fromUtf8(QJsonDocument(fullObj).toJson(QJsonDocument::Compact));
        
        if constexpr (kDebugTokens) {
            qDebug() << "[SilverBrain] Parsed Python call:" << toolName << "args:" << args;
        }
        
        return true;
    }
    
    return false;
}

void LlamaWorker::appendToolResult(const QString &toolName, const QString &result) {
  // === ОТЛАДКА ===
  if constexpr (kDebugTokens) {
    qDebug() << "\n========== APPEND TOOL RESULT ==========";
    qDebug() << "Tool name:" << toolName;
    qDebug() << "Result length:" << result.length();
    qDebug() << "Result preview:" << result.left(200);
    qDebug() << "History size BEFORE:" << history.size();
    for (size_t i = 0; i < history.size(); ++i) {
      qDebug() << "[" << i << "] role:" << QString::fromStdString(history[i].role);
    }
    qDebug() << "========================================\n";
  }
  // ===============  

  // Формат, который llama.cpp корректно обработает через llama_chat_apply_template для Qwen
  // Структура: user → assistant (tool call) → user (tool result) → assistant (продолжение)
    history.emplace_back("user", result.toStdString());
    // === ОТЛАДКА: показываем историю ПОСЛЕ добавления ===
    if constexpr (kDebugTokens) {
      qDebug() << "\n========== APPEND TOOL RESULT (AFTER) ==========";
      qDebug() << "History size AFTER:" << history.size();
      for (size_t i = 0; i < history.size(); ++i) {
        qDebug() << "[" << i << "] role:" << QString::fromStdString(history[i].role)
          << "preview:" << QString::fromStdString(history[i].text).left(100);
      }
      qDebug() << "================================================\n";
    }
    // ================================================   
    // Сбрасываем внутренние флаги состояния перед новой генерацией
    think = false;
    m_rawAccum.clear();
}

// ============================ LlamaEngine ==================================

LlamaEngine::LlamaEngine(QObject *parent) : QObject(parent) {
  m_worker = new LlamaWorker(); // без parent: владелец — поток
  m_worker->moveToThread(&m_thread);
  m_networkManager = new QNetworkAccessManager(this);

  connect(this, &LlamaEngine::loadRequested, m_worker, &LlamaWorker::load,
          Qt::QueuedConnection);
  connect(this, &LlamaEngine::generateRequested, m_worker,
          &LlamaWorker::generateAsync, Qt::QueuedConnection);
  connect(this, &LlamaEngine::clearHistoryRequested, m_worker,
          &LlamaWorker::clearHistory, Qt::QueuedConnection);
  connect(this, &LlamaEngine::saveHistoryRequested, m_worker,
          &LlamaWorker::saveHistory); // queued — уйдёт в поток
  connect(this, &LlamaEngine::loadHistoryRequested, m_worker,
          &LlamaWorker::loadHistory);
  connect(m_worker, &LlamaWorker::loadProgress, this,
          &LlamaEngine::setLoadProgress);
  connect(m_worker, &LlamaWorker::modelLoaded, this, [this](bool ok, const QString &error) {
//        qDebug() << "[SilverBrain] LlamaEngine RECEIVED modelLoaded, ok =" << ok; // <-- ДОБАВИТЬ
        
        // 1. Снимаем флаги загрузки и занятости
        if (m_loading) {
            m_loading = false;
            emit loadingChanged();
        }
        if (m_busy) {
            m_busy = false;
            emit busyChanged();
        }
        // 2. проброс сигнала в SilverBrainEngine/QML
        emit modelLoaded(ok, error);
        
        // 3. Если это был перезапуск (Reload), запускаем загрузку заново
        if (m_pendingReload) {
            m_pendingReload = false;
            QTimer::singleShot(0, this, [this]() {
                loadModel(m_modelPath, m_mmprojPath);
            });
        }
    });
  connect(m_worker, &LlamaWorker::modelUnloaded, this,
          &LlamaEngine::modelUnloaded, Qt::BlockingQueuedConnection);
  connect(m_worker, &LlamaWorker::tokenReceived, this,
          &LlamaEngine::tokenReceived);
  connect(m_worker, &LlamaWorker::reasoningReceived, this,
          &LlamaEngine::reasoningReceived);
  connect(m_worker, &LlamaWorker::generationFinished, this,
          &LlamaEngine::generationFinished);
  connect(m_worker, &LlamaWorker::generationFinished, this,
          &LlamaEngine::onWorkFinished);
  connect(m_worker, &LlamaWorker::generationError, this,
          &LlamaEngine::generationError);
  connect(m_worker, &LlamaWorker::generationError, this,
          &LlamaEngine::onWorkFinished);
  connect(m_worker, &LlamaWorker::promptProgress, this,
          &LlamaEngine::promptProgress);
  connect(m_worker, &LlamaWorker::genSpeed, this, &LlamaEngine::genSpeed);
  connect(m_worker, &LlamaWorker::contextFree, this, &LlamaEngine::contextFree);
  connect(m_worker, &LlamaWorker::statsAppended, this,
          &LlamaEngine::statsAppended);
  connect(m_worker, &LlamaWorker::liveStats, this,
          &LlamaEngine::liveStats);
  connect(m_worker, &LlamaWorker::historySaved, this,
          &LlamaEngine::historySaved);
  connect(m_worker, &LlamaWorker::historyRestored, this,
          &LlamaEngine::historyRestored);
  connect(m_worker, &LlamaWorker::tokensGenerated, this,
          &LlamaEngine::tokensGenerated);

  connect(m_worker, &LlamaWorker::mtpAvailableChanged, this,
          [this](bool available) {
            if (m_mtpAvailable != available) {
              m_mtpAvailable = available;
              emit mtpAvailableChanged();
            }
          });

  connect(m_worker, &LlamaWorker::specModeActiveChanged, this,
          [this](int mode) {
            if (m_specActive != mode) {
              m_specActive = mode;
              emit specActiveChanged();
            }
          });
  connect(this, &LlamaEngine::speculationRequested, m_worker,
          &LlamaWorker::setSpeculationMode, Qt::QueuedConnection);
  connect(m_worker, &LlamaWorker::specRequestedChanged, this,
          [this](int mode) {
            if (m_speculationMode != mode) {
              m_speculationMode = mode;
              emit speculationModeChanged();
            }
          });
  connect(m_worker, &LlamaWorker::toolCallRequested, this, &LlamaEngine::onToolCallRequested);   
  
  connect(m_worker, &LlamaWorker::modelUnloaded, this, [this]() {
    if (!m_pendingReload)
        return;
    m_pendingReload = false;

    // Откладываем на следующий тик event loop, чтобы воркер гарантированно
    // вышел из unload() (сигнал-то BlockingQueuedConnection).
    QTimer::singleShot(0, this, [this]() {
        if (m_busy)    { m_busy = false;    emit busyChanged(); }
        if (m_loading) { m_loading = false; emit loadingChanged(); }
        loadModel(m_modelPath, m_mmprojPath);   // возьмёт актуальный m_contextSize
    });
  });
  connect(m_worker, &LlamaWorker::liveStats,
          this, &LlamaEngine::liveStats, Qt::QueuedConnection);

  connect(m_worker, &LlamaWorker::historyLoaded, this, &LlamaEngine::historyLoaded);
  connect(m_worker, &LlamaWorker::generationStarted, this, &LlamaEngine::generationStarted);    
  m_thread.start();

}

LlamaEngine::~LlamaEngine() {
  m_thread.quit();
  m_thread.wait();
}

void LlamaEngine::onWorkFinished() {
  if (m_loading) {
    m_loading = false;
    emit loadingChanged();
  }
  if (m_busy) {
    m_busy = false;
    emit busyChanged();
  }
}

void LlamaEngine::generateAsync(const QString &prompt, bool isContinuation) {
    if (m_busy) return; // Убрали проверку prompt.isEmpty(), чтобы разрешить resume
    
    m_busy = true;
    emit busyChanged();
    // Пустой промпт будет передан в воркер как сигнал "возобновить"
    emit generateRequested(prompt, m_imagePath, isContinuation, m_temperature, m_repeatPenalty,
                           m_presencePenalty, m_frequencyPenalty);
    m_imagePath.clear();
    emit imagePathChanged();
}

// Новый метод для вызова после выполнения инструмента
void LlamaEngine::resumeGeneration() {
    generateAsync("", false); // Пустая строка = режим возобновления
}

void LlamaEngine::clearHistory() { emit clearHistoryRequested(); }

// llama-engine.cpp
void LlamaEngine::setLoadProgress(float p) {
  if (!m_loading)
    return; // игнорируем хвостовые сигналы после завершения
  m_loadProgress = p;
  emit loadProgressChanged();
}

void LlamaEngine::stopGeneration() { m_worker->stopRequested.store(true); }

QString LlamaEngine::readFile(const QString &path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    return QStringLiteral("[The file is not opened: %1]").arg(path);
  if (f.size() > 512 * 1024)
    return QStringLiteral("[The file is too large: %1 КБ]")
        .arg(f.size() / 1024);
  const QString name = QFileInfo(path).fileName();
  return QStringLiteral("📎 **") + name + QStringLiteral("**\n```\n") +
         QString::fromUtf8(f.readAll()) + QStringLiteral("\n```");
}

static QString contextFilePath() {
  const QString dir =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  QDir().mkpath(dir);
  return dir + "/context.json";
}

void LlamaEngine::saveHistoryAs(const QUrl &url) {
  if (m_busy)
    return;
  const QString path = url.toLocalFile();
  qDebug() << "[SilverBrain] save path:" << path;
  if (path.isEmpty())
    return;
  emit saveHistoryRequested(path);
}


void LlamaEngine::loadHistoryFrom(const QUrl &url) {
  if (m_busy)
    return;
  const QString path = url.toLocalFile();
  if (!path.isEmpty())
    emit loadHistoryRequested(path);
}

void LlamaEngine::setSpeculationMode(int mode) {
  if (mode < 0 || mode > 4 || mode == m_speculationMode)
    return;
  m_speculationMode = mode;
  emit speculationModeChanged();
  emit speculationRequested(mode);
}

void LlamaEngine::onToolCallRequested(const QString &name, const QString &argumentsJson) {
  if (name == "read_file") {
    QJsonDocument doc = QJsonDocument::fromJson(argumentsJson.toUtf8());
    QJsonObject obj = doc.object();

    // Поддерживаем разные варианты ключей для аргументов
    QJsonValue argsValue = obj["arguments"];
    if (argsValue.isNull()) argsValue = obj["args"];
    if (argsValue.isNull()) argsValue = obj["parameters"];

    QJsonObject args = argsValue.toObject();

    QString path = args["path"].toString();
    int offset = args["offset"].toInt(0);
    int limit = args["limit"].toInt(512 * 1024);

    QString result = readFileChunked(path, offset, limit);

    //m_worker->appendToolResult(name, result);
    deliverToolResult(name, result);
    // Создаём новый пузырь для размышлений модели над этим чанком
    emit addAssistantBubble();
    
    // Широко закрываем историю перед следующим вызовом
    //m_worker->compactHistory();
    resumeGeneration();
  }
  else if (name == "search_web") {
    QJsonDocument doc = QJsonDocument::fromJson(argumentsJson.toUtf8());
    QJsonObject obj = doc.object();
    QJsonValue argsValue = obj["arguments"];
    if (argsValue.isNull()) argsValue = obj["args"];
    if (argsValue.isNull()) argsValue = obj["parameters"];
    QJsonObject args = argsValue.toObject();

    QString query = args["query"].toString();
    int maxResults = args["max_results"].toInt(5);

    if (query.isEmpty()) {
//      m_worker->appendToolResult(name, "Error: query is empty");
      deliverToolResult(name, "Error: query is empty");
    }
    else {
      auto engines = SearchEngineStore::load();
      int activeIdx = SearchEngineStore::activeIndex();

      if (engines.isEmpty() || activeIdx < 0 || activeIdx >= engines.size()) {
        // m_worker->appendToolResult(name, 
        //   "Error: no search engine configured"
        //   "Answer from your own knowledge and mention that "
        //   "a web search engine is not set up."
        // );
        deliverToolResult(name, 
                    "Error: no search engine configured"
          "Answer from your own knowledge and mention that "
          "a web search engine is not set up."
        );
      }
      else {
        qDebug() << "[SilverBrain] Searching web via" << engines[activeIdx].name
          << "for:" << query;
//        QString result = WebSearch::run(engines[activeIdx], query, maxResults);
        QString result = WebSearch::runWithFallback(query, maxResults);
//        m_worker->appendToolResult(name, result);
        deliverToolResult(name, result);
      }
    }

    emit addAssistantBubble();
//    m_worker->compactHistory();
    resumeGeneration();
  }
  else if (name == "fetch_url") {
    QJsonDocument doc = QJsonDocument::fromJson(argumentsJson.toUtf8());
    QJsonObject obj = doc.object();
    QJsonValue argsValue = obj["arguments"];
    if (argsValue.isNull()) argsValue = obj["args"];
    if (argsValue.isNull()) argsValue = obj["parameters"];
    QJsonObject args = argsValue.toObject();

    QString url = args["url"].toString();
    int maxChars = args["max_chars"].toInt(100000);

    if (url.isEmpty()) {
//      m_worker->appendToolResult(name, "Error: url is empty");
      deliverToolResult(name, "Error: url is empty");

    }
    else {
      qDebug() << "[SilverBrain] Fetching URL:" << url;
      QString result = WebFetch::fetch(url, maxChars);
//      m_worker->appendToolResult(name, result);
      deliverToolResult(name, result);
    }

    emit addAssistantBubble();
//    m_worker->compactHistory();
    resumeGeneration();
  }
  else {
//    m_worker->appendToolResult(name, "Error: unknown tool '" + name + "'");
    deliverToolResult(name, "Error: unknown tool '" + name + "'");
    emit addAssistantBubble();
    resumeGeneration();
  }
}

void LlamaEngine::deliverToolResult(const QString &name, const QString &result) {
  // Всё состояние llama.cpp трогаем только из потока worker'а.
  // QueuedConnection гарантирует порядок: сначала результат+сжатие, потом resume.
  QMetaObject::invokeMethod(m_worker, [w = m_worker, name, result]() {
    w->appendToolResult(name, result);
//    w->compactHistory();
  }, Qt::QueuedConnection);
}


// void LlamaEngine::resumeGenerationAfterTool() {
//     if (m_busy) return;
//     m_busy = true;
//     emit busyChanged();
//     // Вызываем метод воркера, который генерирует ответ на основе обновленной истории
//     // Передаем пустую строку. В LlamaWorker::generateAsync мы специально 
//     // добавили проверку: если prompt.isEmpty(), новое сообщение "user" не добавляется,
//     // и генерация идет строго на основе обновленной истории (где уже есть ответ "tool").
//     generateAsync("", true);
// }

void LlamaEngine::resumeGenerationAfterTool() {
  // НЕ через generateAsync(): generationFinished от tool-call хода ещё не
  // обработан, m_busy=true, и вызов был бы проглочен. Busy остаётся поднятым
  // на весь тул-цикл, снимется по generationFinished возобновлённой генерации.
  emit generateRequested("", QString(), false, m_temperature, m_repeatPenalty,
                         m_presencePenalty, m_frequencyPenalty);
}


QString LlamaEngine::readFileChunked(const QString &path, int offset, int limit) {
    const int maxToolResult = m_contextSize * 0.5; // Ограничение размера результата инструмента
    limit = qMin(limit, maxToolResult);
  qDebug() << "[SilverBrain] Attempting to read file:" << path << " offset:" << offset << " limit:" << limit;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return QStringLiteral("Error: can't open file%1").arg(path);
    }
    
    qint64 fileSize = f.size();
    if (offset >= fileSize) {
        return QStringLiteral("Info: end of file.");
    }
    
    f.seek(offset);
    QByteArray data = f.read(limit);
    // Отладка: разные ли куски реально отдаются
    qDebug() << "[SilverBrain] Chunk hash:" << QString::number(qHash(data), 16)
             << "first 80 chars:" << QString::fromUtf8(data.left(80));
    QString name = QFileInfo(path).fileName();
    return QStringLiteral("📎 **File: %1** (offset: %2, read: %3 bytes)\n```\n%4\n```")
        .arg(name)
        .arg(offset)
        .arg(data.size())
        .arg(QString::fromUtf8(data));
}

void LlamaEngine::loadModel(const QString &modelPath, const QString &mmprojPath) {
    if (m_busy || modelPath.isEmpty())
        return;

    m_modelPath  = modelPath;      // <-- ДОБАВИТЬ
    m_mmprojPath = mmprojPath;

    m_busy = true;
    m_loading = true;
    m_loadProgress = 0.0;
    emit busyChanged();
    emit loadingChanged();
    emit loadProgressChanged();
    emit loadRequested(modelPath, m_mmprojPath, m_contextSize, m_nGpuLayers);
}

void LlamaEngine::reloadModel() {
    if (m_busy || m_loading)
        return;
    if (m_modelPath.isEmpty())
        return;

    qDebug() << "[SilverBrain] Reload model with ctx =" << m_contextSize
             << "path =" << m_modelPath;

    m_pendingReload = true;
    m_busy = true;                 // блокируем UI на всю операцию
    emit busyChanged();

    // unload() эмитит modelUnloaded (BlockingQueuedConnection) — там и продолжим
    QMetaObject::invokeMethod(m_worker, "unload", Qt::QueuedConnection);
}

void LlamaWorker::compactHistory()
{
    // Ищем tool results по содержимому
    for (size_t i = 0; i < history.size(); ++i) {
        QString content = QString::fromStdString(history[i].text);
        
        // Проверяем, начинается ли сообщение с маркера файла
        if (content.startsWith("📎 **File:")) {
            // Извлекаем информацию о файле
            QRegularExpression re(R"(📎 \*\*File: ([^*]+)\*\* \(offset: (\d+), read: (\d+) bytes\))");
            QRegularExpressionMatch match = re.match(content);
            if (match.hasMatch()) {
                QString fileName = match.captured(1);
                int offset = match.captured(2).toInt();
                int size = match.captured(3).toInt();
                
                // Ищем предыдущее сообщение assistant с <think> блоком
                QString summary = "[Previous chunk analyzed]";
                if (i > 0 && history[i-1].role == "assistant") {
                    QString thinkContent = QString::fromStdString(history[i-1].text);
                    
                    // Извлекаем содержимое <think> блока
                    QRegularExpression thinkRe(R"(<think>(.*?)</think>)", 
                        QRegularExpression::DotMatchesEverythingOption);
                    QRegularExpressionMatch thinkMatch = thinkRe.match(thinkContent);
                    
                    if (thinkMatch.hasMatch()) {
                        QString thinkText = thinkMatch.captured(1).trimmed();
                        
                        // Извлекаем ключевые числа (например, "Found 5 lines")
                        QRegularExpression numberRe(R"((\d+)\s+(?:lines?|occurrences?|matches?))", 
                            QRegularExpression::CaseInsensitiveOption);
                        QRegularExpressionMatch numberMatch = numberRe.match(thinkText);
                        
                        if (numberMatch.hasMatch()) {
                            summary = QString("[Previous chunk: Found %1 lines in %2, offset %3-%4]")
                                .arg(numberMatch.captured(1))
                                .arg(fileName)
                                .arg(offset)
                                .arg(offset + size);
                        } else {
                            // Если не нашли числа, берём первые 200 символов think блока
                            summary = QString("[Previous chunk analysis: %1...]")
                                .arg(thinkText.left(200));
                        }
                    }
                }
                
                // Заменяем сырой чанк на резюме
                history[i].text = summary.toStdString();
                
                if constexpr (kDebugTokens) {
                    qDebug() << "[SilverBrain] Compacted chunk at index" << i 
                             << "to:" << summary;
                }
            }
        }
    }

  // === ОТЛАДКА: показываем историю ПОСЛЕ сжатия ===
  if constexpr (kDebugTokens) {
    qDebug() << "\n========== COMPACT HISTORY (AFTER) ==========";
    qDebug() << "History size:" << history.size();
    for (size_t i = 0; i < history.size(); ++i) {
      qDebug() << "[" << i << "] role:" << QString::fromStdString(history[i].role)
        << "length:" << history[i].text.length()
        << "preview:" << QString::fromStdString(history[i].text).left(150);
    }
    qDebug() << "=============================================\n";
  }
  // ============================================

  // Очищаем KV-кэш, чтобы промпт пересчитался с новой историей
  if (context) {
    llama_memory_clear(llama_get_memory(context), true);
  }
  qDebug() << "[SilverBrain] History compacted. New size:" << history.size();
}

void LlamaEngine::setNGpuLayers(int layers) {
    if (layers == m_nGpuLayers)
        return;
    if (m_busy || m_loading)
        return;  // Нельзя менять во время работы
    
    m_nGpuLayers = layers;
    emit nGpuLayersChanged();
    qDebug() << "[SilverBrain] n_gpu_layers changed to:" << layers;
}

QString LlamaEngine::searchWeb(const QString& query, int maxResults) {
  if (!m_networkManager) {
    return QStringLiteral("Error: Network manager not initialized");
  }

  QString cacheKey = QString("%1|%2").arg(query).arg(maxResults);
  if (m_searchCache.contains(cacheKey)) {
    qDebug() << "[SilverBrain] Search cache hit for:" << query;
    return m_searchCache[cacheKey];
  }

  // Формируем URL для DuckDuckGo Instant Answer API
  QUrl url("https://api.duckduckgo.com/");
  QUrlQuery urlQuery;
  urlQuery.addQueryItem("q", query);
  urlQuery.addQueryItem("format", "json");
  urlQuery.addQueryItem("no_html", "1");
  urlQuery.addQueryItem("skip_disambig", "1");
  url.setQuery(urlQuery);

  QNetworkRequest request(url);
  request.setHeader(QNetworkRequest::UserAgentHeader,
    "SilverBrain/1.0 (Local AI Assistant)");

  // Синхронный запрос (LlamaWorker и так в отдельном потоке)
  QNetworkReply* reply = m_networkManager->get(request);

  if (reply->error() != QNetworkReply::NoError) {
    return QStringLiteral("Error: Cannot access the internet (%1). "
      "Please check your connection or continue without web search.")
      .arg(reply->errorString());
  }

  QEventLoop loop;
  connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

  // Таймаут 15 секунд, чтобы не блокировать генерацию навсегда
  QTimer timeout;
  // Исправленный способ подключения таймера к выходу из цикла
  connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
  timeout.setSingleShot(true);
  timeout.start(15000); // Запуск таймера на 15 секунд
  loop.exec();

  if (reply->error() != QNetworkReply::NoError) {
    QString error = reply->errorString();
    reply->deleteLater();
    return QStringLiteral("Error: Network request failed - %1").arg(error);
  }

  QByteArray responseData = reply->readAll();
  reply->deleteLater();

  // Парсим JSON-ответ
  QJsonParseError parseError;
  QJsonDocument doc = QJsonDocument::fromJson(responseData, &parseError);

  if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
    return QStringLiteral("Error: Failed to parse search results");
  }

  QJsonObject root = doc.object();
  QString result;

  // 1. Основной ответ (Abstract)
  QString abstractText = root["AbstractText"].toString();
  QString abstractSource = root["AbstractSource"].toString();
  if (!abstractText.isEmpty()) {
    result += QStringLiteral("📖 **Summary** (from %1):\n%2\n\n")
      .arg(abstractSource, abstractText);
  }

  // 2. Связанные темы (Related Topics)
  QJsonArray relatedTopics = root["RelatedTopics"].toArray();
  int count = 0;
  for (const QJsonValue& topic : relatedTopics) {
    if (count >= maxResults) break;

    QJsonObject topicObj = topic.toObject();
    QString text = topicObj["Text"].toString();
    QString firstUrl = topicObj["FirstURL"].toString();

    if (!text.isEmpty()) {
      result += QStringLiteral("• %1\n  🔗 %2\n\n").arg(text, firstUrl);
      count++;
    }
  }

  if (result.isEmpty()) {
    return QStringLiteral("No relevant results found for query: '%1'").arg(query);
  }

  return QStringLiteral("🔍 **Search results for: '%1'**\n\n%2")
    .arg(query, result);
}
