# Flipper I2C bridge protocol, version 1

The Flipper Zero app ("I2C Bridge", repo ~/IdeaProjects/flipper-i2c-bridge) turns the Flipper
into a USB→I2C master for microsnander (`-P flipper`), first of all for the SigmaStar ISP
(`-m sigmastar`, bridge at 0x49, debug port 0x59).

## Transport

- USB CDC ACM of the Flipper, VID:PID 0483:5740, **CDC channel 0** in the single-CDC config.
  While the app runs it takes channel 0 away from the CLI (as the GPIO → USB-UART bridge app
  does for channel 0) and gives it back on exit. Host side: the data interface's two bulk
  endpoints; the line coding / baud rate do not matter. The host may set DTR; the app must not
  depend on it.
- Strict request/response: the host sends one request, waits for its response (timeout 1 s),
  only then sends the next. Bytes are raw binary, no framing beyond the headers below.

## Frames

Request:  `cmd` (1) · `len` (1) · payload (`len` bytes, 0..255)
Response: `cmd | 0x80` (1) · `status` (1) · `len` (1) · payload (`len` bytes)

Status: 0 OK · 1 NACK (the address or a data byte was not acknowledged) · 2 bad request
(unknown cmd, wrong length, over the limit) · 3 bus error / timeout · 4 unsupported.

A host that gets anything else (for example the CLI banner/prompt of a Flipper with the app not
running) must say so plainly: "start the I2C Bridge app on the Flipper".

## Commands

| cmd | name | request payload | response payload (status 0) |
|---|---|---|---|
| 0x01 | HELLO | — | `"I2CB"` · proto version (1) = 1 · max data bytes per transaction (1) = 64 |
| 0x02 | SPEED | code (1): 0, 1, 2 (see "I2C engines" below); 3 (750 kHz) → status 4 | — |
| 0x03 | WRITE | addr7 (1) · data (1..64) | — |
| 0x04 | READ | addr7 (1) · n (1) = 0..64 | n bytes |
| 0x05 | STATE | — | isp_started (1): 1 if the on-device SigmaStar start (below) succeeded since the app started, else 0 |
| 0x06 | EXIT | — | — (the app sends the response, then exits and gives CDC channel 0 back to the CLI, as Back does) |

- One WRITE or READ is exactly one I2C transaction: START, address, data, STOP. No repeated
  start, no combined transactions.
- READ with n = 0 is the address probe: the address goes with the **read** bit, one byte is
  read and NACKed, the data is dropped; status 0 if the address was ACKed, 1 if not. (A
  zero-length transfer is not used: some controllers report it as done for every address.)
- WRITE with no data is a bad request (status 2).
- Default after the app starts: bit-bang engine, speed code 1 (~50 kHz).
- EXIT (0x06) is an addition to version 1 made in the app repo (the version stays 1; a host that
  does not use it is not affected). It lets a script give the port back to the CLI without
  pressing Back on the Flipper. On start and on exit the app reconnects USB, so the port
  disappears and comes back (about a second).
- A request cut off partway (a killed host, or a modem manager sending "AT\r", which reads as
  cmd 0x41 len 0x54) is dropped once no new bytes have come for ~100 ms, so the next request
  is parsed from its first byte.

## I2C engines (app side)

The app has two I2C engines on the same pins. The engine is chosen in the app's menu, not by the
protocol; SPEED codes mean different clocks per engine:

| code | bit-bang (default) | hardware (STM32 I2C3) |
|---|---|---|
| 0 | ~20 kHz | 20 kHz |
| 1 | ~50 kHz | 100 kHz |
| 2 | ~100 kHz | 400 kHz (~280 kHz with the internal pull-ups only) |

- **Bit-bang** works like Linux i2c-algo-bit: lines are driven low or released, SCL is waited
  for after release (clock stretching, 10 ms timeout → status 3), SDA is sampled while SCL is
  high, no arbitration or bus-busy checks. Status 3 means only "SCL stayed low". The bit-bang
  clocks are nominal (half-period 25/10/5 µs); the real clock is a little slower.
- **Hardware** is the STM32 I2C3: it reports bus errors and lost arbitration (status 3) and
  waits for a busy bus. On the Aqara G3 it cannot catch the ISP at power-on, and while the
  bridge is on it gives status 3 at 0x59–0x5B where the Raspberry Pi's i2c-gpio got ACK at
  0x59. With the bridge already on it reads the flash fastest: ~16 KB/s at 400 kHz against
  ~6.7 KB/s at 100 kHz.

## Electrical (app side)

- External I2C of the Flipper: SDA = PC1 = **pin 15**, SCL = PC0 = **pin 16**, GND = pin 8/11/18, 3.3 V.
- The app enables the internal pull-ups on PC0/PC1 (open drain). No strong external pull-ups:
  on the G3 the SoC's TX pad cannot pull a 1.8 kΩ pull-up low (seen on a Raspberry Pi).
- Wiring to a SigmaStar board: board TX → SDA (pin 15), board RX → SCL (pin 16), GND → GND.

## On-device SigmaStar start (app menu, not a protocol command)

On a board that boots normally (Aqara G3, SSC336Q) the console echoes the SCL clocks back on
SDA once it runs, and every write fails. What works (verified on the G3 with a Raspberry Pi):
start the bridge within a few ms of power-on, before the IPL prints. The app has a menu item
"SigmaStar: start at power-on" that:

0. always uses the bit-bang engine at the current speed code, whatever engine is selected (the
   selected engine is back once the start is done or cancelled);
1. polls 0x49 with the address probe (READ n = 0) every ~0.2 ms (or back to back when a probe
   takes longer: ~0.4 ms at ~50 kHz);
2. once 0x49 has been silent ≥ 300 ms and answers again (the board was just powered on), runs at
   once, ignoring individual failures (on the G3 the write of 0x45 fails, the rest pass):
   - 0x59 WRITE "SERDB"
   - 0x59 WRITE 81, 83, 84, 53, 7F, 35, 71 (each a separate one-byte write)
   - 0x59 WRITE 10 00 00 0E 12 00 00; 0x59 WRITE 10 00 00 0E 12 00; 0x59 READ 1 (expect 00)
   - 0x59 WRITE 34; 0x59 WRITE 45
   - 0x49 WRITE "MSTAR"
   - check: 0x49 WRITE 10 9F 00; 0x49 WRITE 11; 0x49 READ 2 (the G3 gives 2C 24); 0x49 WRITE 12
3. shows each step's result and the ID on screen; sets isp_started = 1 if the ID is not FF FF/00 00.

The bus stays usable over USB after it: microsnander's own attach then sees its MSTAR refused
("bridge on already"), ends the command and goes on — that is expected.

Measured on the G3 through a Raspberry Pi (i2c-gpio, ~25-40 kHz): with the old microsnander,
which sent 0x11 before every read call, the SPI NAND read as `24 24 24`; one 0x11 per command
fixes it (commit a09a124 on branch rpi-i2c). Expected chip: MICRON MT29F2G01, ID 2C 24,
256 MB; block 0 starts with "MSTARSEMIUSFDCIS".
