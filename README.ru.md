# EleksTube Reborn

[English](README.md) · **Русский**

Неофициальная прошивка для **EleksTube IPS PR1** (Gen2, ESP32, 4 МБ). На четырёх экранах часы и минуты. На двух оставшихся можно, например, подсветить сегодняшний день недели и показать календарь на месяц. Секунды тоже можно вернуть.

**1.4.0-rc1** · Релиз-кандидат. На одном экземпляре PR1 проверили чистую установку по USB, открытие и закрытие страницы настройки, запуск без сети с часами реального времени и переключение всех шести циферблатов. Подключение к Wi-Fi, MQTT и восстановление после сбоя в этой сборке ещё не проверяли. Другие ревизии не тестировали.

![EleksTube PR1 · VFD](docs/img/pr1-vfd.jpg)

## На самих часах

- Шесть циферблатов — Neon, LED, VFD, Thin, CRT и Pixel. Прошивка рисует цифры программно.
- Два виджета можно поставить по краям или рядом с любой стороны. На выбор есть дата, день недели, неделя, календарь и секунды.
- Ночью по расписанию цифры тускнеют. Можно включить красную палитру.
- В режиме заставки все шесть экранов работают вместе. За каждым экраном стоит RGB-светодиод. Он светит назад и меняет цвет в такт анимации.

| Волны | Северное сияние | Ракета |
|:---:|:---:|:---:|
| ![Waves](docs/img/waves.gif) | ![Aurora](docs/img/aurora.gif) | ![Rocket](docs/img/rocket.gif) |

![Шесть циферблатов и варианты виджетов](docs/img/faces-widgets-ru.png)

<details>
<summary>Циферблаты, заставки и меню в симуляторе</summary>

![Neon · LED · VFD · Thin · CRT · Pixel](docs/img/overview.png)

![Menu](docs/img/on-device-menu.png)

</details>

## Как собрать

Готовый релиз пока не опубликован. Для сборки нужны Python, Bash и PlatformIO. Выполни команды из корня свежей копии проекта в виртуальном окружении Python. Если уже есть свой `_USER_DEFINES.h`, сохрани его.

```bash
python -m pip install platformio 'esptool>=5,<6'
cp -n 'include/_USER_DEFINES - empty.h' include/_USER_DEFINES.h
pio run -e EleksTube_Gen2
bash tools/make_release_bins.sh EleksTube_Gen2 release
```

## Первая установка по USB

**Запись сотрёт всю память часов.** Сначала проверь модель и размер памяти. Заводская прошивка привязана к конкретным часам. Сохрани две совпадающие копии в отдельной папке вне репозитория. Они могут содержать пароли. Никому их не отправляй.

Команды для macOS и Linux. Замени `/dev/ttyUSB0` в первой строке на порт своих часов. На macOS он обычно начинается с `/dev/cu.`. Если чтение прервалось, размер отличается от 4 194 304 байт или файлы расходятся, остановись.

```bash
PORT='/dev/ttyUSB0'
BACKUP=$(mktemp -d "$HOME/EleksTube-backup.XXXXXXXX") &&
echo "$BACKUP" &&
python -m esptool --chip esp32 --port "$PORT" --baud 115200 --after no-reset read-flash 0x0 0x400000 "$BACKUP/a.bin" &&
python -m esptool --chip esp32 --port "$PORT" --baud 115200 --after no-reset read-flash 0x0 0x400000 "$BACKUP/b.bin" &&
test "$(wc -c < "$BACKUP/a.bin")" -eq 4194304 &&
cmp "$BACKUP/a.bin" "$BACKUP/b.bin" && echo 'Backup OK'
```

Только после сообщения **Backup OK** выполни в том же терминале

```bash
python -m esptool --chip esp32 --port "$PORT" --baud 115200 write-flash --erase-all 0x0 release/EleksTube_Gen2_v1.4.0-rc1_full.bin
```

Когда увидишь **WEB SETUP**, подключись телефоном к сети с экрана часов и открой `http://192.168.4.1`. Сеть настройки открытая. Настраивай часы в безопасном месте. Укажи Wi-Fi 2,4 ГГц и нажми **Save and restart**. MQTT можно оставить пустым. Для работы без сети выбери **Close without changes**. Вернуться к настройке можно через меню часов.

Для восстановления в той же сессии замени путь к `*_full.bin` в команде записи на `"$BACKUP/a.bin"`. Используй только копию с этих часов.

## Сеть и диагностика

- Сборка с пустым шаблоном отключает OTA и веб-отчёты о сбоях. Для своей сборки задай `OTA_PASSWORD` и `PR1_DIAG_TOKEN` в локальном `include/_USER_DEFINES.h` перед сборкой. Храни такие бинарники у себя.
- Файл `*_ota.bin` содержит только приложение. Для первой установки нужен `*_full.bin`. Если установить пустую сборку по OTA, следующее обновление потребует кабеля.
- MQTT поддерживает обнаружение в Home Assistant. На порту 8883 используется TLS. Для проверки сертификата брокера задай `MQTT_TLS_CA_PEM`. Без него часы не проверяют подлинность сервера. Не открывай порты 3232 и 8080 в интернет.

## Проверка без часов

Для [симулятора](sim/README.md) и [тестов](tests/README.md) нужны Emscripten и Node.js.

```bash
bash sim/build.sh sim/out
node tests/smoke.mjs sim/out/pr1sim.js
```

Версия Reborn от 11 декабря 2026 года основана на EleksTubeHAX. Изменены отрисовка, виджеты, меню и сетевые настройки. Проект не связан с EleksMaker. Гарантий нет. Устанавливаешь на свой риск.

## Благодарности и лицензия
Основа: [EleksTubeHAX](https://github.com/aly-fly/EleksTubeHAX): Mark Smith (Smitty), Aljaz Ogrin (aly-fly), Clemens Sutor (Martinius79),
@victorvuelma и @gamba69 (Home Assistant) и остальные авторы из [README_UPSTREAM.md](README_UPSTREAM.md). Лицензия **GPL-3.0**, см. [LICENSE](LICENSE).
Модули `lib/esp32-guard`, `lib/esp32-par` и `lib/rgb565-shade` написаны для этого проекта и доступны также по лицензии MIT
(файл `LICENSE` в каждом из них).
