#pragma once

#include <furi.h>

/* I2C engines: bit-banged GPIO (default, like Linux i2c-algo-bit) or the STM32 I2C3 */
typedef enum {
    BridgeEngineBitbang,
    BridgeEngineHw,
    BridgeEngineCount,
} BridgeEngine;

#define BRIDGE_ENGINE_DEFAULT BridgeEngineBitbang

/* Speed codes of the SPEED command: 0, 1, 2. Bit-bang: ~20, ~50, ~100 kHz; hardware: 20, 100,
 * 400 kHz (see bridge_speed_khz). */
#define BRIDGE_SPEED_COUNT   3
#define BRIDGE_SPEED_DEFAULT 1

/* Statuses of protocol responses and of single I2C transactions */
#define BRIDGE_ST_OK          0
#define BRIDGE_ST_NACK        1
#define BRIDGE_ST_BAD_REQUEST 2
#define BRIDGE_ST_BUS_ERROR   3
#define BRIDGE_ST_UNSUPPORTED 4

/* "SigmaStar: start at power-on" */
typedef enum {
    SsPhaseIdle,
    SsPhaseWaiting,
    SsPhaseDone,
} SsPhase;

#define SS_STEP_COUNT 18

typedef struct {
    /* USB */
    bool usb_connected; /* configured by the host */
    bool usb_port_open; /* DTR set (display only, the protocol does not depend on it) */

    /* Bridge */
    BridgeEngine engine; /* selected in the menu; the SigmaStar start always uses bit-bang */
    uint8_t speed;
    uint32_t xfers; /* WRITE/READ transactions over USB */
    uint32_t nacks;
    uint32_t bus_errors;
    bool isp_started;

    /* SigmaStar start */
    SsPhase ss_phase;
    bool ss_answering; /* 0x49 answered the last probe */
    uint32_t ss_silent_ms; /* how long 0x49 has been silent */
    uint32_t ss_polls_per_s;
    uint8_t ss_status[SS_STEP_COUNT];
    uint8_t ss_reg; /* byte read back from 0x59 */
    uint8_t ss_id[2]; /* SPI NAND ID read through 0x49 */
    uint32_t ss_duration_ms;
} BridgeState;

typedef struct Bridge Bridge;

typedef void (*BridgeExitCallback)(void* context);

/** Takes CDC channel 0 from the CLI, acquires the external I2C and starts serving requests. */
Bridge* bridge_start(BridgeExitCallback exit_cb, void* context);

/** Stops the worker, gives USB back to the CLI and releases I2C (pins go to analog). */
void bridge_stop(Bridge* bridge);

void bridge_get_state(Bridge* bridge, BridgeState* state);

void bridge_set_speed(Bridge* bridge, uint8_t speed);

void bridge_set_engine(Bridge* bridge, BridgeEngine engine);

/** Starts waiting for the SigmaStar board's power-on. */
void bridge_ss_arm(Bridge* bridge);

/** Stops waiting (results of a finished run are kept). */
void bridge_ss_cancel(Bridge* bridge);

uint32_t bridge_speed_khz(BridgeEngine engine, uint8_t speed);

const char* bridge_engine_name(BridgeEngine engine);
