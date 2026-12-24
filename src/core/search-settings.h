#pragma once
#include <QObject>
#include <QThreadPool>
#include <QMetaObject>
#include "search-engine.h"
#include "web-search.h"

class SearchSettings : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    static SearchEngine fromMap(const QVariantMap & m) {
        return SearchEngine::fromJson(QJsonObject::fromVariantMap(m));
    }

    // Список движков для таблицы в UI
    Q_INVOKABLE QVariantList engines() const {
        QVariantList out;
        const auto list = SearchEngineStore::load();
        for (int i = 0; i < list.size(); ++i) {
            QVariantMap m = list[i].toJson().toVariantMap();
            m["active"] = (i == SearchEngineStore::activeIndex());
            out << m;
        }
        return out;
    }

    Q_INVOKABLE void setActive(int idx) {
        SearchEngineStore::setActiveIndex(idx);
        emit changed();
    }

    // Черновик пресета для предзаполнения формы
    Q_INVOKABLE QVariantMap presetDraft(const QString & name) const {
        for (const auto & p : SearchPresets::all())
            if (p.name == name) {
                QVariantMap m = p.toJson().toVariantMap();
                m["key"] = QString();      // ключ юзер заполняет сам
                m["folderId"] = QString();
                return m;
            }
        return {};
    }

    Q_INVOKABLE void addEngine(const QVariantMap & m) {
        SearchEngine e = fromMap(m);
        if (e.method.isEmpty())
            e.method = e.bodyTemplate.isEmpty() ? "GET" : "POST";
        auto list = SearchEngineStore::load();
        list.append(e);
        SearchEngineStore::save(list);
        emit changed();
    }

    Q_INVOKABLE void updateEngine(int idx, const QVariantMap & m) {
        auto list = SearchEngineStore::load();
        if (idx < 0 || idx >= list.size()) return;
        SearchEngine e = fromMap(m);
        if (e.method.isEmpty())
            e.method = e.bodyTemplate.isEmpty() ? "GET" : "POST";
        list[idx] = e;
        SearchEngineStore::save(list);
        emit changed();
    }

    Q_INVOKABLE void removeAt(int idx) {
        auto list = SearchEngineStore::load();
        if (idx < 0 || idx >= list.size()) return;
        list.removeAt(idx);
        SearchEngineStore::save(list);
        if (SearchEngineStore::activeIndex() >= list.size())
            SearchEngineStore::setActiveIndex(qMax(0, int(list.size()) - 1));
        emit changed();
    }

    // Тест черновика: запрос уходит в отдельном потоке, UI не блокируется
    Q_INVOKABLE void testDraft(const QVariantMap & m, const QString & query) {
        auto eng = std::make_shared<SearchEngine>(fromMap(m));
        QThreadPool::globalInstance()->start([this, eng, query] {
            const QString res = WebSearch::run(*eng, query, 5);
            QMetaObject::invokeMethod(this, [this, res] {
                emit testResult(res);
            }, Qt::QueuedConnection);
        });
    }

signals:
    void changed();
    void testResult(const QString & text);
};
