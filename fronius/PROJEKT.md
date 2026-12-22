# Projekt fronius: Smart-Meter-Werte per MQTT

Stand: 22.12.2026 (frpoll nach 192.168.1.10 umgezogen, Feld Umrechnung in mqdisplay)

## Ziel

Die Werte des Fronius Smart Meter IP 5kA-3 regelmäßig lesen, in einen MQTT-Broker
schreiben und von dort anzeigen bzw. weiterverwenden (z. B. später von einem Pico).

## Hardware und Netz

| Gerät | Adresse | Bemerkung |
|---|---|---|
| Wechselrichter (Fronius) | 192.168.1.30 | Solar API v1, ohne Anmeldung |
| Smart Meter IP 5kA-3 | 192.168.1.31 | eigene REST-API braucht JWT, wird **nicht** genutzt |
| Raspberry Pi „rpi-nodered“ (Debian 13) | 192.168.1.10 | Benutzer `rainer`, **frpoll** in `~/fronius`, Broker mosquitto, Node-RED |
| Raspberry Pi 4 (Raspbian) | 192.168.1.66 | Benutzer `rainer`, **mqdisplay** in `~/fronius`, I2C zu den Picos |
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
mqdisplay --I2C--> Pico-Display(s), Layout per XML-Datei vorher mit i2crunner geladen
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
`Makefile.frpoll` und `Makefile.mqdisplay`, auf dem jeweiligen Pi liegt das passende als `Makefile`.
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
  Meldung erscheint nur dort. Ein späterer systemd-Dienst braucht dafür root, also kein `User=`.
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

[Display Strom]          ; ein Abschnitt je Pico, Name frei wählbar
Address = 0x24           ; I2C-Adresse, auch dezimal (36)

[Identifiers]            ; erzeugt mit: frpoll -w mqdisplay.cfg
...
```

### mqdisplay – Werte an Pico-Displays (I2C)

- Ohne `[Display ...]` bleibt I2C unbenutzt. Die Anzeige auf stdout ist davon unabhängig.
- mqdisplay fragt die Datenpunkte jedes Pico ab. Ein Datenpunkt bekommt den Wert des Eintrags in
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
  Datenpunkte. Lädt jemand nach einem Reset dasselbe Layout schneller als dieser Abstand, bleibt das
  unbemerkt und unveränderte Werte fehlen bis zu ihrer nächsten Änderung.
- Es wird nie ein Layout geladen. Fehlt es (0 Datenpunkte, z. B. nach einem Reset), wird das
  gemeldet und alle 5 s nachgesehen. Ist ein Pico nicht erreichbar, laufen die anderen weiter.
- Voraussetzung ist Pico-Firmware ab Version 1.2 mit dem Kommando 0x23 „Datenpunkt setzen“
  (Format in `src/i2c/pico_i2c.h`), geflasht am 21.12.2026, Anzeige von I1 bis I3 am echten Pico vom Nutzer
  bestätigt. Bei älterer Firmware meldet
  mqdisplay das und sendet nichts.
- i2crunner kennt die Bus-Sperre von mqdisplay nicht: mqdisplay beenden, bevor eine XML-Datei
  geladen wird.
- Test ohne Pico: `make test` (prüft auch die Umrechnung).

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
- Einschränkungen: Kommentar am Zeilenende eines Eintrags geht beim Aktualisieren verloren;
  Kommentarzeilen werden nach 127 Zeichen abgeschnitten.
- Auskommentierte Einträge zeigt mqdisplay nicht an.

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
Makefile.frpoll, Makefile.mqdisplay, Doxyfile, frpoll.cfg, frpoll.service, mqdisplay.cfg
src/common/   meter.c/h   (HTTP-Abruf + JSON-Flattener, nur POSIX-Sockets)
              ini.c/h     (tabellengesteuerter INI-Parser)
              idfile.c/h  ([Identifiers] lesen/abgleichen/schreiben)
              mqtt.c/h    (libmosquitto-Hülle: publish, subscribe, Reconnect)
              valfmt.c/h  (FormatStr prüfen und anwenden)
src/i2c/      pico_i2c.c/h (I2C-Protokoll zum Pico)
src/frpoll/   main.c, cmdline.c/h, frpoll_cfg.c/h
src/mqdisplay/ main.c, cmdline.c/h, mqd_cfg.c/h, selection.c/h, display.c/h,
              convert.c/h (Umrechnung), instance.c/h (Sperre gegen doppelten Start),
              watch.c/h (Meldung, wenn keine neuen Werte kommen)
test/         test_display.c (I2C-Ausgabe mit simulierten Picos), test_convert.c (Umrechnung),
              test_watch.c (Meldung ohne neue Werte)
```
Konventionen: Doxygen-Kommentare (deutsch), Funktionsköpfe zwischen `/` + 79 `*` und
79 `*` + `/` (je 80 Zeichen); Optionen und cfg-Schlüssel tabellengesteuert erweiterbar.

Vorgänger: `fronius-meter` (las direkt vom WR, Tripel-Ausgabe, `fronius.cfg` mit `[Identifier]`),
liegt noch in `~/fronius-meter` und `E:\GIT-Repos\RaspiPico\fronius-meter`.

## Offene Punkte / Ideen

- Standard-Format für Werte ohne FormatStr (z. B. `%.3f`), derzeit Rohwert mit bis zu 15 Stellen.
- Kommentare am Zeilenende in `[Identifiers]` erhalten; Kommentarzeilen länger als 127 Zeichen.
- Optional: Benutzer/Passwort für mosquitto.
- Optional: frpoll veröffentlicht nur geänderte Werte (derzeit vergleicht mqdisplay).
- Displays später über die unique_id des Pico zuordnen statt über eine feste Adresse.
- Seit 22.12.2026 lokal in Git (Repo RaspiPico, Ordner `fronius`). Nicht in ein öffentliches Repo pushen, die Dateien enthalten IP-Adressen des Heimnetzes.
