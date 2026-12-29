// FM broadcast, on the TD-H8's BK1080: 40 stations with names, a list and a frequency, the keys of the other MIKA and
// KITSUNE radios. The chip driver, the seek and the search for all stations are td-h3-fw's.
#include "fw.h"

#define FM_STEP 2                           // the US raster: odd tenths, 88.1-107.9. Tuning and typing still reach every tenth
#define SEEK_LO 881
#define SEEK_HI 1079
#define FM_LO 875
#define FM_HI 1080
#define NPRE 40

// The FM screen's working buffers, in the screen buffer: only fm_mode and what it calls use them, and none of them nest.
#define pre ((__xdata uint16_t *)scr_buf)         // stations 1-40, 100 kHz, 0 = empty: read from EEPROM each time FM opens
#define entry ((__xdata char *)scr_buf + 80)      // 22: a line of text
#define fm_b (scr_buf + 102)                      // 4: a station's BCD bytes
#define score (scr_buf + 106)                     // 100: auto_stations' score of each channel, 88.1-107.9

// The BK1080: SDA P2.2, SCL P2.3, address 0x80, then the register << 1 | read. Its supply switch is a pin of the
// AT1846S (REG_1F bits 11:10). Stock's own sequence, logged from it: power, 100 ms, registers 0-33, 250 ms, tune.
// Stock reads this chip, so signal and seek are its own: REG_0A's low byte, the RSSI in dB over 1 uV.
#include "rf.h"
#define SDA_OUT() (P2TRIS |= 4)
#define SDA_IN()  (P2TRIS &= ~4)

static const __code uint8_t table[68] = {
    0x00,0x08, 0x10,0x80, 0x02,0x01, 0x00,0x00, 0x40,0xC0, 0x0A,0x5F, 0x00,0x2E, 0x02,0xFF, 0x5B,0x11, 0x00,0x00,
    0x41,0x1E, 0x00,0x00, 0xCE,0x00, 0x00,0x00, 0x00,0x00, 0x10,0x00, 0x31,0x97, 0x80,0x00, 0x13,0xFF, 0x98,0x52,
    0x00,0x00, 0x00,0x00, 0x00,0x08, 0x00,0x00, 0x51,0xE1, 0x28,0xDC, 0x26,0x45, 0x00,0xE4, 0x1C,0xD8, 0x3A,0x50,
    0xEA,0xE0, 0x30,0x00, 0x02,0x00, 0x00,0x00,
};

static void tx(uint8_t b) __reentrant
{
    for (uint8_t i = 8; i; i--, b <<= 1) {
        FM_SDA = b >> 7; udelay();
        FM_SCL = 1; udelay();
        FM_SCL = 0;
    }
    SDA_IN(); udelay();                     // ACK clock; the answer is not needed
    FM_SCL = 1; udelay();
    FM_SCL = 0; SDA_OUT();
}

static void start(uint8_t reg) __reentrant  // reg: register << 1 | read
{
    FM_SDA = 1; FM_SCL = 1; udelay();
    FM_SDA = 0; udelay(); FM_SCL = 0;
    tx(0x80); tx(reg);
}

static void stop(void)
{
    FM_SDA = 0; udelay();
    FM_SCL = 1; udelay(); FM_SDA = 1;
}

static uint8_t rssi(void)
{
    uint8_t v = 0;
    start(0x0A << 1 | 1);
    for (uint8_t n = 2; n; n--) {           // high byte, then the RSSI
        SDA_IN();
        for (uint8_t i = 8; i; i--) {
            udelay(); FM_SCL = 1; udelay();
            v = v << 1 | FM_SDA;
            FM_SCL = 0;
        }
        FM_SDA = n == 1; SDA_OUT(); udelay();   // ACK the first, not the last
        FM_SCL = 1; udelay(); FM_SCL = 0;
    }
    stop();
    return v;
}

static __xdata uint16_t at;                 // the channel the chip is on

static void go(uint16_t f) __reentrant      // REG_02 enable, REG_03 the channel, without and with TUNE (bit 15)
{
    at = f;
    f -= 760;                               // REG_05 says 76-108 MHz in 100 kHz steps: under 321, so bit 8 counts too
    for (uint8_t i = 0; i < 2; i++) {
        start(0x02 << 1);
        tx(0x02); tx(0x01); tx(f >> 8 | (i ? 0x80 : 0)); tx(f);
        stop();
    }
}

static void tune(uint16_t f) __reentrant { go(f); delay_ms(50); AMP_ON = 1; }

static void fm_on(void)
{
    rf_write(0x1F, 0x5EAA);
    delay_ms(100);
    start(0);
    for (uint8_t i = 0; i < sizeof table; i++) tx(table[i]);
    stop();
    delay_ms(250);
}

void fm_off(void)
{
    start(0x02 << 1); tx(0x02); tx(0x41); stop();   // disabled, then its supply off
    rf_write(0x1F, 0x5AA9);
}
static int8_t floor_db;                     // the band's noise floor, dB over 1 uV

static int8_t dbm(uint16_t f) __reentrant   // the player's own meter: elsewhere than on the station with the speaker off
{
    if (f != at) { AMP_ON = 0; go(f); delay_ms(50); }
    f = rssi();
    return f > 127 ? 127 : f;
}

#define CHANS ((SEEK_HI - SEEK_LO) / FM_STEP + 1)

static void find_floor(void) __reentrant                // the quietest of a sample across the band
{
    floor_db = 127;                         // dB over 1 uV there: never under 0
    for (uint16_t f = SEEK_LO; f <= SEEK_HI; f += 22) { int8_t d = dbm(f); if (d < floor_db) floor_db = d; }
}

static uint16_t next_odd(uint16_t g, uint8_t up) __reentrant    // next channel on the raster, wrapping
{
    uint8_t s = 1 + (g & 1);                // to the next odd tenth
    if (up) g += s; else g -= s;
    if ((uint16_t)(g - SEEK_LO) > SEEK_HI - SEEK_LO) g = up ? SEEK_LO : SEEK_HI;   // off either end: wrap
    return g;
}

static int8_t away(uint16_t g, uint8_t up, uint8_t n) __reentrant   // the reading n channels up or down the raster
{
    while (n--) g = next_odd(g, up);
    return dbm(g);
}

// Next station: 10 dB over the band floor and 3 dB over the channels 0.4 MHz either side (a
// station stands out; the floor's humps don't; a strong one spreads over the channel beside it,
// so that one isn't the yardstick), and no weaker than the next channel up, so it lands on the
// peak. One lap of the band; returns f if nothing qualifies.
// ponytail: thresholds from one evening on the radio (103.5 at +11 dB, humps at +8), retune here
static uint16_t seek(uint16_t f, uint8_t up) __reentrant
{
    uint16_t g = f;
    for (uint8_t n = 0; n < CHANS; n++) {
        g = next_odd(g, up);
        int8_t d = dbm(g);
        if (d >= floor_db + 10 && d >= away(g, 1, 4 / FM_STEP) + 3 && d >= away(g, 0, 4 / FM_STEP) + 3
            && d >= away(g, 1, 1)) return g;   // over channels 0.4 MHz away, and the peak of its spread
        WDT_KICK();
    }
    return f;
}

// Stations 1-25 are the factory firmware's own (CHIRP tdh8 fmmode, 4 bytes little-endian BCD, MHz x 10, FF = empty, and a bit
// each in EE_FMUSED). 26-40 and the names, 8 letters each, are ours, in places that are 0 on a real radio.
#define EE_FM26 0x1A40                      // 15 * 4 bytes
#define EE_FMNAME 0x1CD0                    // 40 * 8 bytes, to 0x1E0F
static uint16_t place(uint8_t i) __reentrant { return i < 25 ? 0x0CD0 + (uint8_t)(i << 2) : EE_FM26 + (uint8_t)((uint8_t)(i - 25) << 2); }
static uint16_t name_at(uint8_t i) __reentrant { return EE_FMNAME + ((uint16_t)i << 3); }

static uint16_t station_get(uint8_t i) __reentrant
{
    __xdata uint8_t *b = fm_b;
    uint32_t v;                             // all 4 bytes: cut to 16 bits, junk could land in the band
    if (!ee_read(place(i), b, 4) || b[0] == 0xFF) return 0;
    v = bcd32(b);
    return v >= 760 && v <= FM_HI ? v : 0;
}

static void station_put(uint8_t i, uint16_t f) __reentrant   // f 0: empty (FF, as stock leaves it). Its name goes too
{
    __xdata uint8_t *b = fm_b;
    pre[i] = f;
    b[0] = b[1] = b[2] = b[3] = 0;
    ee_write(name_at(i), b, 1);
    if (f) bcd_put(b, f, 4); else b[0] = b[1] = b[2] = b[3] = 0xFF;
    ee_write(place(i), b, 4);
    if (i >= 25) return;
    uint16_t a = EE_FMUSED + (i >> 3);
    uint8_t m = 1 << (i & 7);
    ee_read(a, b, 1);
    b[0] = f ? b[0] | m : b[0] & ~m;
    ee_write(a, b, 1);
}

// ---- screen ----
//  y 0  FM RADIO            LIST 12     y 48 dial 76-108 MHz, needle, the stations
//  y 12 101.9 MHz (x3)                  y 76 the station's name (x2)
//  y 40 signal bar                      y 98 the keys, or a message on the last line
static __xdata uint16_t f;                  // the station playing, 100 kHz
static __xdata uint8_t cur;                 // its place in the list, NPRE: not saved
static __bit listing;                       // UP and DOWN go through the list
static __bit sure;                          // MENU was pressed once on a saved station: again removes it

static uint8_t dial_x(uint16_t f) __reentrant { f -= 760; return MIDX(4) + (uint8_t)((f + f + f) >> 3); }   // 76-108 over 120 px: * 3 / 8 by adds

static void draw_dial(uint16_t f) __reentrant
{
    uint8_t i;
    lcd_fillp(0, 48, W, 24, P_BG);
    lcd_fillp(MIDX(4), 60, 121, 1, P_DIM);                      // the band
    for (i = 0; i <= 16; i++) {                           // a tick every 2 MHz, taller every 10
        uint8_t t = i % 5 == 2 ? 2 : 0;
        lcd_fillp(MIDX(4) + i * 15 / 2, 57 - t, 1, 3 + t, P_DIM);
    }
    static const __code label_t l[] = {{MIDX(13), 64, 1, P_DIM, "80"}, {MIDX(50), 64, 1, P_DIM, "90"}, {MIDX(85), 64, 1, P_DIM, "100"}};
    draw_labels(l, 3);
    for (i = 0; i < NPRE; i++) if (pre[i]) lcd_fillp(dial_x(pre[i]), 62, 1, 2, P_OK);   // the stations
    lcd_fillp(dial_x(f), 49, 1, 13, P_ACC);               // the needle
}

static void draw_signal(uint16_t f) __reentrant         // dB over the band floor, 0-50 over 100 px
{
    int8_t over = dbm(f) - floor_db;
    uint8_t len = over <= 0 ? 0 : over >= 50 ? 100 : over * 2;
    lcd_fillp(14, 41, len, 3, P_OK);
    lcd_fillp(14 + len, 41, 100 - len, 3, P_BAR);
}

static void frame(void)                     // the parts that never change
{
    static const __code label_t l[] = {{11, 0, 1, P_ACC, "FM RADIO"}, {0, 40, 1, P_DIM, "S"}, {100, 26, 1, P_DIM, "MHz"},
        {0, BOT_Y - 24, 1, P_KEYS, "* next  hold MENU name"}, {0, BOT_Y - 12, 1, P_KEYS, "# list  0-9 frequency"}};
    lcd_clear();
    draw_labels(l, 5);
    lcd_icon(0, 0, icon_note, P_ACC);
}

static __xdata char *say(const __code char *m, uint8_t v) __reentrant   // entry = m then v ("SAVED AS 12"), copied: no initialized RAM
{
    dec(cat(entry, m), v, v < 10 ? 1 : 2, 0);
    return entry;
}

static void draw(const char *msg, uint8_t mc) __reentrant   // msg may be entry, so it goes first; mc: a P_* index
{
    uint8_t i;
    lcd_fillp(0, BOT_Y, W, 8, P_BG);
    lcd_text(0, BOT_Y, msg, 1, mc);
    dec(entry, f, 4, 1);
    lcd_text(4, 12, entry, 3, P_FG);
    draw_dial(f);
    if (cur < NPRE) say(listing ? "LIST " : "     ", cur + 1); else cat(entry, listing ? "LIST --" : "       ");
    if (cur < 9) { entry[6] = entry[5]; entry[5] = ' '; entry[7] = 0; }
    lcd_text(W - 42, 0, entry, 1, P_ACC);
    entry[0] = 0;
    if (cur < NPRE && (!ee_read(name_at(cur), (__xdata uint8_t *)entry, 8) || (uint8_t)entry[0] >= 0x80)) entry[0] = 0;
    for (i = 0; i < 8 && entry[i] >= ' ' && entry[i] < 0x7F; i++) ;
    while (i < 8) entry[i++] = ' ';
    entry[8] = 0;
    lcd_text(4, 76, entry, 2, P_HI);
}

static void hint(void) { draw(cur < NPRE ? "MENU remove  EXIT back" : "MENU save  EXIT back", P_KEYS); }

static void find_cur(void) { for (cur = 0; cur < NPRE && pre[cur] != f; cur++) ; }

// All stations (hold *, then MENU to confirm), as a car radio's autostore: three passes over 88.1-107.9, then the 40
// best-scoring stations into the list in frequency order; what was in it goes. A channel's score is its weakest reading of
// the three, in dB over the band floor: a real station holds up every pass, a noise spike or a flicker doesn't. Then a
// channel goes if it scores under 10 dB or the one beside it scores 3 dB more (its splash). Any key stops it before
// anything is written.
#define TAKEN 0xFF                          // score: picked (a reading is at most 128 dB over the floor)

static void auto_stations(void)
{
    uint8_t n, i, j, p, v, prev;
    __xdata uint8_t *q;
    draw("NEW LIST? MENU = YES", P_HI);
    while (!(i = key_event())) delay_ms(10);
    if (i != K_MENU) { hint(); return; }
    for (p = 1; p <= 3; p++)
        for (i = j = 0, q = score; i < CHANS; i++, q++) {
            int8_t d = dbm(SEEK_LO + FM_STEP * i);
            v = d > floor_db ? d - floor_db : 0;   // 1-255 over the floor: fits 8 bits
            if (p == 1 || v < *q) *q = v;
            if (*q >= 10 && j < 99) j++;
            draw_dial(SEEK_LO + FM_STEP * i);         // the needle, "PASS 2/3 FOUND 14"
            say("PASS 1/3 FOUND ", j)[5] = '0' + p;
            lcd_text(0, BOT_Y, entry, 1, P_HI);
            WDT_KICK();
            if (key_event()) { hint(); return; }
        }
    for (i = prev = 0, q = score; i < CHANS; i++, q++) {   // floor and splash, against the scores as read
        v = *q;
        uint8_t w = i < CHANS - 1 ? q[1] : 0;    // the next channel's score; none past the top
        if (v < 10 || prev > v && (uint8_t)(prev - v) >= 3 || w > v && (uint8_t)(w - v) >= 3) *q = 0;   // 3 dB under either: 8 bits, no wrap
        prev = v;
    }
    for (n = 0; n < NPRE; n++) {                // the best 40, marked TAKEN
        for (i = 0, j = 0xFF, v = 0, q = score; i < CHANS; i++, q++)
            if (*q != TAKEN && *q > v) { v = *q; j = i; }
        if (j == 0xFF) break;
        score[j] = TAKEN;
    }
    if (!n) { bk_chime(snd_no); draw("NO STATIONS FOUND", P_RED); return; }
    for (i = j = 0, q = score; i < CHANS; i++, q++) if (*q == TAKEN) station_put(j++, SEEK_LO + FM_STEP * i);
    while (j < NPRE) station_put(j++, 0);
    f = pre[0]; cur = 0; listing = 1;
    tune(f);
    bk_chime(snd_ok);
    draw(say("SAVED ", n), P_OK);
}

// Digits typed: "1019" or "885" is 101.9 or 88.5 MHz. Four of them, or three that don't start with 1, or MENU end it
static void type(uint8_t k) __reentrant
{
    uint8_t n = 0;
    uint16_t v;
    __xdata char *e;
    for (;;) {
        if ((uint8_t)(k - K_0) < 10) { e = entry + n++; e[0] = '0' + k - K_0; }
        else if (k == K_EXIT) { if (!--n) break; }
        entry[n] = 0;
        if (k == K_MENU || n == 4 || n == 3 && entry[0] != '1') {
            for (v = k = 0; k < n; k++) v = v * 10 + entry[k] - '0';
            if (v >= FM_LO && v <= FM_HI) { f = v; tune(f); find_cur(); listing = 0; } else chime_no();
            break;
        }
        lcd_fillp(0, BOT_Y, W, 8, P_BG);
        lcd_text(0, BOT_Y, entry, 1, P_HI);
        for (v = 0; !(k = lights(key_event())); ) { delay_ms(10); if (++v == 500) goto end; }     // forgotten: as it was
    }
end:
    hint();
}

static void step_list(uint8_t up) __reentrant   // the next saved station that way
{
    uint8_t n, i = cur;
    for (n = NPRE; n; n--) {
        if (up) i = i >= NPRE - 1 ? 0 : i + 1; else i = !i || i >= NPRE ? NPRE - 1 : i - 1;
        if (pre[i]) { cur = i; f = pre[i]; return; }
    }
}

uint8_t fm_mode(__xdata uint16_t *khz100, uint8_t wx)
{
    uint8_t k, n = 0, i;                    // n: UP/DOWN's repeats
    uint16_t t_sig = 0;
    (void)wx;                               // no 1050 Hz decoder on this radio
    f = *khz100;
    if (f < FM_LO || f > FM_HI) f = 1019;
    maps_ok = 0;                            // the screen buffer holds radio.c's bitmaps too (fw.h)
    radio_rx_path(0); bk_mode(0, 0); bk_rx_on(); bk_af(0);
    for (i = 0; i < NPRE; i++) pre[i] = station_get(i);
    find_cur();
    listing = cur < NPRE;
    sure = 0;
    fm_on();
    tune(f);
    find_floor();
    frame();
    hint();

    for (;;) {
        delay_ms(10);
        if (remote_req & REQ_REDRAW) {      // a watching computer asks for the whole screen
            remote_req &= ~REQ_REDRAW;
            frame();
            hint();
        }
        if ((uint16_t)(now() - t_sig) >= 100) {             // twice a second
            t_sig = now();
            if (at != f) tune(f);           // a look around the band is over
            draw_signal(f);
        }
        k = lights(key_event());            // LIGHT's timeout and the flashlight, as on the home screen
        if (!key_held) n = 0;
        if (key_held == K_PTT || k == K_EXIT || k == (K_0 | K_LONG)) break;   // PTT: leave, main transmits
        if (!k) continue;
        if (k != K_MENU) sure = 0;
        if ((uint8_t)(k - K_0) < 10) { type(k); continue; }
        if (k == K_UP || k == K_DOWN) {
            if (n < 9) n++;
            if (listing) step_list(k == K_UP);
            else if (n == 1) { if (k == K_UP) f = f >= FM_HI ? FM_LO : f + 1; else f = f <= FM_LO ? FM_HI : f - 1; }
            else if (n == 2) { draw("SEEKING...", P_HI); f = seek(f, k == K_UP); }     // held: the next station
            else continue;
        } else if (k == K_STAR) { listing = 0; draw("SEEKING...", P_HI); f = seek(f, 1); }
        else if (k == (K_STAR | K_LONG)) { auto_stations(); continue; }
        else if (k == K_HASH) {
            if (listing) listing = 0;
            else {
                for (i = 0; i < NPRE && !pre[i]; i++) ;
                if (i == NPRE) { draw("NO STATIONS SAVED", P_RED); chime_no(); continue; }
                listing = 1;
                if (cur == NPRE) step_list(1);
            }
        } else if (k == K_MENU) {
            if (cur < NPRE) {
                if (!sure) { sure = 1; draw("MENU AGAIN: REMOVE IT", P_RED); continue; }
                sure = 0;
                station_put(cur, 0);
                listing = 0; cur = NPRE;
                draw("REMOVED", P_OK);
            } else {
                for (i = 0; i < NPRE && pre[i]; i++) ;
                if (i == NPRE) { draw("LIST IS FULL", P_RED); chime_no(); continue; }
                station_put(i, f);
                cur = i;
                draw(say("SAVED AS ", i + 1), P_OK);
            }
            chime_ok();
            continue;
        } else if (k == (K_MENU | K_LONG)) {
            if (cur == NPRE) { draw("SAVE IT FIRST", P_RED); chime_no(); continue; }
            name_read(name_at(cur), ch.name);
            name_screen(name_at(cur));      // main.c's, as for a channel. main loads ch again afterwards
            frame();
        } else continue;
        if (f != at) { tune(f); if (!listing) find_cur(); }
        hint();
    }
    fm_off();                               // power the FM chip down
    radio_off();
    AMP_ON = 0;
    *khz100 = f;
    return 0;
}
