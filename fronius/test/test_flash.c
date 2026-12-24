/*******************************************************************************
 * @file    test_flash.c
 * @brief   Test von picoload mit nachgebauten Picos, die zwischen Firmware und
 *          BOOTSEL-Modus wechseln, und einem nachgebauten picotool.
 *
 * Kern des Tests: Nach jedem einzelnen Schritt wird abgebrochen. Danach darf der
 * Pico nie eine halbe Firmware starten, und derselbe Aufruf muss ihn reparieren.
 *
 * Start: make test. Aufruf: test_flash <arbeitsordner> <programm picoload>
*******************************************************************************/
#include "sim_pico.h"

#include "flash.h"
#include "pico_notify.h"

#include <sys/wait.h>

#define ID_A "E66058388354B60C"         /* Adresse 0x77 */
#define ID_S "E660583883540CB6"         /* auch 0x77    */
#define ID_B "E66058388354402B"         /* Adresse 0x20 */

#define FLASH_LEN   0x200000u           /**< 2 MB */

static const char *prog;                /**< picoload                         */
static Pico sim[3];                     /**< A, B und S                       */
static int  plugged[3];                 /**< 1 = Firmware laeuft              */
static int  used[3];                    /**< 1 = angesteckt                   */
static atomic_int manager_quit;         /**< 1 = Thread soll enden            */
static uint8_t old_flash[FLASH_LEN];    /**< Flash am Anfang                  */
static uint8_t want[FLASH_LEN];         /**< Flash nach Erfolg                */
static uint8_t now_flash[FLASH_LEN];    /**< gelesener Flash                  */
static CoreImage core_a, core_b;        /**< neue Cores                       */
static ImgArea   images;                /**< neue Bilder                      */

/**
 * Nachgebautes picotool. Der Flash liegt in $D/<ID>.flash. Gibt es $D/<ID>.boot,
 * ist der Pico im BOOTSEL-Modus. Ist sein erster Sektor leer, fehlt die ID in
 * der Liste, wie beim echten 2.1.1. Befehl Nummer $FAIL (ohne info) scheitert:
 * MODE=vorher ohne Wirkung, halb mitten im Schreiben, danach nach der Ausfuehrung,
 * kill beendet auch picoload sofort, usb ist halb mit gestoerter Verbindung.
 */
static const char fake[] =
    "#!/bin/sh\n"
    "D=\"$(dirname \"$0\")\"\n"
    "off() { echo $(( 0x$1 - 0x10000000 )); }\n"
    "if [ \"$1\" = info ] && [ $# != 5 ]; then\n"
    "  if [ \"$3\" = --ser ]; then [ $# = 4 ] && [ -e \"$D/$4.boot\" ] || exit 249; echo ' type:  RP2040'; exit 0; fi\n"
    "  [ \"$*\" = 'info -d' ] || exit 9\n"
    "  for f in \"$D\"/*.boot; do [ -e \"$f\" ] || continue; echo ' type:  RP2040'\n"
    "  [ \"$(head -c 4096 \"${f%.boot}.flash\" | tr -d '\\377' | wc -c)\" = 0 ] && continue; echo \" flash size:  ${KB:-2048}K\"\n"
    "  echo \" flash id:    0x$(basename \"$f\" .boot)\"; done; exit 0\n"
    "fi\n"
    "echo \"$@\" >> \"$D/log\"\n"
    "eval \"id=\\${$#}\"; eval \"s=\\${$(($#-1))}\"; [ \"$s\" = --ser ] || exit 9\n"
    "hit=; [ \"$(wc -l < \"$D/log\")\" = \"$FAIL\" ] && hit=$MODE\n"
    "end() { [ \"$hit\" = kill ] && { rm -f \"$tmp\"; kill -9 $PPID; }; [ \"$hit\" = usb ] && exit 247; [ -n \"$hit\" ] && exit 3; exit 0; }\n"
    "F=\"$D/$id.flash\"; tmp=\n"
    "if [ \"$1 $2 $3\" = 'info -d -F' ]; then\n"
    "  [ -e \"$F\" ] && [ ! -e \"$D/$id.boot\" ] || exit 9\n"
    "  [ \"$hit\" = vorher ] && exit 3; : > \"$D/$id.boot\"; end\n"
    "fi\n"
    "[ -e \"$D/$id.boot\" ] || exit 9\n"
    "[ \"$hit\" = vorher ] && exit 3\n"
    "case \"$1\" in\n"
    "erase) [ \"$2 $5\" = '-r --ser' ] || exit 9\n"
    "  tr '\\0' '\\377' < /dev/zero | head -c $(( $(off $4) - $(off $3) )) |\n"
    "  dd of=\"$F\" bs=4096 seek=$(( $(off $3) / 4096 )) conv=notrunc 2>/dev/null ;;\n"
    "load) [ \"$2 $3 $5 $6 $7 $9\" = '-u -v -t bin -o --ser' ] || exit 9\n"
    "  tmp=$4; n=$(wc -c < \"$4\"); [ $(( n % 4096 )) = 0 ] || exit 9; n=$(( n / 4096 ))\n"
    "  [ \"$hit\" = halb ] || [ \"$hit\" = usb ] && n=$(( n / 2 ))\n"
    "  dd if=\"$4\" of=\"$F\" bs=4096 count=$n seek=$(( $(off $8) / 4096 )) conv=notrunc 2>/dev/null ;;\n"
    "save) [ \"$2 $6 $7 $8\" = '-r -t bin --ser' ] || exit 9; tmp=$5\n"
    "  dd if=\"$F\" of=\"$5\" bs=4096 skip=$(( $(off $3) / 4096 )) count=$(( ($(off $4) - $(off $3)) / 4096 )) 2>/dev/null ;;\n"
    "reboot) [ $# = 3 ] || exit 9\n"
    "  [ \"$(head -c 4096 \"$F\" | tr -d '\\377' | wc -c)\" = 0 ] || rm \"$D/$id.boot\" ;;\n"
    "*) exit 9 ;;\n"
    "esac\n"
    "end\n";

/** Fuehrt eine Zeile in der Shell aus. */
static int sh(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int sh(const char *fmt, ...)
{
    char cmd[2000];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    int st = system(cmd);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/** 1, wenn der Pico im BOOTSEL-Modus ist. */
static int in_bootsel(int i)
{
    char path[300];
    snprintf(path, sizeof path, "%s/%s.boot", dir, sim[i].id);
    return access(path, F_OK) == 0;
}

/** Thread: Die Firmware eines Pico erscheint und verschwindet mit dem Modus. */
static void *manager_main(void *arg)
{
    (void)arg;
    while (!manager_quit) {
        for (int i = 0; i < 3; i++) {
            int run = used[i] && !in_bootsel(i);
            if (run && !plugged[i])      plug(&sim[i]);
            else if (!run && plugged[i]) unplug(&sim[i], 1);
            __atomic_store_n(&plugged[i], run, __ATOMIC_SEQ_CST);
        }
        usleep(3000);
    }
    return NULL;
}

/** Wartet, bis die nachgebauten Picos ihren Modus uebernommen haben. */
static void settle(void)
{
    for (int k = 0; k < 1000; k++) {
        int same = 1;
        for (int i = 0; i < 3; i++)
            same &= __atomic_load_n(&plugged[i], __ATOMIC_SEQ_CST) == (used[i] && !in_bootsel(i));
        if (same) return;
        usleep(2000);
    }
    CHECK(!"settle");
}

static void read_all(int i)
{
    char path[300];
    snprintf(path, sizeof path, "%s/%s.flash", dir, sim[i].id);
    FILE *f = fopen(path, "rb");
    CHECK(f && fread(now_flash, 1, FLASH_LEN, f) == FLASH_LEN);
    if (f) fclose(f);
}

static void write_all(int i, const uint8_t *data)
{
    char path[300];
    snprintf(path, sizeof path, "%s/%s.flash", dir, sim[i].id);
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(data, 1, FLASH_LEN, f) == FLASH_LEN);
    if (f) fclose(f);
}

/** Startet picoload mit Pico A und B in der cfg. */
static int run(const char *env, const char *args)
{
    settle();
    int rc = sh("rm -f '%s/log'; %s '%s' -c '%s/t.cfg' -p '%s/picotool' %s > '%s/out' 2>&1",
                dir, env, prog, dir, dir, args, dir);
    settle();
    return rc;
}

/** 1, wenn der Text in der Datei vorkommt. */
static int has(const char *text, const char *file) { return sh("grep -q -- '%s' '%s/%s' 2>/dev/null", text, dir, file) == 0; }

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }

/** Fuellt ein Programm mit gueltigem Anfang. */
static void make_core(uint8_t *data, int core, uint32_t len, unsigned seed)
{
    for (uint32_t i = 0; i < len; i++) data[i] = (uint8_t)(i * 31 + i / 256 * seed + seed);
    put32(data + (core ? 0 : 0x100), 0x20040000u);
    put32(data + (core ? 4 : 0x104), (core ? CORE1_BASE : CORE0_BASE) + 0x201);
    if (core) return;
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < 252; i++)
        for (int b = 7; b >= 0; b--) crc = crc << 1 ^ ((crc >> 31 ^ (data[i] >> b & 1)) ? 0x04C11DB7u : 0);
    put32(data + 252, crc);
}

/** Schreibt eine uf2-Datei; edit darf den Block aendern. */
static void make_uf2(const char *name, uint32_t base, const uint8_t *data, uint32_t len,
                     void (*edit)(uint8_t *block, uint32_t no))
{
    char path[300];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (!f) return;
    for (uint32_t no = 0; no < len / 256; no++) {
        uint8_t b[512] = { 0 };
        put32(b, 0x0A324655u); put32(b + 4, 0x9E5D5157u); put32(b + 8, 0x2000);
        put32(b + 12, base + no * 256); put32(b + 16, 256); put32(b + 20, no); put32(b + 24, len / 256);
        put32(b + 28, 0xE48BFF56u); put32(b + 508, 0x0AB16F30u);
        memcpy(b + 32, data + no * 256, 256);
        if (edit) edit(b, no);
        fwrite(b, 1, sizeof b, f);
    }
    fclose(f);
}

/** Bringt Pico A in den Anfangszustand, Firmware laeuft. */
static void restore(void)
{
    write_all(0, old_flash);
    CHECK(sh("rm -f '%s/%s.boot'; rm -rf '%s/keep'", dir, ID_A, dir) == 0);
    settle();
}

/* ---- uf2 ----------------------------------------------------------------- */

static void e_family(uint8_t *b, uint32_t no)  { if (no == 3) put32(b + 28, 0xE48BFF59u); }
static void e_noflag(uint8_t *b, uint32_t no)  { if (no == 3) put32(b + 8, 0); }
static void e_magic(uint8_t *b, uint32_t no)   { if (no == 3) b[1] ^= 1; }
static void e_end(uint8_t *b, uint32_t no)     { if (no == 3) b[510] ^= 1; }
static void e_double(uint8_t *b, uint32_t no)  { if (no == 3) put32(b + 12, CORE0_BASE + 512); }
static void e_number(uint8_t *b, uint32_t no)  { if (no == 3) put32(b + 20, 4); }
static void e_size(uint8_t *b, uint32_t no)    { if (no == 3) put32(b + 16, 255); }
static void e_boot2(uint8_t *b, uint32_t no)   { if (no == 0) b[40] ^= 1; }
static void e_vector(uint8_t *b, uint32_t no)  { if (no == 1) put32(b + 36, 0x10100201u); }
static void e_vector1(uint8_t *b, uint32_t no) { if (no == 0) put32(b + 36, 0x10000201u); }
static void e_image(uint8_t *b, uint32_t no)   { if (no == 3) put32(b + 12, PIMG_BASE); }

static void test_uf2(void)
{
    static const struct { const char *text; int core; void (*edit)(uint8_t *, uint32_t); } bad[] = {
        { "nicht fuer den RP2040", 0, e_family }, { "nicht fuer den RP2040", 0, e_noflag },
        { "keine uf2-Datei", 0, e_magic },        { "keine uf2-Datei", 0, e_end },
        { "doppelt", 0, e_double },               { "unvollstaendig", 0, e_number },
        { "unvollstaendig", 0, e_size },          { "Boot2", 0, e_boot2 },
        { "Boot2", 0, e_vector },                 { "Programmanfang", 1, e_vector1 },
        { "nicht im Bereich", 0, e_image },
    };
    char args[900];
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        make_uf2("bad.uf2", bad[i].core ? CORE1_BASE : CORE0_BASE, bad[i].core ? core_b.data : core_a.data, 0x5000, bad[i].edit);
        snprintf(args, sizeof args, "-%d '%s/bad.uf2' Links", bad[i].core, dir);
        CHECK(run("", args) == 1);
        if (!has(bad[i].text, "out")) { failed++; printf("FEHLER uf2 %d: Meldung fehlt\n", (int)i); }
        CHECK(has("nicht veraendert", "out") && !has(".", "log"));
    }
    /* vertauscht, zu gross, abgeschnitten, leer, fehlt; eine gute Datei daneben hilft nicht */
    snprintf(args, sizeof args, "-0 '%s/c1.uf2' -1 '%s/c0.uf2' Links", dir, dir);
    CHECK(run("", args) == 1 && has("bitte mit -1", "out") && has("bitte mit -0", "out") && !has(".", "log"));
    static uint8_t big[CORE1_SIZE + 0x1000];
    memcpy(big, core_a.data, 0x1000);
    make_uf2("big.uf2", CORE0_BASE, big, CORE0_SIZE + 256, NULL);
    snprintf(args, sizeof args, "-0 '%s/big.uf2' -1 '%s/c1.uf2' Links", dir, dir);
    CHECK(run("", args) == 1 && has("zu gross", "out") && !has(".", "log"));
    memcpy(big, core_b.data, 0x1000);
    make_uf2("big.uf2", CORE1_BASE, big, CORE1_SIZE + 256, NULL);
    snprintf(args, sizeof args, "-1 '%s/big.uf2' Links", dir);
    CHECK(run("", args) == 1 && has("zu gross", "out") && !has(".", "log"));
    CHECK(sh("cd '%s' && head -c 5120 c0.uf2 > kurz.uf2 && head -c 5000 c0.uf2 > krumm.uf2 && : > leer.uf2", dir) == 0);
    static const char *const names[] = { "kurz", "krumm", "leer", "fehlt" };
    for (int i = 0; i < 4; i++) {
        snprintf(args, sizeof args, "-0 '%s/%s.uf2' Links", dir, names[i]);
        CHECK(run("", args) == 1 && !has(".", "log"));
    }
    /* passt genau; nur pruefen geht ohne Display */
    make_core(big, 0, CORE0_SIZE, 9);
    make_uf2("big.uf2", CORE0_BASE, big, CORE0_SIZE, NULL);
    snprintf(args, sizeof args, "-0 '%s/big.uf2'", dir);
    CHECK(run("", args) == 0 && !has(".", "log"));
}

/* ---- Abbruch nach jedem Schritt ------------------------------------------ */

/** Prueft, dass der Flash nach einem Abbruch keine halbe Firmware starten laesst. */
static void check_safe(const char *what, int fail, const char *mode)
{
    read_all(0);
    int ok = 1;
    if (core0_start_ok(now_flash)) {
        int old = memcmp(now_flash, old_flash, CORE0_SIZE) == 0 &&
                  memcmp(now_flash + 0x100000, old_flash + 0x100000, CORE1_SIZE) == 0;
        int new = memcmp(now_flash, want, CORE0_SIZE) == 0 &&
                  memcmp(now_flash + 0x100000, want + 0x100000, CORE1_SIZE) == 0;
        ok = old || new;
    }
    /* Verzeichnis der Bilder: leer oder alles gueltig */
    PimgResult r = pimg_check_dir(now_flash + 0x40000);
    if (r == PIMG_OK) {
        const PimgHeader *h = (const PimgHeader *)(now_flash + 0x40000);
        for (uint32_t i = 0; i < h->count; i++)
            ok &= pimg_check_entry(now_flash + 0x40000, PIMG_BASE, PIMG_SIZE, i) == PIMG_OK;
    } else if (r != PIMG_ERR_EMPTY) {
        ok = 0;
    }
    if (!ok) { failed++; printf("FEHLER %s, Abbruch %d %s: halber Inhalt\n", what, fail, mode); }
}

/** Bricht einen Aufruf nach jedem Schritt ab und wiederholt ihn. */
static void abort_everywhere(const char *what, const char *args, int steps)
{
    static const char *const modes[] = { "vorher", "halb", "danach", "kill" };
    char env[60];
    restore();
    CHECK(run("", args) == 0);
    int n = sh("exit $(wc -l < '%s/log')", dir);
    if (n != steps) { failed++; printf("FEHLER %s: %d statt %d Schritte\n", what, n, steps); }
    read_all(0);
    CHECK(memcmp(now_flash, want, FLASH_LEN) == 0 && !in_bootsel(0));

    for (int fail = 1; fail <= steps; fail++)
        for (int m = 0; m < 4; m++) {
            restore();
            snprintf(env, sizeof env, "FAIL=%d MODE=%s", fail, modes[m]);
            CHECK((run(env, args) == 0) == (fail == 1 && (m == 1 || m == 2)));  /* umgeschaltet ist umgeschaltet */
            check_safe(what, fail, modes[m]);
            /* jedes zweite Mal wird der Pico dazwischen neu gestartet */
            if ((fail + m) % 2 && in_bootsel(0)) {
                CHECK(sh("'%s/picotool' reboot --ser %s", dir, ID_A) == 0);
                settle();
                CHECK(in_bootsel(0) == !core0_start_ok(now_flash));     /* ohne Taste */
            }
            int rc = run("", args);
            read_all(0);
            if (rc != 0 || memcmp(now_flash, want, FLASH_LEN) != 0 || in_bootsel(0)) {
                failed++;
                printf("FEHLER %s, Abbruch %d %s: zweiter Aufruf repariert nicht\n", what, fail, modes[m]);
            }
            CHECK(sh("[ -z \"$(ls '%s/keep' 2>/dev/null)\" ]", dir) == 0);
        }
}

/** Eine gestoerte USB-Verbindung in jedem Schritt des Schreibens wird ueberbrueckt. */
static void test_trouble(void)
{
    char args[900], env[60];
    snprintf(args, sizeof args, "-1 '%s/c1.uf2' Links", dir);
    for (int fail = 2; fail <= 5; fail++) {
        restore();
        snprintf(env, sizeof env, "FAIL=%d MODE=usb", fail);
        CHECK(run(env, args) == 0 && has("noch einmal", "out"));
        read_all(0);
        CHECK(memcmp(now_flash, want, FLASH_LEN) == 0);
    }
}

/** Setzt want aus dem Anfangszustand und den genannten neuen Teilen zusammen. */
static void set_want(int with0, int with1, int with_images)
{
    memcpy(want, old_flash, sizeof want);
    if (with0) memcpy(want, core_a.data, core_a.used);
    if (with1) memcpy(want + 0x100000, core_b.data, core_b.used);
    if (with_images) memcpy(want + 0x40000, images.data, images.used);
}

static void test_aborts(void)
{
    char args[900];
    set_want(1, 1, 0);
    snprintf(args, sizeof args, "-0 '%s/c0.uf2' -1 '%s/c1.uf2' Links", dir, dir);
    abort_everywhere("beide Cores", args, 6);           /* boot, erase, c1, c0, Anfang, reboot */
    CHECK(!has("Hinweis", "out"));

    set_want(1, 0, 0);
    snprintf(args, sizeof args, "-0 '%s/c0.uf2' Links", dir);
    abort_everywhere("nur Core0", args, 5);
    CHECK(has("Hinweis: Core1 bleibt", "out"));

    set_want(0, 1, 0);
    snprintf(args, sizeof args, "-1 '%s/c1.uf2' Links", dir);
    abort_everywhere("nur Core1", args, 6);             /* boot, save, erase, c1, Anfang, reboot */
    CHECK(has("Hinweis: Core0 bleibt", "out"));
    test_trouble();

    set_want(1, 1, 1);
    snprintf(args, sizeof args, "-i '%s/bilder' -0 '%s/c0.uf2' -1 '%s/c1.uf2' -x '%s/l.xml' " ID_A, dir, dir, dir, dir);
    abort_everywhere("alles zusammen", args, 9);
    pthread_mutex_lock(&sim[0].mutex);
    CHECK(strncmp(sim[0].xml, "<screen a=\"1\"/>", 15) == 0 && sim[0].violations == 0);
    sim[0].late = 4;                    /* Core1 braucht nach dem Neustart etwas */
    memset(sim[0].seen, 0, sizeof sim[0].seen);
    pthread_mutex_unlock(&sim[0].mutex);
    CHECK(run("", args) == 0 && !has("LVGL V?", "out"));
    pthread_mutex_lock(&sim[0].mutex);
    CHECK(sim[0].late == 0 && sim[0].seen[PICO_CMD_PARSER_RESET] == 6);
    sim[0].late = 1000;                 /* Core1 startet nicht: Layout nicht senden */
    memset(sim[0].seen, 0, sizeof sim[0].seen);
    pthread_mutex_unlock(&sim[0].mutex);
    CHECK(run("", args) == 1 && has("Core1 meldet sich nicht", "out"));
    pthread_mutex_lock(&sim[0].mutex);
    CHECK(sim[0].seen[PICO_CMD_RAW_DATA] == 0);
    sim[0].late = 0;
    pthread_mutex_unlock(&sim[0].mutex);}

/* ---- Auswahl des Pico und Sonderfaelle ----------------------------------- */

static void test_target(void)
{
    char args[600];
    PicoNotify msg;
    int fd = pico_notify_open();
    CHECK(fd >= 0);

    /* Name, ID, I2C-Adresse; mqdisplay erfaehrt es */
    static const char *const names[] = { "links", ID_A, "0x77", "119" };
    set_want(0, 0, 1);
    for (int i = 0; i < 4; i++) {
        restore();
        snprintf(args, sizeof args, "-i '%s/bilder' %s", dir, names[i]);
        CHECK(run("", args) == 0 && has("i2csetup " ID_A, "out"));
        read_all(0);
        CHECK(memcmp(now_flash, want, FLASH_LEN) == 0);
        CHECK(pico_notify_receive(fd, &msg) && strcmp(msg.id, ID_A) == 0);
    }
    close(fd);

    /* unbekannt, nicht angesteckt */
    snprintf(args, sizeof args, "-i '%s/bilder' Nirgends", dir);
    CHECK(run("", args) == 1 && !has(".", "log"));
    snprintf(args, sizeof args, "-i '%s/bilder' 0x21", dir);
    CHECK(run("", args) == 1 && has("nicht am USB", "out") && !has(".", "log"));
    snprintf(args, sizeof args, "-i '%s/bilder' " ID_S, dir);
    CHECK(run("", args) == 1 && has(ID_A, "out") && !has(".", "log"));

    /* zwei Picos mit derselben Adresse: Name mit DeviceSerial ist eindeutig, die Adresse nicht */
    used[2] = 1;
    snprintf(args, sizeof args, "-i '%s/bilder' 0x77", dir);
    CHECK(run("", args) == 1 && has("2 Picos", "out") && !has(".", "log"));
    snprintf(args, sizeof args, "-i '%s/bilder' Links", dir);
    CHECK(run("", args) == 0);

    /* beide in BOOTSEL, dazu B: nur der gewaehlte wird angefasst */
    CHECK(sh("cd '%s' && : > " ID_A ".boot && : > " ID_S ".boot && : > " ID_B ".boot", dir) == 0);
    snprintf(args, sizeof args, "-i '%s/bilder' 0x77", dir);
    CHECK(run("", args) == 1 && has("2 Picos", "out") && !has(".", "log"));
    restore();
    CHECK(sh(": > '%s/" ID_A ".boot'", dir) == 0);
    set_want(1, 1, 0);
    snprintf(args, sizeof args, "-0 '%s/c0.uf2' -1 '%s/c1.uf2' Links", dir, dir);
    CHECK(run("", args) == 0 && !has("info", "log") && !has(ID_S, "log") && !has(ID_B, "log"));
    read_all(0);
    CHECK(memcmp(now_flash, want, FLASH_LEN) == 0 && in_bootsel(1) && in_bootsel(2));
    CHECK(sh("rm '%s/" ID_S ".boot' '%s/" ID_B ".boot'", dir, dir) == 0);
    settle();
    used[2] = 0;
    settle();

    /* Core1 allein, aber Core0 fehlt: erst beide Cores helfen */
    restore();
    memcpy(want, old_flash, sizeof want);
    memset(want, 0xFF, PIMG_SECTOR);
    write_all(0, want);
    CHECK(sh(": > '%s/" ID_A ".boot'", dir) == 0);
    snprintf(args, sizeof args, "-1 '%s/c1.uf2' Links", dir);
    CHECK(run("", args) == 1 && has("beide Cores", "out") && !has("erase", "log"));
    snprintf(args, sizeof args, "-0 '%s/c0.uf2' -1 '%s/c1.uf2' 0x77", dir, dir);
    CHECK(run("", args) == 1 && has("nur ueber seine ID", "out") && !has(".", "log"));   /* nicht raten */
    snprintf(args, sizeof args, "-0 '%s/c0.uf2' -1 '%s/c1.uf2' " ID_S, dir, dir);
    CHECK(run("", args) == 1 && !has(".", "log"));
    snprintf(args, sizeof args, "-1 '%s/c1.uf2' Links", dir);

    /* Abbruch mit Core1 allein, dann anderes Core0 im Pico: die Kopie passt nicht mehr */
    restore();
    CHECK(run("FAIL=4 MODE=halb", args) == 1);
    CHECK(sh("[ -s '%s/keep/" ID_A ".core0' ]", dir) == 0);
    read_all(0);
    now_flash[0x2000] ^= 1;
    write_all(0, now_flash);
    CHECK(run("", args) == 1 && has("beide Cores", "out") && !has("erase", "log"));

    /* Stromausfall mitten im ersten Sektor: Boot2 steht schon, der Rest fehlt */
    set_want(0, 1, 0);
    restore();
    CHECK(run("FAIL=5 MODE=vorher", args) == 1);
    read_all(0);
    memcpy(now_flash, old_flash, 0x800);
    write_all(0, now_flash);
    CHECK(run("", args) == 0);
    read_all(0);
    CHECK(memcmp(now_flash, want, FLASH_LEN) == 0);

    /* zu kleiner Flash: zurueck zur Firmware, nichts geschrieben */
    restore();
    CHECK(run("KB=1024", args) == 1 && !has("erase", "log") && !in_bootsel(0));
    read_all(0);
    CHECK(memcmp(now_flash, old_flash, FLASH_LEN) == 0);

    /* fehlerhaftes Layout: nichts geschrieben */
    snprintf(args, sizeof args, "-i '%s/bilder' -x '%s/leer.uf2' Links", dir, dir);
    CHECK(run("", args) == 1 && has("ist leer", "out") && !has(".", "log"));
    snprintf(args, sizeof args, "-x '%s/l.xml' Links", dir);
    CHECK(run("", args) == 2);

    /* -s schaltet keinen um */
    CHECK(run("", "-s") == 0 && has("DeviceSerial=" ID_A, "out") && !has(".", "log"));

    /* belegte Verbindung: picoload wartet auf das andere Programm */
    static PicoUsb u;
    CHECK(pico_usb_open_locked(&u, ID_A, 1000) == PICO_USB_OK);
    CHECK(sh("rm -f '%s/log'; '%s' -c '%s/t.cfg' -p '%s/picotool' -i '%s/bilder' Links > '%s/out2' 2>&1 & sleep 1; [ ! -e '%s/log' ]",
             dir, prog, dir, dir, dir, dir, dir) == 0);
    pico_close(&u.bus);
    for (int i = 0; i < 300 && !has("Layout laden", "out2"); i++) usleep(20000);
    CHECK(has("Layout laden", "out2"));
    settle();
}

int main(int argc, char **argv)
{
    char path[300];
    if (argc != 3) { fprintf(stderr, "Aufruf: %s <arbeitsordner> <picoload>\n", argv[0]); return 2; }
    snprintf(dir, sizeof dir, "%s", argv[1]);
    prog = argv[2];
    CHECK(sh("rm -rf '%s' && mkdir -p '%s/by-id' '%s/bilder'", dir, dir, dir) == 0);
    snprintf(path, sizeof path, "%s/by-id", dir);
    setenv("PICO_USB_DIR", path, 1);
    snprintf(path, sizeof path, "%s/keep", dir);
    setenv("PICOLOAD_DIR", path, 1);

    snprintf(path, sizeof path, "%s/picotool", dir);
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (!f) return 2;
    fputs(fake, f);
    fclose(f);
    CHECK(chmod(path, 0755) == 0);
    CHECK(sh("cd '%s' && printf '[I2C]\\nBus = 1\\nDeviceName=Links, DeviceSerial=" ID_A "\\nDeviceName=Rechts, DeviceAddr=0x20\\n' > t.cfg && "
             "printf '<screen  a=\"1\"/>%%0999d\\n' 7 > l.xml && "
             "{ printf '\\031\\022\\0\\0\\010\\0\\010\\0\\020\\0\\0\\0'; head -c 128 /dev/zero; } > bilder/Neu.bin && "
             "{ printf '\\031\\022\\0\\0\\144\\0\\144\\0\\310\\0\\0\\0'; head -c 20000 /dev/zero; } > bilder/Haus.bin", dir) == 0);
    snprintf(path, sizeof path, "%s/bilder", dir);
    CHECK(imgarea_build(path, &images) == 2);

    /* alter Inhalt: gueltige Firmware, fremde Bytes im Rest, keine Bilder */
    for (uint32_t i = 0; i < FLASH_LEN; i++) old_flash[i] = (uint8_t)(i * 17 + i / 4096);
    make_core(old_flash, 0, 0x19000, 1);
    make_core(old_flash + 0x100000, 1, 0x90000, 2);
    memset(old_flash + 0x40000, 0xFF, PIMG_SIZE);
    memset(core_a.data, 0xFF, sizeof core_a.data);
    memset(core_b.data, 0xFF, sizeof core_b.data);
    make_core(core_a.data, 0, 0x19700, 5);              /* hoert mitten im Sektor auf */
    make_core(core_b.data, 1, 0x82300, 6);
    core_a.used = 0x1A000;
    core_b.used = 0x83000;
    make_uf2("c0.uf2", CORE0_BASE, core_a.data, 0x19700, NULL);
    make_uf2("c1.uf2", CORE1_BASE, core_b.data, 0x82300, NULL);

    init_pico(&sim[0], ID_A);
    init_pico(&sim[1], ID_B);
    init_pico(&sim[2], ID_S);
    for (int i = 0; i < 3; i++) write_all(i, old_flash);
    used[0] = used[1] = 1;
    pthread_t manager;
    CHECK(pthread_create(&manager, NULL, manager_main, NULL) == 0);

    test_uf2();
    test_aborts();
    test_target();

    /* die anderen beiden Picos sind unveraendert */
    for (int i = 1; i < 3; i++) {
        read_all(i);
        CHECK(memcmp(now_flash, old_flash, FLASH_LEN) == 0);
    }
    used[0] = used[1] = used[2] = 0;
    settle();
    manager_quit = 1;
    pthread_join(manager, NULL);
    printf(failed ? "picoload mit Neustart: %d Fehler\n" : "picoload mit Neustart: alle Tests bestanden\n", failed);
    return failed != 0;
}
