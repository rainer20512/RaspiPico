/*******************************************************************************
 * @file    test_usb.c
 * @brief   Test von pico_usb.c, display.c und i2csetup mit nachgebauten Picos
 *          an Pseudoterminals.
 *
 * Der nachgebaute Pico steht in sim_pico.h. Start: make test
*******************************************************************************/
#include "sim_pico.h"

#include "display.h"

#define ID_A "E66058388354B60C"         /* Adresse 0x77 */
#define ID_B "E6605838835A1A2B"
#define ID_C "E6605838835A1A2C"

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000LL;
}

static void add_dp(Pico *p, int id, int type, const char *name)
{
    pthread_mutex_lock(&p->mutex);
    PicoDp *d = &p->dps[p->count++];
    d->id = (uint16_t)id; d->type = (uint16_t)type;
    snprintf(d->name, sizeof d->name, "%s", name);
    pthread_mutex_unlock(&p->mutex);
}

static void set_fault(Pico *p, Fault fault, int cmd)
{
    pthread_mutex_lock(&p->mutex);
    p->fault = fault;
    p->fault_cmd = cmd;
    pthread_mutex_unlock(&p->mutex);
}

static int seen(Pico *p, int cmd)
{
    pthread_mutex_lock(&p->mutex);
    int n = p->seen[cmd];
    pthread_mutex_unlock(&p->mutex);
    return n;
}

/** 1, sobald Datenpunkt i den Wert hat, 0 nach ms Millisekunden. */
static int gets_value(Pico *p, int i, const char *want, int ms)
{
    for (long long end = now_ms() + ms; ; usleep(2000)) {
        pthread_mutex_lock(&p->mutex);
        int ok = strcmp(p->value[i], want) == 0;
        pthread_mutex_unlock(&p->mutex);
        if (ok || now_ms() >= end) return ok;
    }
}

static void on_text(void *user, const char *text) { strcat(user, text); }

/* ---- pico_usb.c ---------------------------------------------------------- */

static void touch(const char *name)
{
    char path[300];
    snprintf(path, sizeof path, "%s/by-id/%s", dir, name);
    close(open(path, O_CREAT | O_WRONLY, 0600));
}

static void test_link(void)
{
    static Pico a;
    static PicoUsb u, v;
    char id[4][PICO_ID_LEN], text[200] = "";
    int version = 0;
    PicoDp dps[8];

    /* nur Picos werden gefunden, sortiert */
    CHECK(pico_usb_scan(id, 4) == 0);
    pico_usb_found_text(text, sizeof text);
    CHECK(strcmp(text, "gefunden wurde keiner") == 0);
    CHECK(pico_usb_open(&u, ID_A) == PICO_USB_MISSING && u.bus.fd == -1);
    touch("usb-Raspberry_Pi_Pico_" ID_C "-if00");
    touch("usb-Raspberry_Pi_Pico_" ID_B "-if00");
    touch("usb-Raspberry_Pi_Pico_" ID_B "-if02");
    touch("usb-Raspberry_Pi_Debug_Probe__CMSIS-DAP__" ID_A "-if01");
    touch("usb-Raspberry_Pi_Pico_E66058388354B60-if00");
    touch("usb-Raspberry_Pi_Pico_E66058388354B60X-if00");
    touch("usb-1a86_USB_Serial-if00-port0");
    CHECK(pico_usb_scan(id, 4) == 2 && !strcmp(id[0], ID_B) && !strcmp(id[1], ID_C));
    CHECK(pico_usb_scan(id, 1) == 1);
    pico_usb_found_text(text, sizeof text);
    CHECK(strcmp(text, "gefunden: " ID_B ", " ID_C) == 0);
    CHECK(pico_usb_open(&u, ID_A) == PICO_USB_MISSING);
    CHECK(pico_usb_open(&u, ID_B) == PICO_USB_ERROR && u.bus.fd == -1);    /* kein Terminal */
    CHECK(system("rm -f \"$PICO_USB_DIR\"/*") == 0);

    init_pico(&a, ID_A);
    for (int i = 0; i < 6; i++) { char n[4]; snprintf(n, sizeof n, "D%d", i); add_dp(&a, 10 + i, PICO_T_INT32, n); }
    plug(&a);

    /* zwei Programme: nur eines spricht, solange es gesperrt ist */
    CHECK(pico_usb_open(&u, ID_A) == PICO_USB_OK);
    CHECK(pico_usb_open(&v, ID_A) == PICO_USB_OK);
    CHECK(pico_lock(&u.bus) == 0 && pico_lock(&v.bus) == -1);
    pico_close(&v.bus);
    CHECK(pico_usb_open(&v, ID_A) == (geteuid() == 0 ? PICO_USB_OK : PICO_USB_LOCKED));
    pico_unlock(&u.bus);
    if (v.bus.fd < 0) CHECK(pico_usb_open(&v, ID_A) == PICO_USB_OK);
    CHECK(pico_lock(&v.bus) == 0 && pico_lock(&u.bus) == -1);
    CHECK(pico_get_version(&v.bus, 0, &version) == PICO_OK);
    pico_close(&v.bus);
    CHECK(pico_lock(&u.bus) == 0);

    /* Protokoll: jede Abfrage genau einmal */
    int before = seen(&a, PICO_CMD_QRY_VERSION);
    version = 0;
    CHECK(pico_get_version(&u.bus, 0, &version) == PICO_OK && version == PICO_VERSION(1, 2, 0));
    CHECK(seen(&a, PICO_CMD_QRY_VERSION) == before + 1);
    CHECK(pico_get_dps(&u.bus, 0, dps, 8) == 6 && dps[5].id == 15 && !strcmp(dps[5].name, "D5"));
    CHECK(seen(&a, PICO_CMD_QRY_DPINFO) == 1 && seen(&a, PICO_CMD_GET_DP) == 2);
    CHECK(pico_set_int(&u.bus, 0, 12, -51) == PICO_OK);
    pthread_mutex_lock(&a.mutex);
    snprintf(a.text, sizeof a.text, "Meldung\n");
    a.busy = 3;
    pthread_mutex_unlock(&a.mutex);
    text[0] = '\0';
    CHECK(pico_wait_idle(&u.bus, 0, 1000, on_text, text) == PICO_OK && strcmp(text, "Meldung\n") == 0);
    CHECK(gets_value(&a, 2, "-51", 0) && seen(&a, PICO_CMD_QRY_STATUS) == 0);

    /* Muell vor der Antwort stoert nicht */
    set_fault(&a, NOISE, PICO_CMD_QRY_VERSION);
    CHECK(pico_get_version(&u.bus, 0, &version) == PICO_OK);

    /* falsche CRC: Fehler statt falscher Daten, danach hilft neu oeffnen */
    set_fault(&a, BAD_CRC, PICO_CMD_QRY_VERSION);
    CHECK(pico_get_version(&u.bus, 0, &version) == PICO_ERR_IO);
    long long t = now_ms();
    CHECK(pico_get_version(&u.bus, 0, &version) == PICO_ERR_IO && now_ms() - t < 50);
    pico_close(&u.bus);
    CHECK(u.bus.fd == -1 && pico_usb_open(&u, ID_A) == PICO_USB_OK && pico_lock(&u.bus) == 0);
    CHECK(pico_get_version(&u.bus, 0, &version) == PICO_OK);

    /* Schliessen wartet, bis der Pico fertig ist */
    CHECK(pico_set_int(&u.bus, 0, 12, 1) == PICO_OK);
    pthread_mutex_lock(&a.mutex);
    a.busy = 4;
    a.closed_busy = 0;
    pthread_mutex_unlock(&a.mutex);
    pico_close(&u.bus);
    usleep(50000);
    pthread_mutex_lock(&a.mutex);
    CHECK(a.busy == 0 && a.closed_busy == 0);
    pthread_mutex_unlock(&a.mutex);

    /* verschwindet beim Lesen: der Fehler kommt sofort */
    CHECK(pico_usb_open(&u, ID_A) == PICO_USB_OK && pico_lock(&u.bus) == 0);
    set_fault(&a, VANISH, PICO_CMD_QRY_DPINFO);
    t = now_ms();
    CHECK(pico_get_dps(&u.bus, 0, dps, 8) == PICO_ERR_IO && now_ms() - t < 500);
    unplug(&a, 0);
    pico_close(&u.bus);
    CHECK(pico_usb_open(&u, ID_A) == PICO_USB_MISSING);

    /* verschwindet vor dem Schreiben */
    plug(&a);
    CHECK(pico_usb_open(&u, ID_A) == PICO_USB_OK && pico_lock(&u.bus) == 0);
    CHECK(pico_get_version(&u.bus, 0, &version) == PICO_OK);
    unplug(&a, 1);
    t = now_ms();
    CHECK(pico_set_int(&u.bus, 0, 12, 7) == PICO_ERR_IO && now_ms() - t < 500);
    CHECK(pico_wait_idle(&u.bus, 0, 1000, NULL, NULL) == PICO_ERR_IO);
    pico_close(&u.bus);
}

/* ---- display.c ----------------------------------------------------------- */

static char raw_n[16] = "1";            /**< Wert von N, nur unter displays_lock() */

static int lookup(void *user, const char *name, const char **format, const char **raw)
{
    (void)user;
    *format = "";
    *raw = raw_n;
    return strcmp(name, "N") == 0;
}

static void set_n(Displays *d, int value)
{
    displays_lock(d);
    snprintf(raw_n, sizeof raw_n, "%d", value);
    displays_unlock(d);
    displays_notify(d);
}

static DisplayState state_of(Displays *d, int i)
{
    displays_lock(d);
    DisplayState s = d->items[i].state;
    displays_unlock(d);
    return s;
}

/** 1, sobald Display i den Zustand hat, 0 nach ms Millisekunden. */
static int reaches(Displays *d, int i, DisplayState want, int ms)
{
    for (long long end = now_ms() + ms; ; usleep(2000)) {
        if (state_of(d, i) == want) return 1;
        if (now_ms() >= end) return 0;
    }
}

static Pico i2c_pico;                   /**< Display am I2C-Bus */

static int i2c_write(void *ctx, int addr, const uint8_t *d, size_t len)
{
    (void)ctx;
    if (addr != 0x24) return -1;
    Pico *p = &i2c_pico;
    uint8_t out[PICO_FRAME_MAX_DATA];
    pthread_mutex_lock(&p->mutex);
    int status = d[1] == PICO_CMD_QRY_STATUS;
    int n = execute(p, status ? PICO_FRAME_CMD_READ : d[1], d + 2, len - 2, out);
    memset(p->out, 0, 2);
    if (n > 0) {
        p->out[0] = (uint8_t)(n - status);
        p->out[1] = status ? out[0] : PICO_FLAG_HASDATA;
        memcpy(p->out + 2, out + status, (size_t)(n - status));
    }
    p->head_read = 0;
    pthread_mutex_unlock(&p->mutex);
    return 0;
}

static int i2c_read(void *ctx, int addr, uint8_t *d, size_t len)
{
    (void)ctx; (void)addr;
    memcpy(d, i2c_pico.out + (i2c_pico.head_read ? 2 : 0), len);
    i2c_pico.head_read = 1;
    return 0;
}

static void test_displays(const char *i2csetup)
{
    static const PicoIo i2c_io = { .write = i2c_write, .read = i2c_read };
    static const DisplayCfg cfg[4] = {
        { "Bus", 0x24, "" }, { "A", 0x77, ID_A }, { "B", 0, ID_B }, { "C", 0, ID_C } };
    static Displays d;
    static Pico a, b;
    char cmd[900];

    init_pico(&i2c_pico, "I2C");
    init_pico(&a, ID_A);
    init_pico(&b, ID_B);
    add_dp(&i2c_pico, 1, PICO_T_INT32, "N");
    add_dp(&a, 1, PICO_T_INT32, "N");
    add_dp(&b, 1, PICO_T_INT32, "N");
    plug(&a);
    plug(&b);

    /* gemischt ueber I2C und USB, C fehlt */
    displays_init(&d, cfg, 4, lookup, NULL);
    d.bus.io = &i2c_io;
    CHECK(displays_start(&d) == 0 && d.workers == 4);
    CHECK(displays_wait_first(&d, 5000));
    CHECK(state_of(&d, 0) == DISP_READY && state_of(&d, 1) == DISP_READY && state_of(&d, 2) == DISP_READY);
    CHECK(state_of(&d, 3) == DISP_MISSING);
    CHECK(gets_value(&i2c_pico, 0, "1", 0) && gets_value(&a, 0, "1", 0) && gets_value(&b, 0, "1", 0));
    CHECK(displays_has(&d, "N") && !displays_has(&d, "X"));

    /* viele Aenderungen: der letzte Wert kommt immer an */
    for (int i = 0; i < 200; i++) { set_n(&d, i); usleep(1500); }
    CHECK(gets_value(&i2c_pico, 0, "199", 1000) && gets_value(&a, 0, "199", 1000) && gets_value(&b, 0, "199", 1000));

    /* B antwortet nicht mehr: die anderen bekommen ihre Werte ohne Verzug */
    set_fault(&b, SILENT, 0);
    set_n(&d, 1000);
    usleep(100000);                     /* der Thread von B wartet jetzt auf eine Antwort */
    for (int i = 1001; i < 1006; i++) {
        char want[16];
        snprintf(want, sizeof want, "%d", i);
        set_n(&d, i);
        CHECK(gets_value(&a, 0, want, 400) && gets_value(&i2c_pico, 0, want, 400));
    }
    CHECK(state_of(&d, 2) == DISP_READY);               /* B haengt noch im Versuch */
    CHECK(reaches(&d, 2, DISP_OFFLINE, 3000));

    /* B wird neu angesteckt und nach der Wartezeit wieder bedient */
    unplug(&b, 1);
    set_fault(&b, FINE, 0);
    memset(b.value, 0, sizeof b.value);
    plug(&b);
    CHECK(reaches(&d, 2, DISP_READY, 7000) && gets_value(&b, 0, "1005", 0));

    /* A verschwindet beim Senden eines Werts, dann fehlt er, dann ist er wieder da */
    set_fault(&a, VANISH, PICO_CMD_SET_DP);
    set_n(&d, 2000);
    CHECK(reaches(&d, 1, DISP_OFFLINE, 1000));
    unplug(&a, 0);
    CHECK(reaches(&d, 1, DISP_MISSING, 7000));
    CHECK(gets_value(&b, 0, "2000", 0) && gets_value(&i2c_pico, 0, "2000", 0));
    plug(&a);
    displays_reload_usb(&d, ID_A);      /* sofort statt nach der Wartezeit */
    CHECK(reaches(&d, 1, DISP_READY, 1000) && gets_value(&a, 0, "2000", 0));

    /* Layout neu geladen: nur dieses Display bekommt alle Werte neu */
    int na = seen(&a, PICO_CMD_SET_DP), nb = seen(&b, PICO_CMD_SET_DP);
    displays_reload_usb(&d, ID_A);
    displays_reload_usb(&d, "0000000000000000");
    usleep(300000);
    CHECK(seen(&a, PICO_CMD_SET_DP) == na + 1 && seen(&b, PICO_CMD_SET_DP) == nb);

    /* ueber USB geladen, steht aber mit seiner I2C-Adresse in der cfg */
    char id[PICO_ID_LEN] = "";
    for (int i = 0; i < 0x10000 && (!id[0] || pico_id_address(id) != 0x24); i++)
        snprintf(id, sizeof id, "E66058388300%04X", i & 0xFFFFu);
    int ni = seen(&i2c_pico, PICO_CMD_SET_DP);
    CHECK(pico_id_address(id) == 0x24);
    displays_reload_usb(&d, id);
    usleep(300000);
    CHECK(seen(&i2c_pico, PICO_CMD_SET_DP) == ni + 1 && seen(&a, PICO_CMD_SET_DP) == na + 1);

    /* i2csetup laedt ueber denselben Port, waehrend die Threads laufen */
    snprintf(cmd, sizeof cmd, "cd '%s' && printf '<screen  a=\"1\"/>%%0999d\\n' 7 > l.xml && "
             "printf '[I2C]\\nBus = 1\\nDeviceName=Links, DeviceAddr=0x77\\nDeviceName=Oben, DeviceSerial=" ID_A "\\n' > t.cfg", dir);
    CHECK(system(cmd) == 0);
    snprintf(cmd, sizeof cmd, "%s -c '%s/t.cfg' oben '%s/l.xml' > '%s/out' 2>&1", i2csetup, dir, dir, dir);
    CHECK(system(cmd) == 0);
    snprintf(cmd, sizeof cmd, "grep -q 'Pico " ID_A ": Firmware 1.2.0' '%s/out' && grep -q 'in 32 Paketen' '%s/out'", dir, dir);
    CHECK(system(cmd) == 0);
    pthread_mutex_lock(&a.mutex);
    CHECK(a.xml_len == 1015 && strncmp(a.xml, "<screen a=\"1\"/>000", 18) == 0 && a.xml[1013] == '7');
    CHECK(a.violations == 0 && b.violations == 0);
    pthread_mutex_unlock(&a.mutex);
    set_n(&d, 3000);
    CHECK(gets_value(&a, 0, "3000", 1000));

    /* andere Aufrufe */
    snprintf(cmd, sizeof cmd, "%s e66058388354b60c > '%s/out' 2>&1", i2csetup, dir);
    CHECK(system(cmd) == 0);
    snprintf(cmd, sizeof cmd, "%s " ID_C " > '%s/out' 2>&1", i2csetup, dir);
    CHECK(system(cmd) != 0);
    snprintf(cmd, sizeof cmd, "grep -q 'nicht am USB (gefunden: " ID_A ", " ID_B ")' '%s/out'", dir);
    CHECK(system(cmd) == 0);
    snprintf(cmd, sizeof cmd, "%s -c '%s/t.cfg' Nirgends > '%s/out' 2>&1", i2csetup, dir, dir);
    CHECK(system(cmd) != 0);
    snprintf(cmd, sizeof cmd, "%s 0x78 > '%s/out' 2>&1; grep -q 'Ungueltige I2C-Adresse' '%s/out'", i2csetup, dir, dir);
    CHECK(system(cmd) == 0);

    /* Ende: Threads weg, Ports zu */
    long long t = now_ms();
    displays_stop(&d);
    CHECK(now_ms() - t < 1000 && d.workers == 0 && d.items[1].usb.bus.fd == -1);
    unplug(&a, 1);
    unplug(&b, 1);
    CHECK(a.closed_busy == 0);
}

int main(int argc, char **argv)
{
    char cmd[500];
    if (argc != 3) { fprintf(stderr, "Aufruf: %s <arbeitsordner> <i2csetup>\n", argv[0]); return 2; }
    snprintf(dir, sizeof dir, "%s", argv[1]);
    snprintf(cmd, sizeof cmd, "rm -rf '%s/by-id' && mkdir -p '%s/by-id'", dir, dir);
    CHECK(system(cmd) == 0);
    snprintf(cmd, sizeof cmd, "%s/by-id", dir);
    setenv("PICO_USB_DIR", cmd, 1);

    /* Meldungen der Displays gehoeren hier zum Test */
    snprintf(cmd, sizeof cmd, "%s/stderr.txt", dir);
    if (!freopen(cmd, "w", stderr)) return 2;

    test_link();
    test_displays(argv[2]);
    printf(failed ? "USB: %d Fehler\n" : "USB: alle Tests bestanden\n", failed);
    return failed != 0;
}
