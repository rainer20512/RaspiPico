Host-Tests für die IPC (ipc.c, ipc_fsm.c, ipc_msg.c)
====================================================

Zweck
-----
Die Tests übersetzen die unveränderten IPC-Quellen für den PC und prüfen
Pakete, ACK/Request-Trennung, FIFO-Schleife, Send-IDs, Mutex, FSM-Ablauf,
Timeouts und Nachrichteninhalte. Hardware und CrossWorks sind nicht nötig.
Die Test-IDs (IPC-xx, FSM-xx, MSG-xx) entsprechen der Testfallsammlung
analyse/IPC-Testfaelle.md.

Drei Testprogramme
------------------
  test_core0   -DRP2040_M0_0               Sicht von Core0, der Test spielt Core1
  test_core1   -DRP2040_M0_1               Sicht von Core1, der Test spielt Core0
  test_sim     -DRP2040_M0_0 -DCORE1_SIM   beide Seiten in einem Prozess, Ende-zu-Ende

Jede Testdatei bindet ipc.c, ipc_fsm.c und ipc_msg.c per #include ein
("Unity-Build"). Dadurch sind auch statische Daten wie SEND_msg0to1, ipcfsm
und wait_timer im Test zugänglich, ohne den Code zu ändern.

Bauen und ausführen
-------------------
Es wird ein 32-Bit-gcc gebraucht, weil Zeiger in den IPC-Puffern übertragen
werden und die Größen wie auf dem RP2040 sein müssen (der Test prüft das per
_Static_assert).

  Linux:    sudo apt install gcc-multilib make
            make                 (baut und startet alle drei Programme)

  Windows:  MSYS2 mit "mingw-w64-i686-gcc" und "make", in der MINGW32-Shell:
            make CC=gcc

  Weitere Aufrufe:
            make run T=MSG_1     nur Tests, deren ID "MSG_1" enthält
            make CFLAGS_EXTRA=-DDEBUG_IPC=2   mit IPC-Debugausgaben übersetzen
            IPC_TEST_VERBOSE=1 ./test_core0   DEBUG_PRINTF-Ausgaben anzeigen

Der Exit-Code ist 0, wenn alle Tests bestanden sind.

Aufbau
------
  stubs/            Ersatz für die SDK- und Projekt-Header (Include-Pfad zuerst)
    test_prelude.h  wird per -include vorangestellt. Blendet die GUI-Header
                    aus (sie ziehen LVGL nach) und deklariert nur das Nötige
    config/config.h Ersatz für Core0/Core1 include/config/config.h
  mocks/
    mock_pico.c/.h  FIFO (je 8 Worte), Mutex, Timer, IRQ, DMA, TaskNotify,
                    Task-Schleife, Log-Puffer für DEBUG_PRINTF
    mock_app.c/.h   output_putsl, Core1-GUI-Empfänger, memcpy_fast
    test.h          minimaler Testrahmen (TEST, RUN, CHECK, CHECK_EQ, NOTE)

Besonderheiten der Mocks
------------------------
- Timer laufen nie von selbst. Ein Test löst sie mit mock_timer_fire() aus.
- Tasks, die per TaskNotify gemeldet werden, führt mock_run_tasks() aus,
  in der Reihenfolge von TaskRunAll (niedrigste Nummer zuerst).
- push_blocking auf eine volle FIFO wird gezählt (MOCK.push_when_full)
  statt zu blockieren.
- Hooks (MOCK.on_push, on_pop, on_restore, before_task) erlauben, ein IRQ
  genau im kritischen Moment zu simulieren, z. B. ein ACK während des Push.
- Core1 liest den festen Puffer an IPC_FIXEDBUFPOS (0x20041000). Die Tests
  legen dort per mmap/VirtualAlloc Speicher an. test_sim kopiert vor jedem
  Core1-Task ipc_fixedbuff dorthin, das ersetzt die Linker-Platzierung von
  .ipc_fixed.
- AddressSanitizer geht deshalb nur mit test_core0 (bei 32 Bit liegt der
  ASan-Schattenspeicher ab 0x20000000). UBSan geht mit allen dreien:
  make CFLAGS_EXTRA=-fsanitize=undefined

NOTE-Zeilen
-----------
Tests mit NOTE dokumentieren eine bekannte Grenze des heutigen Codes. Sie
gelten als bestanden, solange sich das Verhalten nicht ändert.

Einzige Änderung am Projektcode dafür
-------------------------------------
ipc.c: CORE1_VECTORTABLE ist mit #ifndef umschlossen, damit test_core0 eine
eigene Vektortabelle für IPC-10 vorgeben kann. Für das Target ändert sich
nichts.
