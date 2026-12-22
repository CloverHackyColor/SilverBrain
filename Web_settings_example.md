Показываю оба варианта — как они выглядят в той форме, что мы собрали. Поля беру из твоего `SearchEngine` (name, URL template, method, headers, key, format, пути к полям).

## Yandex Search API v2

| Поле формы | Значение |
|---|---|
| Name | `Yandex Search API v2` |
| URL template | `https://searchapi.api.cloud.yandex.net/v2/web/search` |
| Method | `POST` |
| API key | `AQVNxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx` (твой ключ) |
| Folder ID | `b1gxxxxxxxxxxxxxxxx` (ID каталога) |
| Response format | `xml` |
| POST body | `{"query":{"searchType":"SEARCH_TYPE_RU","queryText":"{query}"},"folderId":"{folderId}","responseFormat":"FORMAT_XML","pagesCount":1}` |
| Extra headers | `Content-Type: application/json` и `Authorization: Api-Key {key}` — по одному на строку |

Всё остальное (resultsPath, поля, regex) для `xml` не используется — парсер `parseYandexXml` разберёт выдачу сам. Это точная копия пресета, так что проще нажать кнопку пресета и вписать только два поля: key и folderId.

Проверочный запрос в поле Test: «диаметр планеты Нептун». Зелёный ответ — движок жив.

## Google (Custom Search JSON API)

Тут важный момент: у Google нет обычного «поискового API» — программный поиск идёт через связку **API-ключ + cx** (ID своей поисковой системы). Схема получения:

1. В [Google Cloud Console](https://console.cloud.google.com) создать проект и включить **Custom Search API**, затем создать API-ключ (раздел «Учётные данные»).
2. На [programmablesearchengine.google.com](https://programmablesearchengine.google.com) создать поисковую систему: в настройках включить «Поиск по всему Интернету» (иначе будет искать только по заданным сайтам). Скопировать её ID — это и есть `cx`.
3. Бесплатная квота — 100 запросов в день, дальше платно.

Так как `{cx}` не секрет (он и так светит в URL браузера), его вписываем прямо в шаблон URL — отдельное поле в форме не нужно:

| Поле формы | Значение |
|---|---|
| Name | `Google CSE` |
| URL template | `https://www.googleapis.com/customsearch/v1?key={key}&cx=b0xxxxxxxxxxxxxxxx:xxxxxxxxxxxx&q={query}&num={count}` (свой `cx` вместо части после `cx=`) |
| Method | `GET` |
| API key | `AIzaxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx` |
| Response format | `json` |
| Results path | `items` |
| Title field | `title` |
| URL field | `link` |
| Snippet field | `snippet` |
| Extra headers | ничего — ключ уже в URL |

Обрати внимание на две мелочи, из-за которых конфиги обычно не заводятся с первого раза:

- **`num` вместо `count`**: у Google лимит от 1 до 10, и твоя подстановка `{count}` сработает корректно, но если модель передаст большее число, Google вернёт ошибку 400 — можно жёстко прошить `num=5` и не зависеть от аргумента.
- **Подпись запросов**: Google считает запросы по ключу, так что публиковать сборку с ключом нельзя — ключ вводится каждым юзером через форму, что как раз и решено.

## Как они сработают в связке

Порядок в списке задаёшь радио-кнопкой. Рекомендую: Yandex первым (русскоязычная выдача, ~0,5 ₽/запрос), Google вторым (100 бесплатных в день — отлично живёт как фолбэк), Wikipedia последней (фактология без лимитов). `runWithFallback` начнёт с Yandex, при его ошибке уйдёт в Google, потом в Wikipedia — модель при этом вызывает инструмент один раз, перебор делает система.

Проверка обоих: Test в форме с запросом «Neptune diameter» — оба должны вернуть зелёный список с заголовками и ссылками. Если Google ответит ошибкой — посмотри текст в поле результата: чаще всего это «API key not valid» (не включён Custom Search API в проекте) или «cx invalid» (скопирован ID облака вместо ID поисковой системы) 🙂