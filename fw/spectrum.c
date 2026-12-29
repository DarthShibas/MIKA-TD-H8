// The spectrum: always one whole band. It is scanned once, by itself, from its lower to its upper end, and a signal on the way
// doesn't stop it. Then the picture stands still: UP and DOWN go from peak to peak and play what is there; held, they scan the
// band again. Each column shows the strongest of the steps behind it. The same bands, keys and way to measure as on every MIKA
// and KITSUNE radio: its way to work is that of MIKA for the RT-890 (Copyright 2023 Dual Tachyon and others, Apache License 2.0:
// LICENSE-APACHE, NOTICE), written anew for this chip and screen. The colours of the bars are td-h3-fw's.
#include "fw.h"

typedef struct {
    const __code char *name;                // 10 characters
    uint32_t start;                         // 10 Hz units
    uint16_t points, step;
    uint16_t raster;                        // what frequencies are multiples of; 0: the steps are the channels
    uint8_t narrow;
} band_t;
static const __code band_t bands[] = {      // the receiver starts at 137 MHz
    {"2M HAM    ", 14400000UL, 321, 1250, 500, 0},
    {"EMERGENCY1", 15080000UL, 417, 1250, 250, 1},    // police, fire, ambulance, local services
    {"EMERGENCY2", 15600000UL, 483, 1250, 250, 1},
    {"WEATHER   ", 16240000UL, 7, 2500, 0, 0},
    {"70CM HAM  ", 42000000UL, 2401, 2500, 250, 0},
    {"GMRS      ", 46255000UL, 30, 1250, 0, 1},       // its 30 channels: at() leaves the gap out
};
#define NBANDS 6
#define TOP 22                              // the bars, 1 px a dB
#define TALL 54
#define FOOT (TOP + TALL)
#define NONE 255
#define BLK 10                              // columns with one noise level and one piece of the red line

// In the screen buffer (fw.h)
#define level scr_buf                       // dBm + 160 of each column's strongest step
#define sub (scr_buf + W)                   // which of the column's steps that is
#define red (scr_buf + 2 * W)               // what a signal has to reach there, a value for BLK columns
#define txt ((__xdata char *)scr_buf + 2 * W + W / BLK)
#if 2 * W + W / BLK + 12 > SCR_BUF
#error "SCR_BUF is too small for the spectrum"
#endif

__xdata uint8_t scr_buf[SCR_BUF];
__xdata int8_t sc_cal;                      // METER CAL (main.c sets it)
static __xdata uint8_t known, bd, bars, sel, low, margin, now_u;
static __xdata uint8_t hold, wish, stat;    // UP/DOWN's repeats; the one pressed during the scan; what the status says
static __xdata uint16_t t_lvl;              // the red line's height is shown since then
static __xdata uint32_t freq, first;
static __xdata uint16_t points, step;
static __bit quit, again, done, held, go, take;
enum { S_SCAN, S_COUNT, S_LISTEN, S_HOLD };

static uint32_t at(uint16_t i) __reentrant
{
    uint32_t f = first + (uint32_t)i * step;
    return first == 46255000UL && i >= 15 ? f + 481250UL : f;    // GMRS: from 462.7250 on to 467.5500
}

static uint16_t from(uint8_t c) __reentrant { return (uint32_t)c * points / bars; }    // the first step behind column c

static uint8_t to_u(int16_t d) __reentrant { d += 160 + sc_cal; return d < 0 ? 0 : d > 254 ? 254 : d; }
static uint8_t measure(uint32_t f) __reentrant { return to_u(bk_dbm_at(f, SETTLED)); }

// The noise around a column block: the average of what is under the average there, three times over
static uint8_t noise(uint8_t b) __reentrant
{
    uint8_t c, e, n, k, avg = 255;
    uint16_t sum;
    b *= BLK;
    e = b + 3 * BLK > bars ? bars : b + 3 * BLK;
    b = b > 2 * BLK ? b - 2 * BLK : 0;
    for (k = 0; k < 3; k++) {
        for (sum = n = 0, c = b; c < e; c++) if (level[c] <= avg) { sum += level[c]; n++; }
        if (n) avg = (sum + n - 1) / n;
    }
    return avg;
}

static uint8_t is_peak(uint8_t c) __reentrant
{
    uint8_t u = level[c];
    return u >= red[c / BLK] && (!c || u >= level[c - 1]) && (c == bars - 1 || u > level[c + 1]);
}

static uint8_t tall(uint8_t u) __reentrant { u = u > low ? u - low : 0; return u > TALL ? TALL : u; }

static const __code uint8_t edge[6] = {12, 20, 28, 36, 45, TALL};      // the six colours' tops
static void column(uint8_t c) __reentrant
{
    uint8_t x = (uint16_t)c * W / bars, w = (uint16_t)(c + 1) * W / bars - x;
    uint8_t h = tall(c == sel && held ? now_u : level[c]), o = 0, b, e;
    if (h < TALL) lcd_fillp(x, TOP, w, TALL - h, P_BG);
    if (c == sel && h) lcd_fillp(x, FOOT - h, w, h, P_FG);
    else for (b = 0; o < h; b++) {
        e = edge[b] < h ? edge[b] : h;
        lcd_fill(x, FOOT - e, w, e - o, theme_c(H0 + b));
        o = e;
    }
    if (done) lcd_fillp(x, FOOT - 1 - (h = tall(red[c / BLK]), h < TALL ? h : TALL - 1), w, 1, P_RED);
    lcd_fillp(x, FOOT + 2, w, 2, c != sel ? P_BG : held ? P_OK : P_ACC);
}
static void columns(void) { for (uint8_t c = 0; c < bars; c++) column(c); }

static void red_line(void)
{
    uint8_t b, u;
    for (b = 0; b < W / BLK; b++) if (b * BLK < bars) {
        u = noise(b);
        red[b] = u > 250 - margin ? 250 : u + margin;
    }
}

static void status(const __code char *s, uint8_t v, uint8_t place) __reentrant   // 9 characters, a number in two of them (place 0xFF: none)
{
    cat(txt, s);
    if (place != 0xFF) {
        txt[place] = v > 9 ? '0' + v / 10 : ' ';
        txt[place + 1] = '0' + v % 10;
    }
    lcd_text(W - 54, 0, txt, 1, P_OK);
}
static void show(uint8_t s) __reentrant     // s: S_*
{
    uint8_t c, n = 0;
    stat = s;
    t_lvl = 0;
    if (s == S_LISTEN) status("   LISTEN", 0, 0xFF);
    else if (s == S_HOLD) status("     HOLD", 0, 0xFF);
    else if (s == S_COUNT) {
        for (c = 0; c < bars; c++) n += is_peak(c);
        if (n) status(n == 1 ? "     PEAK" : "    PEAKS", n, n == 1 ? 2 : 1);
        else status(" NO PEAKS", 0, 0xFF);
    }
}

static void readout(void)
{
    dec(txt, freq / 10, 7, 4);
    lcd_text(0, 84, txt, 2, held ? P_OK : P_FG);
    txt[0] = '-';
    cat(num(txt + 1, 160 - now_u), "dBm ");
    lcd_text(100, 88, txt, 1, P_DIM);
}

static void pick(uint8_t c) __reentrant     // peak c is played, or waited for
{
    uint8_t old = sel;
    sel = c;
    freq = at(from(c) + sub[c]);
    now_u = level[c];
    held = go = 1;
    if (old != NONE) column(old);
    column(c);
}

static void next_peak(uint8_t k) __reentrant    // K_UP or K_DOWN; the first time from the band's end
{
    uint8_t c = sel, n;
    wish = k;
    if (!done) return;                      // during the scan: at its end
    for (n = bars; n; n--) {
        if (k == K_UP) c = c >= bars - 1 ? 0 : c + 1;
        else c = !c || c > bars ? bars - 1 : c - 1;
        if (is_peak(c)) { pick(c); return; }
    }
}

static void keys(void)
{
    uint8_t k = key_event() & ~K_LONG;
    WDT_KICK();
    if (!key_held) hold = 0;
    if (t_lvl && (uint16_t)(now() - t_lvl) > 300) show(done && !held ? S_COUNT : stat);
    if (!k) return;
    if (k == K_UP || k == K_DOWN) {
        if (hold < 9) hold++;
        if (hold == 1) next_peak(k);
        else if (hold == 3) again = 1;      // held 0.7 s
    } else if (k == K_EXIT) quit = 1;
    else if (k == K_MENU) { if (done && sel != NONE) take = quit = 1; }
    else if (k == K_2) { bd = bd == NBANDS - 1 ? 0 : bd + 1; again = 1; }
    else if (k == K_5) { bd = bd ? bd - 1 : NBANDS - 1; again = 1; }
    else if (k == K_7) { if (held) { held = go = 0; column(sel); readout(); show(S_COUNT); } }     // silence
    else if (k == K_6 || k == K_9) {
        if (k == K_6) margin = margin > 37 ? 40 : margin + 3; else margin = margin < 3 ? 0 : margin - 3;
        if (done) { red_line(); columns(); }
        status("LEVEL  dB", margin, 5);
        t_lvl = now() | 1;
    }
}

static void begin(void)                     // the receiver onto the band, and the empty picture
{
    const __code band_t *b = bands + bd;
    uint8_t k, u;
    static const __code label_t l[] = {{0, BOT_Y - 12, 1, P_KEYS, "2/5 band  6/9 level"}, {0, BOT_Y, 1, P_KEYS, "\x7f\x80 peaks  MENU take"}};
    first = b->start; points = b->points; step = b->step;
    bars = points < W ? points : W;
    done = held = go = again = 0;
    wish = 0;
    sel = 0;
    freq = first;
    AMP_ON = 0;
    radio_rx_path(first >= 30000000UL);
    bk_tone(0);
    bk_squelch(0, first < 30000000UL, b->narrow);
    bk_mode(0, b->narrow);
    bk_freq(first);
    bk_af(0);
    bk_rx_on();
    lcd_clear();
    lcd_text(0, 0, b->name, 1, P_ACC);
    dec(txt, first / 10, 7, 4); lcd_text(0, 12, txt, 1, P_DIM);
    dec(txt, at(points - 1) / 10, 7, 4); lcd_text(W - 48, 12, txt, 1, P_DIM);
    draw_labels(l, 2);
    for (low = 255, k = 0; k < 6; k++) {    // the picture's foot, till the scan is done: under the quietest of six places
        u = measure(at(points / 6 * k));
        if (u < low) low = u;
    }
    low = low > 4 ? low - 4 : 0;
}

static void scan_band(void)                 // once. Only another band, a new scan or leaving ends it before
{
    uint8_t c, u, v, best;
    uint16_t i, a, e;
    stat = S_SCAN;
    for (c = 0; c < bars; c++) {
        best = sub[c] = 0;
        a = from(c);
        e = c == bars - 1 ? points : from(c + 1);
        for (i = a; i < e; i++) {
            u = measure(at(i));
            if (u > best) {
                if (u > low + 10) { delay_ms(3); v = to_u(bk_dbm()); if (v < u) u = v; }   // it has to stay: a crackle isn't a signal
                if (u > best) { best = u; sub[c] = i - a; }
            }
            keys();
            if (quit || again) return;
        }
        level[c] = now_u = best;
        sel = c;                            // the marker goes along
        freq = at(e - 1);
        if (c) column(c - 1);
        column(c);
        if (!(c & 7)) {
            readout();
            LEDS(c & 8, 0);                 // the lamp flashes while it scans
            if (!t_lvl) status("SCAN    %", (uint16_t)c * 100 / bars, 6);
        }
    }
    LEDS(0, 0);
    done = 1;
    sel = NONE;
    freq = at(points - 1);
    red_line();
    for (low = 255, c = 0; c < W / BLK; c++) if (c * BLK < bars) { u = red[c] - margin; if (u < low) low = u; }
    low = low > 4 ? low - 4 : 0;
    columns();
    readout();
    show(S_COUNT);
    if (wish) next_peak(wish);
}

// The steps can lie beside a signal: find its middle
static void center(void)
{
    uint16_t r = bands[bd].raster;
    uint8_t quiet = red[sel / BLK] - margin + 5, u, w = 0;
    int16_t sum = 0;
    int8_t i;
    if (!r) return;
    for (i = -4; i <= 4; i++) {
        u = measure(freq + (int32_t)i * (step / 5));
        if (u > quiet) { u = (u - quiet) >> 2; w += u; sum += (int16_t)i * u; }     // at most 9 * 50 / 4
    }
    if (w) freq += (int32_t)sum * (step / 5) / w;
    freq = (freq + r / 2) / r * r;
}

static uint8_t gate(uint8_t d) __reentrant { return red[sel / BLK] - (margin > 10 ? 10 : margin) / d; }

static void meter(uint8_t u) __reentrant { now_u = u; column(sel); readout(); }

static void listen(void)
{
    uint8_t quiet = 0, n = 0, u;
    show(S_LISTEN);
    bk_dbm_at(freq, SETTLED);
    readout();
    bk_af(1);
    AMP_ON = 1;
    LEDS(1, 0);
    while (quiet < 50) {                    // half a second of nothing ends it
        delay_ms(10);
        keys();
        if (quit || again || go || !held) break;
        u = to_u(bk_dbm());
        if (u < gate(2)) quiet++; else quiet = 0;
        if (!(++n & 15)) meter(u);
    }
    AMP_ON = 0;
    bk_af(0);
    LEDS(0, 0);
    if (quiet >= 50) show(S_HOLD);
}

static void stay(void)                      // the picture stands: the peak that was chosen, or nothing
{
    static __xdata uint8_t n;
    uint8_t u;
    if (go) { go = 0; show(S_HOLD); readout(); }
    if (held) {
        u = measure(freq);
        if (u >= gate(5) && measure(freq) >= gate(5)) { center(); listen(); }
        else if (!(++n & 15)) meter(u);
    } else delay_ms(10);
    if (!quit && !again) keys();
}

static void found(void)                     // the last eight peaks of the band go to LAST HEARD
{
    uint8_t c, n = 0;
    for (c = 0; c < bars; c++) n += is_peak(c);
    for (c = 0; c < bars; c++) if (is_peak(c) && n-- <= 8) heard_put(at(from(c) + sub[c]), 0);
}

uint32_t scope(uint32_t f, uint16_t st) __reentrant     // from f's band, or the one seen last; returns the frequency picked, or 0
{
    uint8_t i;
    (void)st;
    maps_ok = 0;                            // the screen buffer holds radio.c's bitmaps too (fw.h)
    quit = take = 0;
    hold = 9;                               // a key still down does nothing
    if (known != 0xA5) { known = 0xA5; bd = 0; margin = 10; }     // RAM at power-on is anything
    for (i = 0; i < NBANDS; i++) {
        first = bands[i].start; points = bands[i].points; step = bands[i].step;
        if (f >= first && f <= at(points - 1)) bd = i;      // GMRS comes after 70 cm, so it has its own channels
    }
    t_lvl = 0;
    do {
        begin();
        scan_band();
        while (!quit && !again) stay();
    } while (!quit);
    LEDS(0, 0);
    if (done) found();
    return take ? freq : 0;
}
