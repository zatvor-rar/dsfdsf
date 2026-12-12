
#include <furi.h>
#include <furi_hal.h>
#include <gui/gui.h>
#include <input/input.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* 1 = русский (Momentum/Unleashed), 0 = транслит для официальной прошивки */
#define USE_CYRILLIC 1
#if USE_CYRILLIC
#define T(ru, en) ru
#else
#define T(ru, en) en
#endif

#define N_PAR 9

typedef struct {
    int x, y, r, life;
} Ripple;
typedef struct {
    int x, y, life;
    char s[6];
} Floater;
typedef struct {
    InputEvent in;
    bool tick;
} Ev;

typedef struct {
    int p[N_PAR];
    int sel;
    float env, freq;
    bool held, sounding, speaker, running;
    int held_btn;
    int glow[4];
    Ripple rp[8];
    Floater fl[6];
    uint32_t t;
    float energy;
    int pn;
    int pt[3];
    float pf[3], pv[3];
} App;

static const int SC[7][7] = {
    {0, 2, 4, 5, 7, 9, 11}, {0, 2, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 9, 10}, {0, 2, 4, 6, 7, 9, 11},
    {0, 2, 4, 5, 7, 9, 10}, {0, 1, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 8, 11}};
static const char* SCN[7] = {
    T("Мажор", "Major"), T("Минор", "Minor"), T("Дорий", "Dorian"), T("Лидий", "Lydian"),
    T("Миксол", "Mixol"), T("Фриг", "Phryg"), T("Гарм.м", "HarmM")};
static const char* NN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char* ROM[7] = {"I", "II", "III", "IV", "V", "VI", "VII"};
static const char* PNAME[N_PAR] = {
    T("Набор", "Nabor"), T("Тоника", "Tonika"), T("Гамма", "Gamma"), T("Октава", "Oktava"),
    T("Громк", "Gromk"), T("Затух", "Zatuh"), T("Окраска", "Okraska"), T("Режим", "Rezhim"),
    T("Вибрато", "Vibrato")};
static const int PMIN[N_PAR] = {0, 0, 0, 2, 1, 0, 0, 0, 0};
static const int PMAX[N_PAR] = {6, 11, 6, 6, 10, 4, 3, 2, 3};
static const float DECAY[5] = {0.80f, 0.90f, 0.94f, 0.97f, 0.995f};
static const int OFF_FIX[4] = {0, 2, 4, -1};
static const int OFF_COL[4] = {6, 8, 7, 3};
/* порядок кнопок: 0 влево, 1 вверх, 2 вправо, 3 вниз */
static const int PX[4] = {46, 76, 104, 76};
static const int PY[4] = {24, 4, 24, 44};
static const int PW[4] = {26, 24, 24, 24};
static const int PH = 16;

static int semi(App* a, int deg) {
    return SC[a->p[2]][deg % 7] + 12 * (deg / 7);
}
static float note_freq(App* a, int deg) {
    int midi = 12 * (a->p[3] + 1) + a->p[1] + semi(a, deg);
    return 440.0f * powf(2.0f, (midi - 69) / 12.0f);
}
static int note_pc(App* a, int deg) {
    return (a->p[1] + semi(a, deg)) % 12;
}
static int btn_deg(App* a, int b) {
    int o = (b == 3) ? OFF_COL[a->p[6]] : OFF_FIX[b];
    return a->p[0] + o;
}

static void voice(App* a, float f, float v) {
    a->freq = f;
    a->env = v;
    a->sounding = true;
    if(a->speaker) furi_hal_speaker_start(f, (a->p[4] / 10.0f) * v);
}

static void press(App* a, int b) {
    int deg = btn_deg(a, b);
    voice(a, note_freq(a, deg), 1.0f);
    a->held = true;
    a->held_btn = b;
    a->glow[b] = 12;
    a->energy = 1.0f;
    a->pn = 0;
    if(a->p[7] == 1) {
        a->pn = 2;
        a->pt[0] = 3; a->pf[0] = note_freq(a, deg + 2); a->pv[0] = 1.0f;
        a->pt[1] = 6; a->pf[1] = note_freq(a, deg + 4); a->pv[1] = 1.0f;
    } else if(a->p[7] == 2) {
        a->pn = 2;
        a->pt[0] = 7; a->pf[0] = a->freq; a->pv[0] = 0.6f;
        a->pt[1] = 14; a->pf[1] = a->freq; a->pv[1] = 0.35f;
    }
    for(int i = 0; i < 8; i++) {
        if(a->rp[i].life <= 0) {
            a->rp[i].x = PX[b] + PW[b] / 2;
            a->rp[i].y = PY[b] + PH / 2;
            a->rp[i].r = 4;
            a->rp[i].life = 14;
            break;
        }
    }
    for(int i = 0; i < 6; i++) {
        if(a->fl[i].life <= 0) {
            a->fl[i].x = PX[b] + 4;
            a->fl[i].y = PY[b] + PH / 2;
            a->fl[i].life = 20;
            snprintf(a->fl[i].s, sizeof(a->fl[i].s), "%s", NN[note_pc(a, deg)]);
            break;
        }
    }
}

static void tick(App* a) {
    a->t++;
    for(int i = 0; i < a->pn; i++) {
        if(a->pt[i] > 0) {
            a->pt[i]--;
            if(a->pt[i] == 0) voice(a, a->pf[i], a->pv[i]);
        }
    }
    if(a->sounding) {
        float d = DECAY[a->p[5]];
        if(!a->held) d = d * 0.85f;
        a->env *= d;
        if(a->env < 0.03f) {
            a->sounding = false;
            if(a->speaker) furi_hal_speaker_stop();
        } else if(a->speaker) {
            float f = a->freq;
            if(a->p[8] > 0) f = f * (1.0f + a->p[8] * 0.004f * sinf(a->t * 0.6f));
            furi_hal_speaker_start(f, (a->p[4] / 10.0f) * a->env);
        }
    }
    for(int i = 0; i < 4; i++) {
        if(a->glow[i] > 0) a->glow[i]--;
    }
    for(int i = 0; i < 8; i++) {
        if(a->rp[i].life > 0) {
            a->rp[i].life--;
            a->rp[i].r += 2;
        }
    }
    for(int i = 0; i < 6; i++) {
        if(a->fl[i].life > 0) {
            a->fl[i].life--;
            if(a->fl[i].life % 2 == 0) a->fl[i].y--;
        }
    }
    a->energy *= 0.97f;
}

static void value_str(App* a, int i, char* b, size_t n) {
    int v = a->p[i];
    switch(i) {
    case 0: snprintf(b, n, "%s", ROM[v]); break;
    case 1: snprintf(b, n, "%s", NN[v]); break;
    case 2: snprintf(b, n, "%s", SCN[v]); break;
    case 3: snprintf(b, n, "%d", v); break;
    case 4: snprintf(b, n, "%d/10", v); break;
    case 5: {
        static const char* z[5] = {T("Кор", "Kor"), T("Сред", "Sred"), T("Длин", "Dlin"), T("Оч.дл", "Och.dl"), T("Вечн", "Vechn")};
        snprintf(b, n, "%s", z[v]);
        break; }
    case 6: {
        static const char* z[4] = {"7", "add9", T("окт", "okt"), "sus4"};
        snprintf(b, n, "%s", z[v]);
        break; }
    case 7: {
        static const char* z[3] = {T("Один", "Odin"), T("Арпедж", "Arpeg"), T("Эхо", "Eho")};
        snprintf(b, n, "%s", z[v]);
        break; }
    default: snprintf(b, n, "%d", v); break;
    }
}

static void render(Canvas* c, void* ctx) {
    App* a = ctx;
    char b[24];
    canvas_clear(c);
    canvas_set_color(c, ColorBlack);
    canvas_set_font(c, FontSecondary);

    if(a->t < 60) {
        for(int i = 0; i < 4; i++) {
            int r = (int)((a->t * 2 + i * 10) % 40);
            canvas_draw_circle(c, 64, 32, r);
        }
        canvas_set_font(c, FontPrimary);
        canvas_draw_str_aligned(c, 64, 32, AlignCenter, AlignCenter, "Chord Pad");
        return;
    }

    for(int x = 0; x < 128; x += 3) {
        int y = 1 + (int)(1.5f + 1.5f * sinf(x * 0.15f + a->t * 0.2f) * (0.3f + a->energy));
        canvas_draw_dot(c, x, y);
    }

    int rt = a->p[0];
    int d0 = a->p[0];
    int third = semi(a, d0 + 2) - semi(a, d0);
    int fifth = semi(a, d0 + 4) - semi(a, d0);
    const char* q = "";
    if(third == 3 && fifth == 6) q = "dim";
    else if(third == 3) q = "m";
    else if(third == 4 && fifth == 8) q = "aug";
    snprintf(b, sizeof b, "%s %s", NN[a->p[1]], SCN[a->p[2]]);
    canvas_draw_str(c, 0, 14, b);
    snprintf(b, sizeof b, "%s%s (%s)", NN[note_pc(a, d0)], q, ROM[rt]);
    canvas_draw_str(c, 0, 25, b);

    canvas_draw_rframe(c, 0, 44, 44, 19, 3);
    bool blink = (a->t / 8) % 2 == 0;
    canvas_draw_str(c, 4, 53, PNAME[a->sel]);
    value_str(a, a->sel, b, sizeof b);
    canvas_draw_str(c, 4, 62, b);
    if(blink) canvas_draw_str(c, 36, 53, ">");

    for(int i = 0; i < 4; i++) {
        int deg = btn_deg(a, i);
        const char* nm = NN[note_pc(a, deg)];
        int x = PX[i];
        int y = PY[i] - (a->glow[i] > 8 ? 1 : 0);
        if(a->glow[i] > 0) {
            canvas_draw_rbox(c, x, y, PW[i], PH, 3);
            canvas_set_color(c, ColorWhite);
            canvas_draw_str_aligned(c, x + PW[i] / 2, y + PH / 2, AlignCenter, AlignCenter, nm);
            canvas_set_color(c, ColorBlack);
        } else {
            canvas_draw_rframe(c, x, y, PW[i], PH, 3);
            canvas_draw_str_aligned(c, x + PW[i] / 2, y + PH / 2, AlignCenter, AlignCenter, nm);
        }
    }

    canvas_draw_frame(c, 76, 24, 24, PH);
    if(a->sounding || a->energy > 0.05f) {
        float amp = 6.0f * (a->sounding ? a->env : a->energy);
        float k = a->freq / 150.0f;
        for(int x = 0; x < 22; x++) {
            int y = 32 + (int)(amp * sinf(x * 0.3f * k + a->t * 0.7f));
            canvas_draw_dot(c, 77 + x, y);
        }
    } else {
        canvas_draw_line(c, 78, 32, 97, 32);
    }

    for(int i = 0; i < 8; i++) {
        if(a->rp[i].life > 0) canvas_draw_circle(c, a->rp[i].x, a->rp[i].y, a->rp[i].r);
    }
    for(int i = 0; i < 6; i++) {
        if(a->fl[i].life > 0) canvas_draw_str(c, a->fl[i].x, a->fl[i].y, a->fl[i].s);
    }
}

static void input_cb(InputEvent* e, void* ctx) {
    Ev ev = {.in = *e, .tick = false};
    furi_message_queue_put((FuriMessageQueue*)ctx, &ev, 0);
}
static void timer_cb(void* ctx) {
    Ev ev = {.tick = true};
    furi_message_queue_put((FuriMessageQueue*)ctx, &ev, 0);
}

static void change(App* a, int dir) {
    int v = a->p[a->sel] + dir;
    if(v > PMAX[a->sel]) v = PMIN[a->sel];
    if(v < PMIN[a->sel]) v = PMAX[a->sel];
    a->p[a->sel] = v;
}

static void key(App* a, InputEvent* e) {
    int b = -1;
    if(e->key == InputKeyLeft) b = 0;
    if(e->key == InputKeyUp) b = 1;
    if(e->key == InputKeyRight) b = 2;
    if(e->key == InputKeyDown) b = 3;
    if(b >= 0) {
        if(e->type == InputTypePress) press(a, b);
        if(e->type == InputTypeRelease && a->held_btn == b) a->held = false;
        return;
    }
    if(e->key == InputKeyOk) {
        if(e->type == InputTypeShort) a->sel = (a->sel + 1) % N_PAR;
        if(e->type == InputTypeLong) change(a, -1);
    }
    if(e->key == InputKeyBack) {
        if(e->type == InputTypeShort) change(a, 1);
        if(e->type == InputTypeLong) a->running = false;
    }
}

int32_t chord_pad_app(void* p) {
    UNUSED(p);
    App* a = malloc(sizeof(App));
    memset(a, 0, sizeof(App));
    static const int defs[N_PAR] = {0, 0, 0, 4, 6, 2, 0, 0, 1};
    for(int i = 0; i < N_PAR; i++) a->p[i] = defs[i];
    a->running = true;
    a->speaker = furi_hal_speaker_acquire(1000);

    FuriMessageQueue* q = furi_message_queue_alloc(32, sizeof(Ev));
    ViewPort* vp = view_port_alloc();
    view_port_draw_callback_set(vp, render, a);
    view_port_input_callback_set(vp, input_cb, q);
    Gui* gui = furi_record_open(RECORD_GUI);
    gui_add_view_port(gui, vp, GuiLayerFullscreen);
    FuriTimer* tm = furi_timer_alloc(timer_cb, FuriTimerTypePeriodic, q);
    furi_timer_start(tm, furi_ms_to_ticks(20));

    Ev ev;
    while(a->running) {
        if(furi_message_queue_get(q, &ev, FuriWaitForever) == FuriStatusOk) {
            if(ev.tick) {
                tick(a);
                if(a->t % 2 == 0) view_port_update(vp);
            } else {
                key(a, &ev.in);
            }
        }
    }
    furi_timer_stop(tm);
    furi_timer_free(tm);
    if(a->speaker) {
        furi_hal_speaker_stop();
        furi_hal_speaker_release();
    }
    gui_remove_view_port(gui, vp);
    furi_record_close(RECORD_GUI);
    view_port_free(vp);
    furi_message_queue_free(q);
    free(a);
    return 0;
}
