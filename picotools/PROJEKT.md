# Projekt fronius: Smart-Meter-Werte per MQTT

Stand: 24.12.2026 (Picos auch über USB, der Dienst auf 192.168.1.66 spricht ObenLinks seit 22:21 Uhr so an)

## Ziel

Die Werte des Fronius Smart Meter IP 5kA-3 regelmäßig lesen, in einen MQTT-Broker
schreiben und von dort anzeigen bzw. weiterverwenden (z. B. später von einem Pico).

## Hardware und Netz

| Gerät | Adresse | Bemerkung |
|---|---|---|
| Wechselrichter (Fronius) | 192.168.1.30 | Solar API v1, ohne Anmeldung |
| Smart Meter IP 5kA-3 | 192.168.1.31 | eigene REST-API braucht JWT, wird **nicht** genutzt |
| Raspberry Pi „rpi-nodered“ (Debian 13) | 192.168.1.10 | Benutzer `rainer`, **frpoll** in `~/fronius`, Broker mosquitto, Node-RED |
| Raspberry Pi 4 (Raspbian) | 192.168.1.66 | Benutzer `rainer`, **mqdisplay** in `~/fronius`, I2C und USB zu den Picos |
| Windows-PC „Pizzakarton“ | – | alle Quellen in `E:\GIT-Repos\RaspiPico\fronius` |

## Datenquelle: Fronius Solar API v1

```
http://192.168.1.30/solar_api/v1/GetMeterRealtimeData.cgi?Scope=System
```

- JSON, Werte unter `Body.Data."0"`; verschachtelte Felder werden mit Punkt
  zusammengesetzt (z. B. `Details.Model`).
- 45 Werte, u. a. `PowerReal_P_Sum` (Netzleistung W), `Voltage_AC_Phase_1..3`,
  `Current_AC_Phase_1..3`, `EnergyReal_WAC_Sum_Consumed/Produced` (Wh),
  `Frequency_Phase_Average`, `Details.Manufacturer/Model/Serial`, `Enable`, `Visible`.

## Architektur

```
Wechselrichter --HTTP--> frpoll (1.10) --MQTT--> mosquitto (1.10) --MQTT--> mqdisplay (1.66)
                                                            \--> weitere Abonnenten (z. B. MQTT Explorer)
mqdisplay --USB oder I2C--> Pico-Display(s), Layout per XML-Datei mit i2csetup geladen
```

### MQTT-Topics

| Topic | Inhalt |
|---|---|
| `fronius/meter/<FroniusName>` | Rohwert als Text, z. B. `fronius/meter/PowerReal_P_Sum` → `296.145843505859` |
| `fronius/meter/status` | `online` / `offline` (Last Will von frpoll) |

- QoS 0, retained (`Retain = 1`): der Broker hält die letzten Werte vor.
- Zahlen mit `%.15g` formatiert, Texte unverändert.
- Präfix in beiden cfg-Dateien unter `[MQTT] TopicPrefix` einstellbar.

### Broker (mosquitto auf 192.168.1.10)

`/etc/mosquitto/conf.d/lan.conf`:
```
listener 1883
allow_anonymous true
```
Ohne Passwort im Heimnetz erreichbar; Port 1883 nicht nach außen freigeben.
Mitlesen: `mosquitto_sub -h 192.168.1.10 -t 'fronius/meter/#' -v`

## Programme (C, Raspbian, `make`)

Abhängigkeit: `libmosquitto-dev`. Jedes Programm hat ein eigenes Makefile. Auf dem PC heißen sie
`Makefile.frpoll` und `Makefile.mqdisplay` (baut auch i2csetup und picoload), auf dem jeweiligen Pi liegt das passende
als `Makefile`.
Bauen auf dem Pi: `make`, `make doc` (Doxygen nach `doc/`).

`src/common/` wird von beiden Programmen benutzt und liegt auf beiden Pis: Änderungen auf dem PC
machen und auf beide Pis kopieren (auf 1.10 nur `idfile`, `ini`, `meter`, `mqtt`).

### frpoll – Wechselrichter abfragen, alles nach MQTT

```
frpoll [-c datei] [-d sekunden] [-w datei] [-1] [-v] [-h]
```
- `-c` cfg-Datei (Standard `frpoll.cfg`), `-d` Abfrageintervall (Vorrang vor `Interval`),
  `-1` nur ein Zyklus, `-v` jeden Zyklus protokollieren.
- `-w datei`: schreibt/aktualisiert den Abschnitt `[Identifiers]` in `datei` und beendet sich
  (siehe unten). Andere Abschnitte der Datei bleiben unverändert.
- Single-threaded, Reconnect zum Broker mit Wartezeit 1…30 s.

`frpoll.cfg`:
```
[Settings]
Host = 192.168.1.30      ; Wechselrichter
Interval = 10            ; Abfrageintervall in s (auf dem Pi derzeit 5)

[MQTT]
Host = localhost
Port = 1883
TopicPrefix = fronius/meter
ClientId = frpoll
Retain = 1
Keepalive = 60
```

Dienst: `/etc/systemd/system/frpoll.service` (Vorlage `frpoll.service`), läuft als `rainer`,
`Restart=on-failure`, startet beim Booten. Log: `journalctl -u frpoll -f`.
Nach einem Neubau: `sudo systemctl restart frpoll`.

`frpoll -w` läuft auf 192.168.1.10, `mqdisplay.cfg` liegt aber auf 192.168.1.66: die Datei zum
Aktualisieren nach 1.10 kopieren, `./frpoll -w mqdisplay.cfg` ausführen und zurückkopieren.

### mqdisplay – Werte aus MQTT anzeigen

```
mqdisplay [-c datei] [-v0|-v1|-v2] [-n ID,ID,...] [-m Name,Name,...] [-1] [-h]
```
- `-c` cfg-Datei (Standard `mqdisplay.cfg`).
- `-v0` (Standard) keine Werte auf stdout, `-v1` nur Werte, deren DisplayName ein Datenpunkt auf einem
  Display ist (letzte vom Pico gelesene Liste), `-v2` alle Werte. Meldungen auf stderr erscheinen immer.
  `-n`/`-m`/`WantedIDs`/`WantedDisplayNames` schränken `-v1` und `-v2` weiter ein, allein bewirken sie nichts.
- Kommt 15 Minuten lang kein neuer Wert per MQTT, meldet mqdisplay das auf stderr und im Kernel-Log
  (`/dev/kmsg`, lesen mit `sudo dmesg`), danach alle weiteren 15 Minuten, bis wieder einer kommt
  (`watch.c`, `WATCH_STALL_S`). Die Meldung nennt den Zustand von Broker und frpoll. frpoll sendet in jedem
  Zyklus alle Werte, auch unveränderte, ein ruhiger Zeitraum löst also nichts aus. Vorgehaltene
  (retained) Werte und `status` zählen nicht als Aktualisierung.
- Ins Kernel-Log schreiben darf nur root. Ohne das Recht steht beim Start ein Hinweis auf stderr und die
  Meldung erscheint nur dort. Der Dienst läuft trotzdem als `rainer`: systemd öffnet `/dev/kmsg` und übergibt
  es (`OpenFile=` in `mqdisplay.service`, `klog_from_systemd()` in `watch.c`).
- Rückgabewert: 0 normales Ende, 1 Fehler, 2 falscher Aufruf oder fehlerhafte cfg-Datei.
- `-n` IDs, `-m` DisplayNames; Vereinigung mit `WantedIDs`/`WantedDisplayNames` aus der cfg.
- Ausgabe beim Start, danach **ereignisgesteuert**: neuer Block, sobald sich ein ausgewählter
  Wert ändert (ohne Auswahl: irgendein Wert); ausgegeben wird nach 300 ms Ruhe, also höchstens
  ein Block pro frpoll-Zyklus. `-1`: nur die Startausgabe.
- Läuft nur einmal je Raspi, auch mit `-1`: ein zweiter Start meldet die PID des laufenden Prozesses und
  endet mit 1. Die Sperre (`instance.c`, abstrakter Unix-Socket) gibt der Kernel beim Prozessende frei,
  auch nach `kill -9`. Sie gilt für alle Benutzer. Fassungen vor 22.12.2026, 15:12 Uhr kennen sie nicht.
- Meldet auf stderr FroniusNamen aus MQTT, die in `[Identifiers]` fehlen.
- Spalten: ID, MQTT-Topic (FroniusName ohne `TopicPrefix`), DisplayName, Sendewert (Rohwert). Der
  Sendewert ist das, was an den Pico geht: bei Zahlen-Datenpunkten die ganze Zahl (`scalefactor=2` macht aus
  0,591 die 59), bei Farben `0x%06x`, bei Text der formatierte Text, sonst `(wird nicht gesendet)`. Hat ein DisplayName Datenpunkte mit
  verschiedenen Datentypen, stehen die Werte mit ` / ` dazwischen. Ohne Datenpunkt erscheint der Wert
  laut FormatStr und Umrechnung. Weicht der angezeigte Wert vom Rohwert aus MQTT ab, steht der Rohwert in
  Klammern dahinter.
- Kopfzeile zeigt Broker und frpoll-Status bzw. „nicht verbunden, letzte Werte“.

`mqdisplay.cfg`:
```
[Settings]
WantedIDs =              ; leer = alle
WantedDisplayNames =

[MQTT]
Host = 192.168.1.10      ; Broker, dort läuft auch frpoll
Port = 1883
TopicPrefix = fronius/meter
ClientId = mqdisplay
Keepalive = 60

[I2C]
Bus = 1                  ; /dev/i2c-1

DeviceID=1, DeviceName=ObenLinks,  DeviceAddr=0x77    ; eine Zeile je Pico
DeviceID=2, DeviceName=ObenRechts, DeviceAddr=0x20    ; am USB: DeviceSerial=<ID> statt DeviceAddr

[Identifiers]            ; erzeugt mit: frpoll -w mqdisplay.cfg
...
```

### mqdisplay als Dienst

Vorlage `mqdisplay.service`, Installation steht im Kopf der Datei (braucht sudo mit Passwort). Auf
192.168.1.66 seit 23.12.2026 eingerichtet, beide Displays werden versorgt.
- Läuft als `rainer`, mit `-v0`. Log mit allen Meldungen: `journalctl -u mqdisplay -f`.
- Startet beim Booten und 10 s nach jedem Ende neu, außer nach `systemctl stop` und bei Rückgabewert 2.
  Einen Absturz erkennt man im Log an `code=killed, status=11/SEGV` oder ähnlich.
- Nach einem Build oder einer Änderung der cfg: `sudo systemctl restart mqdisplay`.
- Werte von Hand ansehen: `sudo systemctl stop mqdisplay`, `./mqdisplay -v1`, danach `sudo systemctl start mqdisplay`.
- Anlass: In der Nacht zum 23.12.2026 endete das von Hand gestartete mqdisplay. Die SSH-Sitzung des PCs lief um
  06:45 Uhr in einen Timeout und wurde samt root-Shell geschlossen. Hinweise auf einen Absturz gab es nicht.
- Nie zwei mqdisplay mit derselben `ClientId` am Broker betreiben, sie werfen sich gegenseitig hinaus.

### mqdisplay – Werte an Pico-Displays (I2C und USB)

- Jeder Pico hat eine Zeile in `[I2C]` (Format vom Nutzer festgelegt, 22.12.2026). Wichtig ist nur `DeviceAddr`
  (dezimal oder `0x`, 0x03 bis 0x77, jede nur einmal) oder bei einem Pico am USB `DeviceSerial`, siehe
  nächster Abschnitt. `DeviceName` steht in den Meldungen, `DeviceID` ist rein
  informativ, beide dürfen fehlen. Eine fehlerhafte Zeile beendet den Start. Die Anzahl ist nur durch die
  möglichen Adressen begrenzt. Die früheren Abschnitte `[Display ...]` gibt es nicht mehr, sie werden ignoriert.
- Ohne Gerätezeile bleibt I2C unbenutzt. Die Anzeige auf stdout ist davon unabhängig.
- mqdisplay holt von jedem Pico die Datenpunktliste und schickt ihm genau die Werte, die er darin nennt.
  Welche das sind, bestimmt also das XML: 0x77 zeigt mit `labeltest.xml` I1 bis I3, 0x20 mit
  `labeltestV.xml` V1 bis V3. Ein Datenpunkt bekommt den Wert des Eintrags in
  `[Identifiers]`, dessen DisplayName genauso heißt (Groß-/Kleinschreibung zählt).
- **Regel (Entscheidung vom 22.12.2026): Gesendet wird genau das, was in der cfg steht.** mqdisplay rechnet
  nichts abhängig vom Datentyp um. Die Regel steht auch als Kommentar oben in `mqdisplay.cfg` auf 1.66.
  - Zahl (`property="curval"`) und Farbe: Nur `scalefactor` und Formel bestimmen den Wert, ohne beides geht der
    ganzzahlige Teil hinaus. Beispiel: `scalefactor=2` macht aus 0,576 die 58, im XML setzt `scaler="-2"` das
    Komma wieder ein.
  - Text (`property="caption"`): Nur hier wirkt der FormatStr, höchstens 15 Zeichen gehen hinaus.
  - Passt es nicht zusammen, meldet mqdisplay Name und Grund einmal auf stderr und sendet den Wert nicht, das
    Display behält den alten: FormatStr bei Zahl oder Farbe, Rohwert keine Zahl, Wert außerhalb des
    Datentyps (Farbe: 0 bis 0xFFFFFF).
- Alle Datenpunkte werden einmal gesendet, wenn ein Display bereit wird: beim Start, nach einem Reset des
  Pico, sobald das Layout wieder da ist, und nach einem Ausfall. Danach gehen nur geänderte Werte hinaus.
  `[I2C] Refresh` gibt es seit 22.12.2026 nicht mehr, ein vorhandener Eintrag wird ignoriert.
- Damit ein Reset auch ohne neue Werte auffällt, liest mqdisplay spätestens alle 5 s die Liste der
  Datenpunkte. Lädt i2csetup ein Layout, meldet es das an mqdisplay (`pico_notify.c`, abstrakter
  Unix-Socket), und alle Werte gehen sofort neu hinaus, auch bei unverändertem Layout.
- Es wird nie ein Layout geladen. Fehlt es (0 Datenpunkte, z. B. nach einem Reset), wird das
  gemeldet und alle 5 s nachgesehen. Ist ein Pico nicht erreichbar, laufen die anderen weiter.
- Voraussetzung ist Pico-Firmware ab Version 1.2 mit dem Kommando 0x23 „Datenpunkt setzen“
  (Format in `src/i2c/pico_i2c.h`), geflasht am 21.12.2026, Anzeige von I1 bis I3 am echten Pico vom Nutzer
  bestätigt. Bei älterer Firmware meldet
  mqdisplay das und sendet nichts.
- **Busfehler:** Das Protokoll hat keine Prüfsumme. Bei 100 kHz kam am 22.12.2026 an beiden Picos rund jedes
  hundertste erste Datenbyte einer Antwort verfälscht an (Bit 7 gesetzt, oder ein Bit verschoben und danach nur
  0xff). Der zuvor gelesene Kopf war nie betroffen, und beim Schreiben fiel kein Fehler auf. Das passt zum bekannten
  Fehler des Raspi beim Clock-Stretching, weniger zu zufälligen Störungen durch das Kabel.
  - `pico_i2c.c` wartet deshalb 1 ms zwischen Kopf und Daten, versucht jede Übertragung bis zu viermal und nimmt
    Version und Anzahl der Datenpunkte erst an, wenn zwei Antworten hintereinander gleich sind.
  - Messung über je 45 s und Pico: vorher 22 von 6631 Abfragen gescheitert, danach 0 von 3916.
  - Meldungstexte des Pico können weiterhin verstümmelt sein (1 bis 3 von 1000), das ist nur Anzeige. Ein beim
    Schreiben verfälschter Wert fiele nicht auf und stünde bis zur nächsten Änderung.
- Ein nicht erreichbarer Pico kostet je Versuch rund 0,2 s, ein dauerhaft beschäftigter 2 s. Danach macht mqdisplay
  bei ihm 5 bis 60 s Pause, die anderen laufen weiter. Hält ein Pico die Busleitungen fest, stehen alle am I2C-Bus.
- Test ohne Pico: `make test` (prüft auch die Umrechnung und i2csetup).

### Picos am USB

- Seit 24.12.2026, Schritt 3 des Umbaus auf USB. Nötig ist Core0 ab Changes 037, das XML bleibt gleich.
- In der cfg steht `DeviceSerial=<ID>` statt `DeviceAddr`: genau 16 Hexziffern, Groß-/Kleinschreibung egal, jede nur
  einmal. Beides in einer Zeile ist ein Fehler. Die Zeilen gibt `picoload -s` fertig aus.
- Der Port wird über den Namen `/dev/serial/by-id/usb-Raspberry_Pi_Pico_<ID>-if00` gefunden, die USB-Buchse ist also
  egal. Fehlt der Pico, nennt die Meldung die gefundenen IDs, und mqdisplay versucht es nach 5 bis 60 s wieder.
- Steht derselbe Pico auch mit `DeviceAddr` in der cfg (die Adresse ergibt sich aus der ID), gilt USB. Die
  überzählige Zeile wird gemeldet und ignoriert. Zwei Picos am USB dürfen dieselbe I2C-Adresse haben.
- **Threads:** Jedes Display am USB hat eine eigene Verbindung und einen eigenen Thread, alle am I2C-Bus teilen sich
  einen weiteren. Ein hängendes Display hält die am USB nie auf. Der Hauptthread liest MQTT und rechnet um, die
  anderen senden. Gemeinsames schützt `displays_lock()`, während einer Übertragung ist es nicht gesperrt.
- `pico_usb.c` ist nur ein anderer Übertragungsweg (`PicoIo`) unter dem Protokoll in `pico_i2c.c`. Jedes Paket hat
  eine CRC (`src/common/pico_frame.h`), deshalb entfallen die doppelten Abfragen und die Pausen von I2C. Nach jedem
  Fehler wird die Verbindung geschlossen und neu geöffnet.
- Sobald ein Programm über USB mit dem Pico gesprochen hat, antwortet er nicht mehr auf I2C, bis alle Programme den
  Port geschlossen haben. mqdisplay hält ihn dauernd offen.
- Mehrere Programme dürfen den Port offen haben, sprechen darf nur, wer die Sperre hat (`flock`, dazu `TIOCEXCL`
  gegen fremde Programme). mqdisplay hält sie nur beim Senden, i2csetup während des ganzen Ladens.
- Den Port nie mit 1200 Baud öffnen. Der Pico beachtet es nicht, andere Firmware wechselt dabei in den BOOTSEL-Modus.
- Test ohne Pico: `make test`. `test_usb.c` baut Picos an Pseudoterminals nach, die Umgebungsvariable
  `PICO_USB_DIR` nennt dafür einen anderen Ordner als `/dev/serial/by-id`.
- Ein mqdisplay vor diesem Stand lehnt eine cfg mit `DeviceSerial` mit Rückgabewert 2 ab. Wer zum alten Programm
  zurückgeht, braucht also auch die alte cfg.

### i2csetup – Layout auf ein Pico-Display laden

```
i2csetup [-b bus] [-c cfg] <display> [xml-datei]
   ./i2csetup 0x77 ~/i2c/labeltest.xml                 I2C-Adresse
   ./i2csetup E6611C08CB918622 ~/i2c/labeltest.xml     ID eines Pico am USB
   ./i2csetup ObenLinks ~/i2c/labeltest.xml            DeviceName aus der cfg, USB oder I2C
```
- Der Name wird in `mqdisplay.cfg` im aktuellen Ordner gesucht, sonst `-c`. Von dort kommt auch der I2C-Bus. Genau 16
  Hexziffern sind immer eine ID, eine Zahl immer eine Adresse.
- Antwortet eine I2C-Adresse nicht und hängt ein Pico mit dieser Adresse am USB, nennt i2csetup den Aufruf mit der ID.
- Nachfolger des i2crunner (22.12.2026). Schickt nur den Inhalt der XML-Datei an den Pico, auch
  `<datapointlist>` geht unverändert mit. Datenpunkte fragt es nicht ab, das macht mqdisplay.
- Adresse dezimal oder mit `0x`, `-b` Nummer des I2C-Busses (Standard 1). Ohne Datei zeigt es nur die
  Version der Firmware. Nötig ist 1.2 oder eine neuere 1.x.
- mqdisplay darf dabei weiterlaufen. Beide sperren den Bus (`flock` auf `/dev/i2c-1`) oder den USB-Port, i2csetup hält die
  Sperre während des ganzen Ladens und wartet höchstens 15 s auf sie. mqdisplay meldet währenddessen
  eventuell „I2C-Bus ist belegt, warte“.
- Meldungen des Pico (z. B. `XML invalid value`) stehen auf stderr. Sie ändern den Rückgabewert nicht: 0 heißt,
  dass alles übertragen wurde, 1 Übertragungsfehler oder falscher Aufruf.
- Steht in der Startmeldung `LVGL V?`, hatte Core1 sich nach dem Reset noch nicht gemeldet. Am 22.12.2026
  kamen dabei Fehler wie `invalid value: textfont`. Dann einfach noch einmal laden.
- Der alte i2crunner ist seit 22.12.2026 vom Raspi gelöscht. Sein Quellcode liegt noch im Repo unter
  `DualCore/test/xml/target_ref/raspi_src`. In `~/i2c` liegen die XML-Dateien.

### picoload – Bilder und Firmware in den Flash eines Pico-Displays laden

```
picoload -i <ordner> -x <datei.xml> <display>    Bilder, danach das Layout
picoload -0 <core0.uf2> -1 <core1.uf2> -x <datei.xml> <display>    Firmware, danach das Layout
picoload -s                           Picos am USB suchen, Zeilen für mqdisplay.cfg ausgeben
picoload -i <ordner>                  nur prüfen, geht auch mit -0 und -1
```
- `-i`, `-0`, `-1` und `-x` lassen sich beliebig kombinieren, `-x` nur zusammen mit einem der anderen. Zuerst werden
  alle Dateien geprüft. Ist eine fehlerhaft, bleibt der Pico unberührt.
- **Ohne Taste** (seit 24.12.2026, Schritt 4): Läuft auf dem Pico Core0 ab Changes 037, schaltet picoload ihn selbst in
  den BOOTSEL-Modus. Es spricht nur den Pico mit genau dieser ID an. Ist er schon im BOOTSEL-Modus, geht es direkt los.
- Zum Schluss startet der Pico neu. mqdisplay darf weiterlaufen: Es meldet kurz, dass das Display fehlt, picoload sagt
  ihm Bescheid (`pico_notify.h`), und es verbindet sich sofort neu. Ohne `-x` bleibt das Display leer, bis ein Layout
  geladen ist (`i2csetup`).
- **Firmware:** Geprüft werden Familie RP2040, Adressen (Core0 0x10000000 bis 0x1003FFFF, Core1 0x10100000 bis
  0x101FFFFF), Vollständigkeit, Boot2 und Startwerte. Vertauschte Dateien werden abgelehnt. Die Bilder bleiben erhalten.
  Ob zwei Cores zusammenpassen, ist an den Dateien nicht zu erkennen. Bei nur einem Core kommt deshalb ein Hinweis.
- **Abbruch beim Laden der Firmware:** Der erste Sektor mit Boot2 wird zuerst gelöscht und zuletzt geschrieben (`flash.h`).
  Bis dahin startet der Pico von selbst im BOOTSEL-Modus, auch nach einem Reset. Derselbe Aufruf noch einmal repariert ihn.
  In diesem Zustand zeigt picotool 2.1.1 die ID nicht an, picoload fragt dann gezielt nach ihr. Mit einer I2C-Adresse
  findet es ihn nicht, dann die ID angeben.
  Nur wenn der Strom genau beim Schreiben dieses einen Sektors ausfällt (wenige Millisekunden), kann die BOOTSEL-Taste
  nötig sein.
- Bei `-1` allein liegt Core0 so lange in `~/.picoload/<ID>.core0`, danach wird die Datei gelöscht. Nach einem Abbruch
  deshalb denselben Benutzer verwenden oder beide Cores laden.
- Bricht picotool beim Neustart ab, steht alles schon im Flash. Dann RESET drücken.
- Seit 24.12.2026, Schritt 1 des Umbaus auf USB. Beide Cores kennen die Bilder danach unter ihrem Dateinamen, im XML
  `rawimage="Haus"` für `Haus.bin`. Die Firmware wird dafür nicht neu geflasht. Nötig ist Core1 ab Changes 035.
- **Der Ordner ist die Quelle:** Der Bildbereich wird immer ganz neu aufgebaut. Was nicht im Ordner liegt, ist danach
  nicht mehr im Pico. Ein Bild mit dem Namen eines eingebauten Bildes ersetzt es.
- Der Pico muss per USB am Raspi hängen. Mit Core0 vor Changes 037 muss er von Hand in den BOOTSEL-Modus: BOOTSEL halten
  und dabei RESET drücken oder das Kabel einstecken. Während des Ladens steht die Anzeige.
- `<display>` ist der `DeviceName` aus `mqdisplay.cfg`, die ID (16 Hexziffern, zeigt `-s`) oder die I2C-Adresse. Der Pico
  wird über `DeviceSerial` erkannt, sonst über die I2C-Adresse, die sich aus seiner ID ergibt. Passen zwei Picos, wird
  nicht geraten, dann die ID angeben.
- **`picoload -s`** liest die cfg (`-c`, wird nie geändert) und gibt einen Block aus, der ohne Änderung alle Zeilen
  ersetzt, die in `[I2C]` mit `Device` beginnen (`devblock.h`):
  - Ein Pico am USB bekommt `DeviceSerial`, Name und `DeviceID` bleiben. Displays, die nicht am USB sind, bleiben
    wie sie sind.
  - Ein unbekannter Pico bekommt die nächste freie `DeviceID` und den Namen `Pico_` mit den letzten 4 Hexziffern.
  - Haben zwei Picos dieselbe Adresse, wird nicht geraten: Beide bekommen neue Namen, die alte Zeile bleibt als
    Kommentar stehen.
  - Picos im BOOTSEL-Modus stehen als Kommentar darunter. Es wird keiner umgeschaltet, Fehler stehen auf stderr.
- Platz: 764 KB, das sind 6 Vollbilder (240x240, RGB565), höchstens 63 Bilder. Jedes Bild belegt ganze 4-KB-Blöcke.
- Namen: 1 bis 15 Zeichen aus `A-Z a-z 0-9 _ - .`, das erste ein Buchstabe oder `_`.
- Bricht das Laden ab, startet der Pico mit den eingebauten Bildern. Dann einfach noch einmal laden.
- Bilder umwandeln, der Name der PNG-Datei bleibt erhalten:
  `python3 tools/LVGLImage.py --ofmt BIN --cf RGB565 -o ~/picobilder/ObenLinks Haus.png`
  Für Bilder mit Transparenz `--cf RGB565A8`. Das Skript stammt unverändert aus LVGL 9.4.0 und braucht
  `sudo apt install python3-png python3-lz4`.
- Formate mit Farbpalette (I1 bis I8, auch die Voreinstellung des Skripts) lehnt picoload ab: LVGL 9.4 stürzt ab,
  sobald ein solches Bild gedreht oder skaliert wird (am PC nachgestellt, 24.12.2026).
- Nötig ist `picotool` ab Version 2.1.1. Ohne root läuft es mit der udev-Regel von picotool.
- Aufbau des Bildbereichs: `src/common/pimg_format.h`, wird auch in Core1 übersetzt. Nach einer Änderung dort beide
  Seiten neu bauen.

### Abschnitt [Identifiers] (gemeinsames Format)

```
[Identifiers]
; <ID>, <FroniusName>, <FormatStr>, <DisplayName>, <Umrechnung>
36, PowerReal_P_Sum, %.1f W, Netzleistung
3, Current_AC_Phase_3, , I3, scalefactor=2
46, Current_AC_Phase_3, , I3_Farbe, scalefactor=3; outval=(inval > 1600 ? 0xff0000 : 0x00ff00)
, Altes_Feld, %d, Alt          ; ohne ID: liefert der WR derzeit nicht
; 38, Visible, ,               ; auskommentiert: bleibt so, ID bleibt belegt
```
- `frpoll -w` vergibt neuen Namen die nächste freie ID, behält vorhandene IDs, FormatStr,
  DisplayName und Umrechnung, nimmt nicht mehr gelieferten Namen die ID, lässt auskommentierte Einträge und
  freie Kommentarzeilen unverändert. Zweiter Lauf ändert nichts.
- Ein FroniusName darf mehrere Einträge haben, jeder mit eigener ID, eigenem DisplayName und eigener
  Umrechnung. So geht ein Wert gleichzeitig als Zahl und als Farbe ans Display. Der gleiche
  DisplayName beim selben FroniusNamen ist ein Fehler. Die ID darf leer bleiben, `frpoll -w` vergibt sie.
- Vorgehen: `frpoll -w` liefert einmal alle Namen, mehrfache Einträge legt man danach per Copy/Paste an.
  Das frpoll auf 192.168.1.10 bleibt deshalb bewusst auf dem alten Stand (Entscheidung vom 22.12.2026):
  Sein `-w` lehnt eine cfg mit mehrfachen Einträgen mit „doppelt“ ab und ändert sie nicht.
- IDs 1…45 entsprechen der alphabetischen Reihenfolge der FroniusNamen (wie im alten fronius-meter).
- Ein Komma ganz am Ende der Zeile (`48, $UNIXTIME, %H, HOUR,`) wird ignoriert.
- Einschränkungen: Kommentar am Zeilenende eines Eintrags geht beim Aktualisieren verloren;
  Kommentarzeilen werden nach 127 Zeichen abgeschnitten.
- Auskommentierte Einträge zeigt mqdisplay nicht an.

### Systemnamen (nur mqdisplay)

Werte, die mqdisplay selbst liefert. Sie stehen an der Stelle des FroniusNamens und beginnen mit `$` (`sysname.c`):
```
48, $UNIXTIME, %H, HOUR
50, $UNIXTIME, %S, SEC
51, $IDLETIME, , MQTTDEAD, outval=(inval >= 300 ? 1 : 0)
```
- `$UNIXTIME`: Systemzeit in Sekunden wie `time()`. Ein FormatStr ist hier ein Format von `strftime()` und liefert
  die Ortszeit mit Sommerzeit, auch mehrere Umwandlungen wie `%H:%M`. `%d` ist also der Tag, `%s` die Sekunden,
  `%-H` die Stunde ohne führende 0. Tages- und Monatsnamen sind englisch.
- Das Ergebnis eines Zeitformats ist selbst der Wert. Ein Text-Datenpunkt bekommt `08`, ein Zahlen-Datenpunkt 8.
  Das ist die einzige Ausnahme von der Regel, dass ein FormatStr nur bei Text erlaubt ist.
- `$IDLETIME`: Sekunden ohne neue Werte per MQTT, in Schritten von 60 (`WATCH_IDLE_STEP_S`). Gezählt wird wie bei der
  15-Minuten-Meldung, vorgehaltene Werte und `status` zählen nicht. Ein Neustart von mqdisplay beginnt bei 0.
- Umrechnung wirkt wie sonst, bei `$UNIXTIME` vor dem Zeitformat.
- Angesprochen werden nur Displays mit einem Datenpunkt, dessen Wert sich geändert hat: SEC jede Sekunde, MIN jede
  Minute. Ohne `$UNIXTIME` in der cfg entfällt der Sekundentakt.
- Auf stdout lösen Systemnamen allein keine neue Ausgabe aus, sie erscheinen mit dem nächsten Block.
- Ein unbekannter `$`-Name wird beim Start gemeldet und hat keinen Wert.
- `frpoll -w` nimmt Systemnamen die ID nicht weg. Das gilt erst für ein frpoll ab dem Stand vom 24.12.2026.

### Umrechnung (optional, nur mqdisplay)

Fünftes Feld in `[Identifiers]`, zwei optionale Teile, durch Semikolon getrennt:
`scalefactor=<n>; outval=<Formel>`. Groß-/Kleinschreibung ist egal.

1. `scalefactor` ist ein Exponent zur Basis 10 (-20 bis 20): 2 macht aus 1,6 → 160, -3 aus 4500 → 5.
   Das Komma wird im Text verschoben, es gibt also keine Rundungsfehler.
2. Mit `scalefactor` (auch 0) wird gerundet, genau ,5 vom Nullpunkt weg. Ohne `scalefactor` bleibt nur der
   ganzzahlige Teil. Das Ergebnis ist `inval` (int32).
3. Die Formel liefert `outval` (int32). Ohne Formel ist `outval = inval`.
4. `outval` ist danach der Wert. Zahlen- und Farb-Datenpunkte bekommen ihn unverändert, bei Text wird er
   mit dem FormatStr formatiert.

- Formel: `inval`, Dezimal- und Hexzahlen (bis `0xffffffff`), Klammern und
  `+ - * / % << >> < <= > >= == != & ^ | ~ ! && || ?:` mit dem Vorrang von C.
- Datumsfunktionen machen aus einer Unix-Zeit (`$UNIXTIME`) eine Zahl in Ortszeit mit Sommerzeit: `HOUR(x)`,
  `MINUTE(x)`, `SECOND(x)`, `DAY(x)`, `MONTH(x)` (1 bis 12), `YEAR(x)` (vierstellig) und `WDAY(x)` (0 = Sonntag,
  1 = Montag bis 6 = Samstag, wie `%w`). Das Argument darf ein Ausdruck sein, die Funktionen sind kombinierbar:
  `53, $UNIXTIME, , TAGMIN, outval=HOUR(inval)*60+MINUTE(inval)`. Der FormatStr bleibt dabei leer, denn bei
  `$UNIXTIME` ist er immer ein Zeitformat und würde das Ergebnis noch einmal als Uhrzeit deuten.
- Eine falsch geschriebene Umrechnung meldet mqdisplay beim Start und beendet sich.
- Division durch 0, Überlauf, Schiebeweite außerhalb 0…31 oder ein Rohwert, der keine Zahl ist:
  Meldung auf stderr, auf stdout „(Umrechnung nicht moeglich)“, das Display behält den alten Wert.
- Jeder Eintrag hat höchstens eine Umrechnung. Für mehrere mehrere Einträge anlegen, siehe oben.
- `frpoll -w` lässt Umrechnungen unverändert.
- Farb-Datenpunkte (GUI_RGB888) bekommen `outval` als int32 `0xRRGGBB`.
  Nötig ist eine Core0-Firmware mit GUI_RGB888 in `dp_set_to_variant()` (ältere melden `wrong type`).
  Am 22.12.2026 vom echten Pico angenommen (Datenpunkt I21, `bggradcolor`).
- stdout zeigt Farb-Datenpunkte immer als `0x%06x`. Den Datentyp liefert erst der Pico: War er seit dem Start von mqdisplay nicht
  erreichbar oder hat er noch kein Layout, erscheint die Zahl wie bei jedem anderen Wert. Fällt er
  später aus, bleibt es bei `0x%06x`.

### FormatStr

printf-artig mit genau einer Umwandlung, Text davor/dahinter erlaubt, `%%` = Prozentzeichen.
- Ganzzahl (Wert wird gerundet): `d i u x X o`
- Gleitkomma: `f F e E g G a A`
- Text: `s`
- Flags `- + Leerzeichen # 0`, Breite und Genauigkeit als Zahl; Längen wie `l`/`ll` werden ignoriert.
- Nicht erlaubt: `*`, `n`, `p`, `c`, mehrere Umwandlungen. Ungültig oder leer → Rohwert.
- Beispiele: `%.1f W` → `296.1 W`, `%d Wh` → `1096016 Wh`, `%6.2f A` → `  0.51 A`.

## Quellcode

```
Makefile.frpoll, Makefile.mqdisplay, Doxyfile, frpoll.cfg, frpoll.service, mqdisplay.cfg, mqdisplay.service
src/common/   meter.c/h   (HTTP-Abruf + JSON-Flattener, nur POSIX-Sockets)
              ini.c/h     (tabellengesteuerter INI-Parser)
              idfile.c/h  ([Identifiers] lesen/abgleichen/schreiben)
              mqtt.c/h    (libmosquitto-Hülle: publish, subscribe, Reconnect)
              valfmt.c/h  (FormatStr prüfen und anwenden)
              pimg_format.c/h (Bildbereich im Flash, auch für Core1)
              pico_frame.c/h (Rahmen für USB, auch für Core0), pico_id.c/h (ID eines Pico, I2C-Adresse daraus)
              devcfg.c/h  (Gerätezeilen aus [I2C] für i2csetup und picoload)
src/i2c/      pico_i2c.c/h (Protokoll zum Pico, I2C), pico_usb.c/h (dasselbe über USB),
              pico_notify.c/h (Meldung i2csetup an mqdisplay)
src/i2csetup/ main.c, layout.c/h (Layout lesen und laden, auch für picoload), xmlsend.c/h (XML-Text senden)
src/picoload/ main.c, imgarea.c/h (Bildbereich bauen), picotool.c/h (Aufruf von picotool), devblock.c/h (picoload -s),
              uf2.c/h (Firmware prüfen), flash.c/h (sichere Reihenfolge), target.c/h (Pico suchen und umschalten)
src/frpoll/   main.c, cmdline.c/h, frpoll_cfg.c/h
src/mqdisplay/ main.c, cmdline.c/h, mqd_cfg.c/h, selection.c/h, display.c/h,
              convert.c/h (Umrechnung), instance.c/h (Sperre gegen doppelten Start),
              watch.c/h (Meldung, wenn keine neuen Werte kommen; $IDLETIME),
              sysname.c/h (Systemnamen $UNIXTIME und $IDLETIME)
test/         test_display.c (I2C-Ausgabe mit simulierten Picos), test_convert.c (Umrechnung),
              test_watch.c (Meldung ohne neue Werte), test_setup.c (i2csetup),
              test_cfg.c (Gerätezeilen in [I2C]), test_sysname.c (Systemnamen),
              test_picoload.c (Bildbereich, picoload mit nachgebautem picotool, Memory-Maps),
              test_frame.c (Rahmen), test_usb.c (nachgebaute Picos am USB, mqdisplay und i2csetup),
              test_flash.c (picoload mit Umschalten, Abbruch nach jedem Schritt), sim_pico.h (nachgebauter Pico am USB),
              test_block.c (Ausgabe von picoload -s in eine cfg einsetzen und lesen)
tools/        LVGLImage.py (PNG in LVGL-Bilddatei umwandeln, aus LVGL 9.4.0)
```
Konventionen: Doxygen-Kommentare (deutsch), Funktionsköpfe zwischen `/` + 79 `*` und
79 `*` + `/` (je 80 Zeichen); Optionen und cfg-Schlüssel tabellengesteuert erweiterbar.

Vorgänger: `fronius-meter` (las direkt vom WR, Tripel-Ausgabe, `fronius.cfg` mit `[Identifier]`),
liegt nur noch auf dem PC in `E:\GIT-Repos\RaspiPico\fronius-meter` (nicht in Git), auf dem Raspi seit 22.12.2026 gelöscht.

## Offene Punkte / Ideen

- Standard-Format für Werte ohne FormatStr (z. B. `%.3f`), derzeit Rohwert mit bis zu 15 Stellen.
- Kommentare am Zeilenende in `[Identifiers]` erhalten; Kommentarzeilen länger als 127 Zeichen.
- Optional: Benutzer/Passwort für mosquitto.
- Optional: frpoll veröffentlicht nur geänderte Werte (derzeit vergleicht mqdisplay).
- Seit 22.12.2026 leitet der Pico seine I2C-Adresse aus der unique_id ab (Core0 `main.c`, Changes 034). Das
  vorhandene Display hat dadurch 0x77 statt vorher 0x24. Core0 gibt die Adresse beim Start auf seiner Konsole aus.
- Seit 22.12.2026 lokal in Git (Repo RaspiPico, Ordner `fronius`). Nicht in ein öffentliches Repo pushen, die Dateien enthalten IP-Adressen des Heimnetzes.
