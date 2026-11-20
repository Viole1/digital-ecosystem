# Digital Ecosystem — прошивка ESP32-S3 (N16R8)

ESP-IDF проект, который запускает ту же симуляцию, что и десктопный `DigitalEcosystemViewer`/`ecosystem`,
на ESP32-S3 (16 МБ флеша, 8 МБ octal PSRAM) и открывает к ней доступ по Wi-Fi: REST + WebSocket для
будущего фронтенда на компьютере. Архитектура подробно описана в
[docs/architecture.md](../../docs/architecture.md#15-прошивка-esp32-s3-мониторинг-и-управление-по-wi-fi).

## Сборка и прошивка

Нужен установленный ESP-IDF v6.1 (или совместимый). В Windows PowerShell:

```powershell
# один раз на сессию терминала: активирует idf.py и тулчейн
. C:\esp\v6.1.1\esp-idf\export.ps1

cd firmware\esp32
idf.py set-target esp32s3      # один раз на чистый checkout
idf.py menuconfig              # задать реальные SSID/пароль, см. ниже
idf.py build
idf.py -p COM5 flash monitor   # COMx — порт платы; Ctrl+] выходит из монитора
```

### Что настроить через `idf.py menuconfig`

Пункт меню **"Digital Ecosystem"**:

| Параметр | По умолчанию | Назначение |
|---|---|---|
| `WiFi SSID` / `WiFi password` | `myssid` / `mypassword` | **Обязательно сменить** — без этого устройство будет бесконечно и безвредно пытаться подключиться (экспоненциальная задержка до 30 с), веб-сервер при этом не запустится. |
| `World width/height` | 24×16 | Размер сетки мира, как в десктопном вьюере. |
| `Maximum population` | 100 | Жёсткий лимит популяции; симуляция сама его соблюдает. |
| `Simulation tick rate (Hz)` | 32 | Целевая скорость тактов (можно сменить на лету через `/api/control`). |
| `Internal heap warning/critical/recover (KB)` | 40/24/60 | Пороги сторожа памяти, см. ниже. |
| `HTTP server port` | 80 | Порт REST/WebSocket. |
| `WebSocket broadcast interval (ms)` | 500 | Как часто пушить состояние подписчикам `/ws`. |

Симуляция стартует и тикает **независимо от Wi-Fi** — веб-сервер появляется только после
подключения к сети и исчезает при разрыве связи, не влияя на саму симуляцию.

## Эндпоинты (после подключения к Wi-Fi, порт по умолчанию 80)

| Метод и путь | Описание |
|---|---|
| `GET /api/state` | JSON: `tick`, `population`, `max_population`, `paused`, `auto_paused`, `ticks_per_second`, `light_fraction`, `chemical_fraction`, `world_width`, `world_height`, `organisms[]` (`id`, `parent_id`, `x`, `y`, `energy`, `age`, `generation`, `color` — `"#rrggbb"`, цвет по родословной, см. `LineageColorTracker`). |
| `GET /api/metrics` | JSON с ресурсами ESP32: аптайм, свободная/минимальная internal- и PSRAM-память, число задач, запас стека `simulation_task`, статус/RSSI Wi-Fi, флаг `heap_guard_engaged`. |
| `GET /api/organism?id=N` | Полный разбор генома и история мутаций (`inspect_organism`, как в инспекторе десктопного вьюера), `text/plain`. 404, если организма с таким id нет среди живых. |
| `POST /api/control` | Тело `{"action":"pause"}` / `{"action":"resume"}` / `{"action":"speed","value":64}` / `{"action":"step","value":5}`. Команда кладётся в очередь `ControlCommand` — симуляция сама решает, когда её применить, и ничего не знает о HTTP. |
| `GET /ws` (WebSocket) | Тот же JSON, что и `/api/state`, рассылается всем подключённым каждые `BROADCAST_INTERVAL_MS`. |

Фронтенд — отдельный проект в [frontend/](../../frontend/README.md) (React + Vite): подключается по IP
устройства и использует все эндпоинты выше. REST-ответы содержат CORS-заголовки (`Access-Control-Allow-Origin: *`),
`OPTIONS /api/*` отвечает на preflight.

## Устройство прошивки

- `components/digital_ecosystem_core/` — не копия, а обёртка: компилирует `include/` и нужные `.cpp`
  корня репозитория напрямую, так что прошивка и десктоп всегда собирают один и тот же код симуляции.
- `main/simulation_task.cpp` — крутит `Simulation` на одном ядре (см. `app_main.cpp` — ядро 1),
  вычитывает очередь команд, публикует снимок состояния под мьютексом.
- `main/web_server.cpp`, `main/wifi_manager.cpp`, `main/resource_monitor.cpp` — Wi-Fi, HTTP/WebSocket
  и сторож памяти на другом ядре (ядро 0); знают о симуляции только через `shared_state.hpp` (чтение)
  и `control_queue.hpp` (запись команд).

## Память и производительность (замеры на плате)

- Раньше симуляция останавливалась сторожем памяти через ~3 минуты: `LineageTracker` и
  `LineageColorTracker` хранили запись о каждом рождённом организме (~17 рождений/с), а мелкие
  аллокации C++ лежали в internal RAM (~200 КБ), общей с Wi-Fi/lwIP. Internal heap падал примерно на
  40 КБ в минуту.
- Теперь: `main/psram_new.cpp` отправляет все C++ `new` в PSRAM, а `simulation_task.cpp` каждые 256
  тактов оставляет только родословное дерево живых (`retain_ancestry_of`/`retain_only`). Internal heap
  держится на ~235 КБ, PSRAM растёт медленно (рост пропорционален глубине родословной — порядка
  нескольких КБ в минуту, поле `lineage_records` в `/api/state`).
- Симуляция в `-Og` на 160 МГц тратила ~44 мс на такт (22 такта/с вместо 32); в `sdkconfig.defaults`
  включены `-O2` и 240 МГц. Мьютекс состояния теперь держится не дольше 20 мс за итерацию, иначе
  WebSocket-рассылка и REST ждали по 2+ секунды.

## Известные ограничения

- Реальная проверка REST/WebSocket по Wi-Fi требует настоящих SSID/пароля и клиента в той же сети.
  Устойчивость к обрыву Wi-Fi проверялась без падений устройства.
- Фронтенд проверен в браузере против реального устройства (REST, WebSocket, управление, инспектор).
