#include "bridge.h"

#include <furi.h>
#include <gui/gui.h>
#include <gui/elements.h>
#include <input/input.h>

typedef enum {
    ScreenStatus,
    ScreenMenu,
    ScreenSigmaStar,
} Screen;

typedef enum {
    MenuEngine,
    MenuSpeed,
    MenuSigmaStar,
    MenuCount,
} MenuItem;

typedef enum {
    AppEventInput,
    AppEventExit,
} AppEventType;

typedef struct {
    AppEventType type;
    InputEvent input;
} AppEvent;

typedef struct {
    FuriMessageQueue* queue;
    ViewPort* view_port;
    Gui* gui;
    Bridge* bridge;
    volatile Screen screen;
    volatile uint8_t menu_index;
} App;

static const char* st_name(uint8_t status) {
    switch(status) {
    case BRIDGE_ST_OK:
        return "ok";
    case BRIDGE_ST_NACK:
        return "NACK";
    default:
        return "ERR";
    }
}

static void draw_status(Canvas* canvas, const BridgeState* st) {
    char line[40];

    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 0, 9, "I2C Bridge");
    canvas_set_font(canvas, FontSecondary);
    const char* usb = !st->usb_connected ? "USB: off" : st->usb_port_open ? "USB: open" : "USB: on";
    canvas_draw_str_aligned(canvas, 128, 9, AlignRight, AlignBottom, usb);

    canvas_draw_str(canvas, 0, 19, "SDA pin 15 SCL pin 16 GND 18");
    snprintf(
        line,
        sizeof(line),
        "I2C: %s, %lu kHz",
        bridge_engine_name(st->engine),
        bridge_speed_khz(st->engine, st->speed));
    canvas_draw_str(canvas, 0, 29, line);
    snprintf(
        line,
        sizeof(line),
        "Xfers: %lu  ISP: %s",
        st->xfers,
        st->isp_started ? "started" : "no");
    canvas_draw_str(canvas, 0, 39, line);
    snprintf(line, sizeof(line), "NACK: %lu  Bus err: %lu", st->nacks, st->bus_errors);
    canvas_draw_str(canvas, 0, 49, line);

    elements_button_center(canvas, "Menu");
}

static void draw_menu(Canvas* canvas, const BridgeState* st, uint8_t index) {
    char engine[32];
    char speed[32];

    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 0, 9, "I2C Bridge: menu");
    canvas_set_font(canvas, FontSecondary);

    snprintf(engine, sizeof(engine), "Engine: < %s >", bridge_engine_name(st->engine));
    snprintf(
        speed, sizeof(speed), "Speed: < %lu kHz >", bridge_speed_khz(st->engine, st->speed));
    const char* items[MenuCount] = {engine, speed, "SigmaStar: start at power-on"};
    for(uint8_t i = 0; i < MenuCount; i++) {
        uint8_t y = 14 + i * 13;
        if(i == index) {
            canvas_draw_box(canvas, 0, y, 128, 12);
            canvas_set_color(canvas, ColorWhite);
        }
        canvas_draw_str(canvas, 2, y + 9, items[i]);
        canvas_set_color(canvas, ColorBlack);
    }
    canvas_draw_str(canvas, 0, 62, "Back: status");
}

static void draw_sigmastar(Canvas* canvas, const BridgeState* st) {
    char line[48];

    if(st->ss_phase != SsPhaseDone) {
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str(canvas, 0, 9, "SigmaStar start");
        canvas_set_font(canvas, FontSecondary);
        snprintf(
            line,
            sizeof(line),
            "Bit-bang %lu kHz, %lu polls/s",
            bridge_speed_khz(BridgeEngineBitbang, st->speed),
            st->ss_polls_per_s);
        canvas_draw_str(canvas, 0, 19, line);
        if(st->ss_answering) {
            canvas_draw_str(canvas, 0, 29, "0x49: answering");
        } else {
            snprintf(
                line,
                sizeof(line),
                "0x49: silent %lu.%lu s",
                st->ss_silent_ms / 1000,
                st->ss_silent_ms % 1000 / 100);
            canvas_draw_str(canvas, 0, 29, line);
        }
        bool ready = !st->ss_answering && st->ss_silent_ms >= 300;
        canvas_draw_str(
            canvas, 0, 39, ready ? "Power the board ON now" : "Power the board OFF first");
        canvas_draw_str(canvas, 0, 49, "Board TX->15 RX->16 GND");
        canvas_draw_str(canvas, 0, 62, "Back: cancel");
        return;
    }

    const uint8_t* s = st->ss_status;
    uint8_t cmds_ok = 0;
    for(uint8_t i = 1; i <= 7; i++) {
        if(s[i] == BRIDGE_ST_OK) cmds_ok++;
    }

    canvas_set_font(canvas, FontPrimary);
    snprintf(
        line,
        sizeof(line),
        "SigmaStar: %s",
        st->isp_started ? "ISP started" : "start failed");
    canvas_draw_str(canvas, 0, 9, line);
    canvas_set_font(canvas, FontSecondary);

    snprintf(line, sizeof(line), "59: SERDB %s  cmds %u/7 ok", st_name(s[0]), cmds_ok);
    canvas_draw_str(canvas, 0, 19, line);
    snprintf(
        line,
        sizeof(line),
        "59: w %s %s rd %s:%02X",
        st_name(s[8]),
        st_name(s[9]),
        st_name(s[10]),
        st->ss_reg);
    canvas_draw_str(canvas, 0, 28, line);
    snprintf(line, sizeof(line), "59: 34 %s  45 %s", st_name(s[11]), st_name(s[12]));
    canvas_draw_str(canvas, 0, 37, line);
    snprintf(
        line,
        sizeof(line),
        "49: MSTAR %s  9F %s %s",
        st_name(s[13]),
        st_name(s[14]),
        st_name(s[15]));
    canvas_draw_str(canvas, 0, 46, line);
    if(s[16] == BRIDGE_ST_OK) {
        snprintf(
            line,
            sizeof(line),
            "ID: %02X %02X  (%lu ms)",
            st->ss_id[0],
            st->ss_id[1],
            st->ss_duration_ms);
    } else {
        snprintf(line, sizeof(line), "ID: read %s  (%lu ms)", st_name(s[16]), st->ss_duration_ms);
    }
    canvas_draw_str(canvas, 0, 55, line);
    canvas_draw_str(canvas, 0, 64, "OK: again  Back: menu");
}

static void draw_callback(Canvas* canvas, void* context) {
    App* app = context;
    BridgeState st;
    bridge_get_state(app->bridge, &st);

    canvas_clear(canvas);
    switch(app->screen) {
    case ScreenStatus:
        draw_status(canvas, &st);
        break;
    case ScreenMenu:
        draw_menu(canvas, &st, app->menu_index);
        break;
    case ScreenSigmaStar:
        draw_sigmastar(canvas, &st);
        break;
    }
}

static void input_callback(InputEvent* input, void* context) {
    App* app = context;
    AppEvent event = {.type = AppEventInput, .input = *input};
    furi_message_queue_put(app->queue, &event, FuriWaitForever);
}

static void exit_callback(void* context) {
    App* app = context;
    AppEvent event = {.type = AppEventExit};
    furi_message_queue_put(app->queue, &event, FuriWaitForever);
}

/** Returns false when the app should exit. */
static bool handle_input(App* app, const InputEvent* input) {
    if(input->type != InputTypeShort && input->type != InputTypeRepeat) return true;
    InputKey key = input->key;
    BridgeState st;
    bridge_get_state(app->bridge, &st);

    switch(app->screen) {
    case ScreenStatus:
        if(key == InputKeyBack) return false;
        if(key == InputKeyOk) app->screen = ScreenMenu;
        break;

    case ScreenMenu:
        if(key == InputKeyBack) {
            app->screen = ScreenStatus;
        } else if(key == InputKeyUp) {
            app->menu_index = (app->menu_index + MenuCount - 1) % MenuCount;
        } else if(key == InputKeyDown) {
            app->menu_index = (app->menu_index + 1) % MenuCount;
        } else if(app->menu_index == MenuEngine) {
            if(key == InputKeyLeft || key == InputKeyRight || key == InputKeyOk) {
                bridge_set_engine(
                    app->bridge,
                    st.engine == BridgeEngineBitbang ? BridgeEngineHw : BridgeEngineBitbang);
            }
        } else if(app->menu_index == MenuSpeed) {
            if(key == InputKeyLeft) {
                bridge_set_speed(
                    app->bridge, (st.speed + BRIDGE_SPEED_COUNT - 1) % BRIDGE_SPEED_COUNT);
            } else if(key == InputKeyRight || key == InputKeyOk) {
                bridge_set_speed(app->bridge, (st.speed + 1) % BRIDGE_SPEED_COUNT);
            }
        } else if(app->menu_index == MenuSigmaStar && key == InputKeyOk) {
            bridge_ss_arm(app->bridge);
            app->screen = ScreenSigmaStar;
        }
        break;

    case ScreenSigmaStar:
        if(key == InputKeyBack) {
            bridge_ss_cancel(app->bridge);
            app->screen = ScreenMenu;
        } else if(key == InputKeyOk && st.ss_phase == SsPhaseDone) {
            bridge_ss_arm(app->bridge);
        }
        break;
    }
    return true;
}

int32_t i2c_bridge_app(void* p) {
    UNUSED(p);
    App* app = malloc(sizeof(App));
    app->screen = ScreenStatus;
    app->menu_index = 0;
    app->queue = furi_message_queue_alloc(8, sizeof(AppEvent));
    app->bridge = bridge_start(exit_callback, app);

    app->view_port = view_port_alloc();
    view_port_draw_callback_set(app->view_port, draw_callback, app);
    view_port_input_callback_set(app->view_port, input_callback, app);
    app->gui = furi_record_open(RECORD_GUI);
    gui_add_view_port(app->gui, app->view_port, GuiLayerFullscreen);

    bool running = true;
    while(running) {
        AppEvent event;
        if(furi_message_queue_get(app->queue, &event, 200) == FuriStatusOk) {
            if(event.type == AppEventExit) {
                running = false;
            } else {
                running = handle_input(app, &event.input);
            }
        }
        view_port_update(app->view_port);
    }

    gui_remove_view_port(app->gui, app->view_port);
    furi_record_close(RECORD_GUI);
    view_port_free(app->view_port);

    bridge_stop(app->bridge);
    furi_message_queue_free(app->queue);
    free(app);
    return 0;
}
