# Changelog

Здесь описаны значимые изменения в **Ancient Pulse**.

Формат следует [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
Версии приложения в `desktop/CMakeLists.txt` следуют [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.1.0-beta] - 2026-11-30

### Added
- Офлайн-установщик Windows с Qt и QML и мастер настройки GSI для Dota 2.
- Статистика матча, экономика, ключевые события и игровые таймеры. История матчей хранится в SQLite, события выбранного матча экспортируются в CSV.
- Прошивка для ESP32-C3 с дисплеем ST7789, подключением по USB и Wi-Fi, игровыми таймерами на TFT и образами для полной записи и OTA.

### Changed
- Проект получил имя **Ancient Pulse**, новый значок и пиксельный интерфейс Windows.
- Деинсталлятор удаляет локальную историю матчей, настройки, кэш, запись автозапуска и конфиги GSI приложения.

[Unreleased]: https://github.com/deexsed/AncientPulse/compare/0.1.0-beta...HEAD
[0.1.0-beta]: https://github.com/deexsed/AncientPulse/releases/tag/0.1.0-beta
