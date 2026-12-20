#include "llama-engine.h"
#include <optional>


// RAII-обёртка над gguf_context: открыть один раз, прочитать всё, освободить.
class GgufFile {
public:
    explicit GgufFile(const QString & path) {
        struct gguf_init_params params = {/*.no_alloc = */ true,
                                          /*.ctx = */ nullptr};
        m_ctx = gguf_init_from_file(path.toUtf8().constData(), params);
    }
    ~GgufFile() { if (m_ctx) gguf_free(m_ctx); }

    GgufFile(const GgufFile &) = delete;
    GgufFile & operator=(const GgufFile &) = delete;

    bool valid() const { return m_ctx != nullptr; }

    // Типизированные чтения: отсутствие ключа или несовпадение типа — nullopt.
    std::optional<uint32_t> u32(const char * key) const {
        const int id = m_ctx ? gguf_find_key(m_ctx, key) : -1;
        if (id == -1 || gguf_get_kv_type(m_ctx, id) != GGUF_TYPE_UINT32)
            return std::nullopt;
        return gguf_get_val_u32(m_ctx, id);
    }

    std::optional<int64_t> i64Loose(const char * key) const {
        // Читает i32/i64/u32/u64 — для ключей, чей тип у разных конвертеров гуляет.
        const int id = m_ctx ? gguf_find_key(m_ctx, key) : -1;
        if (id == -1) return std::nullopt;
        switch (gguf_get_kv_type(m_ctx, id)) {
        case GGUF_TYPE_INT32:  return gguf_get_val_i32(m_ctx, id);
        case GGUF_TYPE_INT64:  return gguf_get_val_i64(m_ctx, id);
        case GGUF_TYPE_UINT32: return int64_t(gguf_get_val_u32(m_ctx, id));
        case GGUF_TYPE_UINT64: return int64_t(gguf_get_val_u64(m_ctx, id));
        default: return std::nullopt;
        }
    }

    // UINT64 с допущением i32/i64/u32 — для embedding_length и подобных.
    std::optional<uint64_t> u64Loose(const char * key) const {
        const int id = m_ctx ? gguf_find_key(m_ctx, key) : -1;
        if (id == -1) return std::nullopt;
        switch (gguf_get_kv_type(m_ctx, id)) {
        case GGUF_TYPE_UINT64: return gguf_get_val_u64(m_ctx, id);
        case GGUF_TYPE_INT64:  return uint64_t(gguf_get_val_i64(m_ctx, id));
        case GGUF_TYPE_UINT32: return uint64_t(gguf_get_val_u32(m_ctx, id));
        case GGUF_TYPE_INT32:  return uint64_t(gguf_get_val_i32(m_ctx, id));
        default: return std::nullopt;
        }
    }


    std::optional<std::string> str(const char * key) const {
        const int id = m_ctx ? gguf_find_key(m_ctx, key) : -1;
        if (id == -1 || gguf_get_kv_type(m_ctx, id) != GGUF_TYPE_STRING)
            return std::nullopt;
        const char * val = gguf_get_val_str(m_ctx, id);
        return std::string(val ? val : "");
    }

    // Длина массива (для tokenizer.ggml.tokens).
    std::optional<size_t> arrLen(const char * key) const {
        const int id = m_ctx ? gguf_find_key(m_ctx, key) : -1;
        if (id == -1 || gguf_get_kv_type(m_ctx, id) != GGUF_TYPE_ARRAY)
            return std::nullopt;
        return size_t(gguf_get_arr_n(m_ctx, id));
    }

    size_t nTensors() const { return m_ctx ? gguf_get_n_tensors(m_ctx) : 0; }

    // Одиночный тензор по имени: имя, тип и размер в байтах.
    struct TensorInfo { enum ggml_type type; size_t bytes; };
    std::optional<TensorInfo> tensor(const char * name) const {
        if (!m_ctx) return std::nullopt;
        const int id = gguf_find_tensor(m_ctx, name);
        if (id == -1) return std::nullopt;
        return TensorInfo { gguf_get_tensor_type(m_ctx, id),
                            gguf_get_tensor_size(m_ctx, id) };
    }

    // Имена всех тензоров.
    QStringList tensorNames() const {
        QStringList out;
        if (!m_ctx) return out;
        out.reserve(qsizetype(nTensors()));
        for (size_t i = 0; i < nTensors(); ++i)
            out << QString::fromUtf8(gguf_get_tensor_name(m_ctx, int(i)));
        return out;
    }

    // UINT32 с допущением UINT64 (с сужением) — поведение getGgufDim.
    std::optional<uint32_t> u32Loose(const char * key) const {
        const int id = m_ctx ? gguf_find_key(m_ctx, key) : -1;
        if (id == -1) return std::nullopt;
        switch (gguf_get_kv_type(m_ctx, id)) {
        case GGUF_TYPE_UINT32: return gguf_get_val_u32(m_ctx, id);
        case GGUF_TYPE_UINT64: return uint32_t(gguf_get_val_u64(m_ctx, id));
        default: return std::nullopt;
        }
    }

private:
    gguf_context * m_ctx = nullptr;
};
