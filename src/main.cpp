#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
//#include <QQuickStyle>

#include "core/chat-model.h"
#include "core/llama-engine.h"
#include "core/silverbrain-engine.h"
#include "core/embedding-engine.h"
#include "core/search-settings.h"

/*
SilverBrain/
├── CMakeLists.txt
├── src/
│   ├── main.cpp
│   ├── core/
│   │   ├── llama-engine.h/.cpp        # обёртка над llama.cpp
│   │   ├── chat-model.h/.cpp          # добавить: QAbstractListModel для истории
│   │   ├── tools.h                    # инструменты для нейронки
│   │   ├── code-chunk.h               # структура фрагмента кода
│   │   ├── code-indexer.h/.cpp        # парсинг tree-sitter + построение индекса
│   │   ├── code-index.h/.cpp          # хранение индекса (chunks, BM25, HNSW)
│   │   ├── code-retriever.h/.cpp      # поиск (векторный + BM25 + fusion)
│   │   ├── gguf-helper.h              # Разбор заголовка gguf файла
│   │   ├── search-engine.h            # контроллер для поисковых систем
│   │   ├── web-search.h/.cpp          # движок поиска по интернету
│   │   ├── web-fetch.h/.cpp           # движок просмотра контекста из сети
│   │   ├── silverbrain-engine.h/.cpp  # обёртка над llama + embedding + code-indexer + code-retriever
│   │   └── embedding-engine.h/.cpp    # обёртка над llama.cpp для embedding
│   └── ui/
│       ├── qml.qrc
│       └── qml/                       
│           ├── main.qml               # главное окно
│           ├── CopyButton.qml         # кнопочка копирования контекста
│           ├── WebSettingsPage.qml    # форма для заполнения свойств поисковика
│           └── ChatBubble.qml         # форма для чата
└── third_party/llama.cpp/
    ├── llama.cpp/
    ├── hnswlib/ *.h   # vendor (header-only)
    └── tree-sitter/  # субмодуль + грамматики


*/

int main(int argc, char *argv[]) {
    qputenv("QT_QUICK_CONTROLS_STYLE", QByteArrayLiteral("Fusion"));
    QGuiApplication app(argc, argv);
    //QQuickStyle::setStyle(QStringLiteral("Fusion"));
    QQmlApplicationEngine engine;
    qmlRegisterType<SearchSettings>("SilverBrain", 1, 0, "SearchSettings");

    LlamaEngine *llamaEngine = new LlamaEngine(&app);
    EmbeddingEngine *embeddingEngine = new EmbeddingEngine(&app);
    ChatModel *chatModel = new ChatModel(&app);
    SilverBrainEngine *silverBrain = new SilverBrainEngine(llamaEngine, embeddingEngine, &app);
    
    engine.rootContext()->setContextProperty("llamaEngine", llamaEngine);
    engine.rootContext()->setContextProperty("chatModel", chatModel);
    engine.rootContext()->setContextProperty("silverBrain", silverBrain);
    engine.rootContext()->setContextProperty("embeddingEngine", embeddingEngine);

    // Не молчим, если QML не загрузился
#if QT_VERSION >= QT_VERSION_CHECK(6, 3, 0)
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     &app, []() { QCoreApplication::exit(-1); },
                     Qt::QueuedConnection);
    engine.load(QUrl(QStringLiteral("qrc:/qml/main.qml")));
#else
    // Qt5-путь: objectCreated приходит на каждый загруженный QML;
    // если после load корней нет — загрузка провалилась
    engine.load(QUrl(QStringLiteral("qrc:/qml/main.qml")));
    if (engine.rootObjects().isEmpty())
        return -1;
#endif

    return app.exec();
}
/*
Переменная окружения QT_QUICK_CONTROLS_STYLE позволяет выбрать один из встроенных стилей Qt Quick Controls. Вот список доступных вариантов: 
doc.qt.io
runebook.dev
Стиль	Описание
Basic	Базовый плоский стиль, который обеспечивает максимальную производительность.
Fusion	Стиль, ориентированный на десктопные приложения. Есть светлая и тёмная темы.
Imagine	Основан на графических ассетах (изображениях). Позволяет менять внешний вид без написания кода, просто заменив набор изображений.
macOS	Нативный стиль для macOS. Доступен только при работе приложения на этой платформе.
iOS	Нативный стиль для iOS. Доступен только при работе приложения на этой платформе.
Material	Реализует принципы материального дизайна Google (Material Design).
Universal	Основан на универсальных рекомендациях по дизайну Microsoft (Universal Design Guidelines).
FluentWinUI3	Современный нативный стиль для Windows 11 и выше, следующий гайдлайнам Fluent UI и WinUI 3.
Windows	Нативный стиль для Windows. Доступен только при работе приложения на этой платформе. 
doc.qt.io
qmlbook.github.io
radioprog.ru
Как задать стиль
Есть несколько способов установить нужный стиль:
Через переменную окружения QT_QUICK_CONTROLS_STYLE. Например: QT_QUICK_CONTROLS_STYLE=Material ./app. 
runebook.dev
В коде C++. Можно использовать QQuickStyle::setStyle("Material"). 
runebook.dev
Через конфигурационный файл qtquickcontrols2.conf. В секции [Controls] можно задать параметр Style. 
web.archive.org
С помощью аргумента командной строки. При запуске приложения можно добавить параметр -style, например: ./app -style Material. 
stackoverflow.com
Дополнительные возможности
Для некоторых стилей доступны дополнительные настройки:
Для Material можно задать тему (Theme), акцентный цвет (Accent), основной цвет (Primary), цвет переднего плана (Foreground) и фон (Background) в секции [Material] конфигурационного файла.
Для Imagine можно указать путь к пользовательским ассетам в секции [Imagine].
 
web.archive.org
Важный нюанс
Если стиль не задан явно, система использует стиль по умолчанию, который зависит от операционной системы:
Android: Material
iOS: iOS
Linux: Fusion
macOS: macOS
Windows: Windows
Остальные системы: Basic
*/