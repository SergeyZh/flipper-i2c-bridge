[![en](https://img.shields.io/badge/lang-en-blue.svg)](README.md)
[![ru](https://img.shields.io/badge/lang-ru-green.svg)](README.ru.md)

# I2C Bridge для Flipper Zero

Приложение (FAP) для Flipper Zero, которое превращает Flipper в USB → I2C мастер для
программатора `-P flipper` в [microsnander](https://github.com/OpenIPC/microsnander), прежде всего чтобы читать и писать SPI NAND на SoC
SigmaStar через их I2C ISP (мост на 0x49, отладочный порт на 0x59). Хост общается с
приложением через USB-последовательный порт Flipper по небольшому двоичному протоколу, см.
[PROTOCOL.md](PROTOCOL.md).

Что делает приложение:

- пока работает, забирает у CLI USB-порт Flipper (канал CDC 0) и возвращает его при выходе;
- выполняет одиночные I2C-транзакции на выводах 15/16 (внутренние подтяжки Flipper включены)
  одним из двух движков: **bit-bang** (по умолчанию; работает как i2c-algo-bit в Linux,
  ~20/50/100 кГц) или **аппаратный** I2C STM32 (20/100/400 кГц);
- показывает подключение, движок и скорость, счётчики транзакций и ошибок и состояние USB;
- в меню есть пункт **SigmaStar: start at power-on**, который ловит включение питания платы и
  включает ISP до старта загрузчика (нужно на платах, которые загружаются как обычно, например
  Aqara G3).

## Прошивка

Проверено на Momentum `mntm-011` (API 86.0), собрано SDK этого релиза. FAP нужно собирать под
API той прошивки, на которой он будет работать: берите SDK, соответствующий вашей прошивке
(официальной, Momentum, Unleashed, …). Приложение использует только вызовы CDC, CLI VCP, I2C и
GPIO, которые есть и в официальной прошивке, но на ней оно не проверялось.

## Сборка и установка

Нужны Python 3 и [ufbt](https://github.com/flipperdevices/flipperzero-ufbt).

```sh
python3 -m venv .venv
.venv/bin/pip install ufbt pyserial
export UFBT_HOME=$PWD/.ufbt          # SDK и тулчейн внутри репозитория

# SDK под прошивку, одно из:
.venv/bin/ufbt update                                    # официальный релиз
.venv/bin/ufbt update --hw-target f7 \
  --url=https://github.com/Next-Flip/Momentum-Firmware/releases/download/mntm-011/flipper-z-f7-sdk-mntm-011.zip

.venv/bin/ufbt            # сборка: dist/i2c_bridge.fap
.venv/bin/ufbt launch     # загрузить в /ext/apps/GPIO/ и запустить по USB
```

`ufbt launch` заканчивается ошибкой `Device not configured`: при запуске приложение
переподключает USB, так и должно быть. Вместо `ufbt launch` можно скопировать
`dist/i2c_bridge.fap` в `apps/GPIO/` на SD-карте (qFlipper или кардридер). Приложение
появится в **Apps → GPIO → I2C Bridge**.

## Подключение к плате SigmaStar

ISP SigmaStar висит на выводах UART-консоли: TX платы — это SDA, RX — SCL.

| Плата | Flipper |
|---|---|
| TX | вывод 15 (PC1, SDA) |
| RX | вывод 16 (PC0, SCL) |
| GND | вывод 8, 11 или 18 (GND) |

Уровни 3,3 В. Сильные внешние подтяжки не ставьте: на Aqara G3 вывод TX SoC не может прижать к
земле подтяжку 1,8 кОм. Внутренних подтяжек Flipper (~40 кОм) хватает до 100 кГц; только с ними
400 кГц аппаратного движка из-за медленных фронтов работает примерно на 280 кГц.

## Движки I2C

| Код SPEED | bit-bang (по умолчанию) | аппаратный |
|---|---|---|
| 0 | ~20 кГц | 20 кГц |
| 1 (по умолчанию) | ~50 кГц | 100 кГц |
| 2 | ~100 кГц | 400 кГц |

- **Bit-bang** управляет выводами как GPIO так же, как i2c-algo-bit в Linux (i2c-gpio на
  Raspberry Pi): отпускает линию и ждёт её, читает SDA при высоком SCL и не проверяет потерю
  арбитража. Ведомому SigmaStar при включении питания нужно именно это, поэтому запуск с Flipper
  всегда идёт через него.
- **Аппаратный** — I2C3 STM32. Он строгий (ошибки шины, потеря арбитража, занятая шина): на
  Aqara G3 он не ловит ISP при включении и даёт ошибки шины на 0x59–0x5B, зато когда мост ISP
  уже включён, читает флешку быстрее всего (~16 КБ/с на 400 кГц).

Движок выбирается в меню (**Engine**); коды SPEED в протоколе значат своё для каждого движка, см.
[PROTOCOL.md](PROTOCOL.md).

## Работа с microsnander

Программатор `-P flipper` есть в форке microsnander
[SergeyZh/microsnander](https://github.com/SergeyZh/microsnander/tree/flipper), ветка `flipper`
(предложен в OpenIPC/microsnander как pull request).

1. Запустите на Flipper **I2C Bridge**. На главном экране — выводы, движок и скорость, счётчики и
   `USB: off / on / open` (open — порт открыт программой на хосте).
2. Плата, которая загружается как обычно (Aqara G3, SSC336Q): когда загрузчик запущен, её
   консоль повторяет такты и мешает ISP, поэтому ISP нужно включить в первые миллисекунды после
   подачи питания. При выключенной плате нажмите **OK** (меню) → **SigmaStar: start at
   power-on**. Дождитесь `Power the board ON now` (0x49 молчит 300 мс) и включите питание
   платы. Приложение опрашивает 0x49 каждые ~0,2 мс (на низких скоростях — подряд без пауз),
   выполняет последовательность запуска и показывает результат каждого шага и ID флешки (у G3 —
   `2C 24`; запись 0x45 на ней не проходит, это нормально). **Back** отменяет ожидание. Запуск
   всегда идёт через bit-bang на текущем коде скорости; потом возвращается выбранный движок.
3. Запустите microsnander на хосте, например:

   ```sh
   microsnander -P flipper -m sigmastar <обычные опции microsnander>
   ```

   После запуска с Flipper собственный MSTAR microsnander отвергается ("bridge on already");
   он продолжает работу, так и должно быть.
4. Нажмите **Back** на Flipper, чтобы выйти из приложения; CLI вернётся на USB-порт.

Чтобы читать быстрее, когда мост ISP уже включён, переключите в меню **Engine** на hardware и
возьмите код скорости 2 (400 кГц). Скорость меняется в меню (**Speed**, влево/вправо) или с
хоста (команда SPEED).

## Тестовый скрипт

`tools/bridge_test.py` (Python 3 + pyserial) проверяет приложение по USB: HELLO, SPEED,
сканирование 0x00–0x7F пробой адреса, STATE и набор некорректных запросов. Если вместо
приложения отвечает CLI, скрипт так и скажет.

```sh
.venv/bin/python tools/bridge_test.py                 # сам найдёт /dev/cu.usbmodemflip_*
.venv/bin/python tools/bridge_test.py --port /dev/ttyACM0 --speed 0
.venv/bin/python tools/bridge_test.py --exit          # в конце EXIT: приложение выйдет, вернётся CLI
```

## Протокол

[PROTOCOL.md](PROTOCOL.md): кадры, команды, статусы, выводы и последовательность запуска
SigmaStar.

## Лицензия

[MIT](LICENSE).
