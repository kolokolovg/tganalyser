# Инструкции для агентов: tganalyser

## Обзор проекта

`tganalyser` — консольный инструмент на C++17 для анализа участников Telegram-чатов и их активности. Работает через TDLib, хранит данные в PostgreSQL, генерирует Markdown- и PDF-отчёты.

## Сборка и запуск

- C++17, CMake 3.16+
- CMake сам скачивает зависимости: `nlohmann_json` v3.11.3, TDLib (`a17f87c4`), `libharu` v2.4.4
- Системные зависимости: PostgreSQL (libpq), OpenSSL, zlib
- В `CMakeLists.txt` жёстко прописаны пути Homebrew для macOS (`/opt/homebrew/opt/...`)

```bash
mkdir build && cd build
cmake ..
make -j
```

При сборке директория `migrations/` копируется рядом с бинарником.
Для запуска рядом с бинарником должны лежать `config.json` и шрифт `NotoSans-Regular.ttf`.

## Быстрый старт

```bash
docker compose up -d postgres
cp config.json.example config.json
# заполнить api_id, api_hash, phone
./tganalyser --config config.json --chat-id -1001234567890 --days 30
```

## Флаги CLI

| Флаг | Описание |
|---|---|
| `--mode members` | Единственный реализованный режим |
| `--chat-id ID` | ID чата/супергруппы |
| `--days N` | Период анализа в днях (по умолчанию 30) |
| `--config FILE` | Путь к `config.json` |
| `--tdlib DIR` | Директория базы TDLib (по умолчанию `tdlib`) |
| `--output DIR` | Директория для отчётов |
| `--force-update` | Принудительно обновить профили всех пользователей из Telegram |
| `--no-pdf` | Не генерировать PDF |
| `--quiet`, `-q` | Подавить вывод прогресса |
| `-h`, `--help` | Показать справку |

## Структура базы данных

- `chats` — метаданные чатов
- `participants` — участники чатов + статистика активности
- `messages` — метаданные сообщений (без текста)
- `chat_fetch_state` — якоря инкрементальной выгрузки (`min_message_id`, `max_message_id`, `min_date`, `max_date`, `message_count`)
- `schema_migrations` — применённые миграции

Миграции лежат в `migrations/` и применяются автоматически при запуске.

## Ключевые решения

- Для получения сообщений используется `searchChatMessages`. Он возвращает сообщения в обратном хронологическом порядке и **не поддерживает фильтр по диапазону `msg_id`** — только якорь `from_message_id` + `limit`/`offset`.
- Инкрементальная выгрузка двухпроходная:
  - **Forward** — `from_message_id = last_known_max_id`, догрузка новых сообщений.
  - **Backward** — `from_message_id = last_known_min_id`, догрузка старых сообщений, если новый `--days` охватывает период раньше сохранённого `min_date`.
- Таким образом уже выгруженные сообщения повторно не читаются из Telegram.
- `chat_fetch_state` обновляется только после успешного `upsert_messages`.
- `upsert_messages` разбивает вставку на батчи по 5000 сообщений, чтобы не упираться в лимит PostgreSQL на 65535 параметров в одном запросе.
- Профили пользователей кэшируются в PostgreSQL. Для обновления используй `--force-update`.
- Для PDF нужен TrueType-шрифт с таблицей `cmap` формата 0 или 4 (ограничение libharu). По умолчанию: `NotoSans-Regular.ttf`.
- Время в отчётах форматируется через `localtime_r` — в локальной таймзоне запуска.

## Соглашения по коду

- C++17, `std::int64_t` для Telegram ID и Unix timestamp.
- Используем RAII; TDLib-клиент закрывается в деструкторе.
- UI-текст и сообщения пользователю — на русском.
- Прогресс пишем в `stderr`, подавляется флагом `--quiet`.

## Известные ограничения

- `libharu` v2.4.4 не поддерживает символы вне BMP (большинство emoji и редкие скрипты). Они будут отображаться пустыми квадратиками или пропадать.
- `searchChatMessages` не умеет фильтровать по диапазону `msg_id`, поэтому расширение периода назад всё ещё может проходить постранично.
- Поле `chat_fetch_state.message_count` может расходиться с `COUNT(*) FROM messages` после исторических ошибок вставки, даже если якоря (`min/max_message_id`, `min/max_date`) совпадают с реальностью. При необходимости добавь проверку консистентности.

## Распространённые проблемы

- `number of parameters must be between 0 and 65535` — вставка слишком большого батча сообщений. Решение: батчинг в `Db::upsert_messages`.
- Пустые username у старых записей — TDLib 1.8+ возвращает username в `user.usernames`, а не в `user.username`. Исправлено в `client.cpp`, но уже сохранённые пустые username обновляются только через `--force-update`.
- Старые отчёты не удаляются; при каждом запуске создаются новые файлы `report_<chat_id>_<timestamp>.md/pdf`.
