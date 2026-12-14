# superx

Консольная утилита для Windows: разбирает образ динамических разделов Android (`super.img`)
на отдельные разделы, позволяет их править и собирает образ обратно — вплоть до побайтового
совпадения с оригиналом.

C++ / Win32, без сторонних библиотек. Один исполняемый файл, сборки x64 и x86.
Подробная справка — `help/superx.chm`.

## Возможности

- **Точная пересборка.** `--layout exact` воспроизводит образ по сохранённой раскладке:
  те же смещения, порядок таблиц, версия заголовка, флаги, выравнивание.
- **Читаемый проект.** Раскладка хранится в текстовом файле с секциями и размерами вида
  `64 KiB`, `1.5 MiB` — правится в блокноте.
- **Все типы super:** без A/B, A/B и A/B/C, retrofit с суффиксами слотов, Virtual A/B.
- **Sparse:** читает сжатые образы Android sparse и умеет их собирать (`--sparse`).
- **Контроль целостности:** SHA-256 для геометрии и метаданных, автоматический переход
  на резервные копии, проверка пересечений и границ.
- **Группы:** лимит группы поднимается автоматически, если в super есть место.
- **Без зависимостей:** не нужны .NET, Java, Python, драйверы и права администратора.

## Быстрый старт

```bat
superx dump super.img                      :: что внутри
superx unpack super.img -o work            :: разделы + проект
superx make work\super.project.txt -o super.new.img
superx verify super.new.img --against super.img
```

Если правок не было, последняя команда скажет `образы идентичны` — пересборка побайтовая.

## Команды

| Команда | Назначение |
|---|---|
| `dump <super.img>` | отчёт: геометрия, группы, разделы, extents |
| `unpack <super.img> -o <dir>` | разборка: `super.project.txt` + `partitions\*.img` |
| `make <project.txt> -o <img>` | сборка образа |
| `verify <img> [--project f] [--against img]` | проверка структуры и сверка |
| `refresh <project.txt>` | пересчитать `sha256` разделов после правки |
| `join <part.0> -o <img>` | склейка `super.img.0`, `.1`, … и список границ |
| `split <img> -o <prefix>` | нарезка образа по границам или `--part-size` |
| `remove <project.txt> <part>` | удалить раздел из проекта |
| `extract <img> <part> -o <f>` | достать один раздел без проекта |
| `doctor [<path>]` | проверить диск, место и окружение |
| `selftest` | самопроверка (SHA-256, метаданные, sparse) |

Полезные ключи:

- `make --layout auto` — разложить разделы заново (когда размеры изменились);
- `make --device-size auto` — подобрать размер super по последнему концу extents;
- `make --save-project` — сохранить новую раскладку в проект;
- `make --sparse` — сжатый образ для fastboot;
- `make --no-grow-groups` — не поднимать лимиты групп;
- `make --rw[=system_a,vendor_a]` — снять атрибут `readonly` (без списка — у всех разделов);
- `make --ro[=…]` — вернуть `readonly`;
- `unpack --hash` — считать контрольные суммы разделов (медленнее);
- `unpack --slot N --suffix` — нужный слот A/B и суффиксы `_a`/`_b`;
- `join --manifest f` — куда сохранить границы частей (по умолчанию `<образ>.parts.txt`);
- `split --manifest f` / `split --part-size 2G` — резать по сохранённым границам или равными кусками;
- `unpack --only system_a,vendor_a` — извлечь только нужные разделы;
- `make --dry-run` — показать план сборки без записи;
- `dump --slot all` — сводка по всем слотам метаданных.

Размеры в аргументах можно писать как `65536`, `64K`, `64 KiB`, `1.5 MiB`.

## Формат проекта

```ini
superx-project 2

[geometry]
metadata_max_size = 64 KiB
metadata_slots = 2
logical_block_size = 4 KiB

[metadata]
version = 10.2
flags = virtual_ab

[device]
name = super
size = 16 MiB
first_data = 1 MiB
alignment = 1 MiB

[group main]
maximum = 0

[partition system_a]
group = main
attributes = readonly
image = partitions/system_a.img
extent = 1 MiB @ 1 MiB

[partition vendor_a]
group = main
attributes = readonly
image = partitions/vendor_a.img
extent = 300 KiB @ 2 MiB
extent = 4 KiB zero
```

`extent = <размер> @ <физический адрес>` для данных и `<размер> zero` для «дырки» из нулей.
Флаги — словами: `readonly`, `slot_suffixed`, `updated`, `disabled`, `virtual_ab`, `overlays`,
`none`; комбинации через `|`.

## Пример

В каталоге `example/` — готовый образ и bat-скрипты, которые прогоняют полный цикл:
информация в файл, распаковка, точная пересборка, правка разделов, рост группы, sparse.

```bat
cd example
run-all.bat          :: x64
run-all.bat x86      :: x86
```

Отчёты складываются в `example/out/`. Пример самодостаточен: у него свои копии
`superx.exe` и `superx-x86.exe`.

## Сборка

| Что | Как |
|---|---|
| x64 | `build.bat` — MinGW g++ (приоритет) или MSVC |
| x86 | `build-x86.bat` — MSVC Build Tools (`vcvarsall x86`) |
| справка CHM | `help\build-help.bat` — нужен HTML Help Workshop |

Готовые файлы появляются в `bin/`. Обе сборки статически линкуют CRT: нужны только
системные `KERNEL32` и `SHELL32`, распространяемый пакет Visual C++ не требуется.

Иконка рисуется кодом: `g++ -O2 -o tools\mkicon.exe tools\mkicon.cpp`, затем
`tools\mkicon.exe assets\superx.ico`.

## Ограничения

- Образы больше 4 ГБ поддерживаются и на x86: все смещения 64-битные. Проверено на 5 ГиБ.
- Файл больше 4 ГБ нельзя создать на FAT32 — используйте NTFS или exFAT.
- COW-снапшоты Virtual A/B лежат в разделе `metadata`, а не в super: сохраняется только флаг.
- Правка разделов ломает AVB / dm-verity — после прошивки нужно отключить проверку
  или пересобрать `vbmeta`.
- Ключ `--rw` снимает только атрибут `readonly` в метаданных: это разрешает device-mapper
  создать раздел записываемым, но не отключает dm-verity/AVB и не делает файловую систему
  записываемой (erofs, например, остаётся только для чтения).

## Структура

```
src/      исходники (C++17, Win32)
assets/   иконка и ресурсы
tools/    генератор иконки
help/     исходники справки и собранный superx.chm
example/  самодостаточный пример с bat-скриптами
test/     проекты и эталонные образы для проверок
```

## Лицензия

MIT — см. [LICENSE](LICENSE).
