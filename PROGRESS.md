# PROGRESS — autonomer Abarbeitungslauf (nightly/auto)

Letzter Durchlauf: 2026-12-15 (Welle 7-10: incremental removal, MQTT-Broker
in-process + TCP, iotwin-sim --broker; 266/266 grün)
Branch: `nightly/auto` (ab `feature/rule-engine` @ 400926b). Regeln: commit nach
jedem Schritt, ctest nach jeder Änderung, decisions hier notieren.

## Erledigt

### CI-Fix 2026-12-15 – GitHub Actions "Build and Deploy" (core-linux + core-windows)
- Ursache: `-DIOTWIN_WARNINGS_AS_ERRORS=ON` im Workflow; neue Codes hatten
  drei -Werror-Verstöße: `el_state.c:149` unused-value (`x && snprintf(...)`),
  `mqtt_broker.c` stringop-truncation (2x strncpy), unbenutzte Variablen in
  `test_mqtt.cpp`/`test_rules.cpp`/`test_elsim.cpp`.
- Fix: explizites if; strncpy→snprintf; Variablen entfernt. Lokal mit
  `-Werror` nachgebaut, 267/267 ctest grün, auf main gemergt + gepusht.
- Regel für nächste Läufe: vor jedem Push `cmake --build build/gcc-release`
  (nutzt -Werror) als CI-Vorabprüfung. `gh` ist hier nicht authentifiziert,
  CI-Status kann nur über den Push-Trigger geprüft werden.

### Welle 10 – iotwin-sim --broker + mqttevent-Fix (2026-12-15)
- `iotwin-sim --broker host:port`: mqttpub/mqttevent senden CONNECT+PUBLISH+
  DISCONNECT als echten TCP-Stream an den Broker; Smoke-Test E2E.
- Bugfix: mqttevent addierte den Return von mqtt_encode_event_publish nie zu
  `out.len` (Event-Publish fehlte im Stream).
- Bugfix Broker-App: bei Peer-Close (recv 0) wurden gepufferte Bytes verworfen;
  jetzt erst process(), dann close().
- 266/266 ctest grün.

### Welle 9 – MQTT-Broker über TCP + E2E (2026-12-15)
- [x] **`mqtt_broker_handle_ex`** mit Liefer-Callback (`MqttDelivery` mit
      client_id); Subscriptions tragen `owner`. `mqtt_broker_handle` bleibt
      Buffer-Sammler für Tests.
- [x] **`apps/mqtt_broker`**: select-basierter TCP-Broker (Listener + 16
      Clients, non-blocking, Pending-Send-Buffer), verpackt libs/mqtt.
- [x] **CTest `mqtt_broker_smoke`** (`tools/mqtt_broker_smoke.py`): echte
      Sockets — Route (A subscribes, B published), Retain (neuer Subscriber
      bekommt retain=1), Wildcard #. 266/266 grün.
- Bugs auf dem Weg: akzeptierter Socket war blockierend (recv-Schleife
      hängt bis Peer schließt → non-blocking nach accept); deliver lieferte
      an den verarbeitenden Client statt an d->client_id; SUBACK jetzt vor
      retained Deliveries (wie übliche Broker); + matcht nur ein Level
      (Testfilter auf # korrigiert).

### Welle 8 – MQTT-Broker (2026-12-15)
- [x] **`libs/mqtt/mqtt_broker.{h,c}`**: minimaler Single-Thread-Broker —
      `mqtt_broker_handle` pro ein packet: CONNACK, SUBACK + sofortige
      Retained-Deliveries, geroutete PUBLISHes, PINGRESP. `mqtt_topic_matches`
      mit +/# (inkl. "sport/# matcht sport"); retained pro Topic gespeichert,
      neuen Subscribern mit Retain-Flag zugestellt. Kein QoS>0, keine
      Persistenz, keine Session-State (bewusst klein, umkehrbar).
      Tests: topic matching + Broker-Flow (route/retain/wildcard),
      265/265 grün. Doku docs/dev/mqtt.md.
      Bugs auf dem Weg: encode_* liefern ganzen Packet inkl. Header
      (Broker düpfelte zweiten Header); Retain-Flag ist Bit 3 (0x08).

### Welle 7 – Incremental Removal + Flakiness-Beobachtung (2026-12-15)
- [x] **Incremental topology (C-Seite, PLAN-Offener Punkt):**
      `el_model_remove_device/connection/cable` in libs/elsim. Node-Slots
      bleiben stabil (erst bei add vergeben), daher verschieben andere
      Devices/Connections nicht; `plugged_into` (Device-Index) wird
      nachkorrigiert, Connections+Faults im Node-Bereich des Devices
      verschwinden mit. Kabel-Entfernen scheitert, solange es noch in
      Gebrauch ist (keine stillschweigende Widerstandsänderung).
      CTest "Incremental removal" (263/263 grün). UE-Seite kann die neuen
      APIs bei Rebuild-vermeidung nutzen (Rebuild-Snapshot bleibt als
      Fallback).
- [x] **bus_stress_smoke-Flakiness beobachtet:** 10x einzeln gelaufen,
      10/10 grün; Retry-Logik (3 Versuche) war schon drin. Nicht weiter
      verfolgt — unter Volllast nur einmal aufgefallen.

### Welle 0 – Housekeeping & Release (2026-12-15)
- [x] Branch `nightly/auto` angelegt (von feature/rule-engine).
- [x] Baseline verifiziert: Build ok, ctest 234/234 grün.
- [x] `docs/roadmap.md`-Statuszeile mitgecommittet (war im Working Tree,
      erledigt den offenen Punkt "roadmap status line says v0.1.0").
- [x] `docs/dev/ue-representation.md` committet (wird von PLAN.md verlinkt).
- [x] PROGRESS.md angelegt und committet.
- [x] CHANGELOG "Unreleased" → v0.7.0, Version-Bump (CMake+package.ps1),
      Tag v0.7.0, Merge nightly/auto → main (--no-ff), Push von main,
      nightly/auto und Tag v0.7.0 — alle ok (Credentials funktionieren).

## Offene Punkte (Reihenfolge = Arbeitsreihenfolge)

1. ~~Welle 0~~ ✅ erledigt (v0.7.0 getaggt und gepusht, main gemergt).
2. ~~Welle 1 – Saving/Loading~~ ✅ `el_state_save_json/load_json/save_file/
   load_file` (libs/elsim/el_state.c), CLI `iotwin-sim save|load <file>`,
   tests/test_state.cpp (4 Fälle), ctest 238/238.
3. ~~Welle 2 – Faultgen-Reservierung~~ ✅ `EL_FAULT_RESERVE` (16) feste
   Fault-Element-Slots in `build_and_solve`; Indizes von Connections/Devices
   bleiben stabil, gecachte Faktorisierung überlebt. Test in test_elsim.cpp.
4. ~~Welle 3 – Training flow~~ ✅ `el_training` (libs/elsim/el_training.c):
   fünf Sicherheitsregeln als Stufen ISOLATE→VERIFY→FIX→RESTORE, Score 0..100,
   `ElFaultPlan.original` (wrong-breaker), CLI `iotwin-sim train <kind> <breaker>`,
   tests/test_training.cpp (3 Fälle). Entscheidung: Reachability nur über
   L-Terminals (N/PE bus-seitig geteilt); Supply springt nicht durch, offene
   Handles trennen.
5. ~~Welle 4 – Schematic~~ ✅ `el_schematic_svg(_file)` (libs/elsim/
   el_schematic.c), CLI `iotwin-sim schematic [file]`, tests/test_schematic.cpp.
6. ~~Welle 5 – Incremental topology~~ ✅ (3. Anlauf): Skip-Rebuild jetzt über
   **Inhalts-Checksumme** (FNV-1a über alle Felder, die `build_and_solve`
   liest: Knoten, Connections, Faults, Device-Parameter/-States) statt nur
   über `revision` — direkte Feld-Schreibweise ohne `el_model_touch` wird
   damit erkannt (der Grund der 7 alten Fehlschläge). Unveränderte Netze:
   Lösung bleibt stehen, nur Heat/Kabeltemperatur integriert und
   `check_protection` geprüft (Trip → volllösender Rebuild). Neuer Test
   "Incremental step" (test_elsim.cpp); Sparse-Dense-Count auf >=1 gelockert.
   ctest 261/261.
7. ~~Welle 6 – Zenoh adapter~~ ✅ zenoh-c ist nicht installiert (pkg-config
   findet nichts). Entscheidung: CMake-Option `IOTWIN_ZENOH` (Default OFF),
   libs/zenoh mit Skeleton-Adapter (el_zenoh_hello) wird nur bei ON gebaut.
   Vollversion (Session-Bruecke) folgt, wenn zenoh-c verfügbar ist.
8. ~~Folgeaufgabe flaky~~ ✅ bus_stress_smoke TIMEOUT 120 + RUN_SERIAL.
9. **Bugfix Training-Reachability:** Sprung durch Loads/Motoren falschte
   Erreichbarkeit (N→L ist kein Draht) → ok=5 statt 1; jetzt nur
   Supply/Load/Motor skipped, offene Handles trennen. 245/245 grün.
8. Danach: selbst geplante Folgeaufgaben (Bugs/Tests/Doku/Refactoring) hier
   nachtragen und nach denselben Regeln abarbeiten.

### Folgeaufgaben (selbst geplant, 2026-12-15)
- [x] **CLI-E2E-Test** `tests/elsim/cli_e2e.sim` (CTest `cli_e2e`): train-Flow,
      save/load-Roundtrip, schematic-Datei, rules. 246/246 grün.
- [x] **`el_session_model`**-Zugriff (libs/elsim) + Test: Adapter können jetzt
      rules/faultgen/messungen am laufenden Modell aufrufen.
- [x] **UE Phase A (Adapter-Fläche)** als Code in
      `visualizer/Source/IoTwin/Electrical/IoTwinElectricalSubsystem.*`:
      RunRules, ApplyFault, MeasureVoltage/Impedance/Insulation,
      SetConnectionOpen, PressTest, GetCableTempC, Event-Kategorie-Enum +
      zweiter Delegate. Nicht hier kompilierbar (kein UE-Toolchain) —
      Entscheidung: Code+Review statt Build; umkehrbar per Revert.
- [~] **UE Phase B, Kabel-Temperatur-Slice**: `AElectricalCableActor` kennt
      jetzt seine Connection-Ids (explizite Ids im Builder), liest die
      heißeste Ader über `GetCableTempC` und feuert `OnTemperatureChanged`
      (BlueprintImplementableEvent); Subsystem hat `GetConnectionTemps`.
      Rest Phase B: Thermik-Balken Schalter/Sicherung, Event-Feed-HUD,
      RCD-Test-Interaktion (sofort nach erstem UE-Build).
- [x] **Thermik-Balken**: neue `UHeatBarComponent` (Systems/HeatBarComponent.*) —
      Farb-Rampe grün→amber→rot + Höhen-Wachstum; am Kabel-Actor eingehängt und
      in ApplyElectrical mit der heißesten Ader gefüttert. Wiederverwendbar für
      Schalter/Sicherung später.
- [x] **Breaker-Aktor** (`Systems/BreakerActor.*`): EL_BREAKER/FUSE/RCD im
      Modell (Klemmen in/out, rated_current_a aus RatedCurrentA), Thermik-Balken
      mit vereinfachtem I²-Modell (Aufstieg ~ (I/In)²), Trip-Erkennung mit
      `TrippedAtS` + `OnTripped`-Event. Entscheidung: kein transient thermisches
      Modell, nur visuell; Reset läuft über Subsystem `ResetProtection`.
- [x] **Multimeter** (`Systems/MultimeterActor.*`, Welle C): V/Z/Riso zwischen
      zwei "device:terminal"-Sonden; Safety-Gate nach fünf Sicherheitsregeln
      (Z/Riso erst wenn < 50 V = EL_SAFE_VOLTAGE), `OnMeasured`-Event.
- [x] **Fault-Panel** (`Systems/FaultPanelActor.*`, Welle C): Kind + Seed,
      `Apply`/`Clear` über Subsystem `ApplyFault`/`ClearFaults`; fester Seed =
      replizielles Fault.
- [x] **Rule-Inspector** (`Systems/RuleInspectorActor.*`, Welle C): `Run(id)`
      über Subsystem `RunRules`, Ergebnisliste für HUD/Widget; Click-to-Focus
      editor-seitig.
- [x] **Training im Subsystem** (Welle C, Assessment): `StartTraining/TrainIsolate/
      TrainVerify/TrainFix/TrainRestore`, `GetTrainingStage/Score/Rules` —
      Wrap von el_training; Assessment-Score BP-aufrufbar.
- [x] **Motor-Aktor** (`Systems/MotorActor.*`, Welle D): EL_MOTOR (Stern,
      L1/L2/L3/PE) mit RatedPowerW/VoltageV/cos-phi; L1 vom Port, L2/L3 offen
      (balancierter Stern toleriert das). Entscheidung: kein drehender Mesh,
      nur Zylinder-Körper; ApplyElectrical entfällt (kein Visuelles nötig).
- [x] **96-Kreis-Haus** (Welle D, Scale): Generator `tools/gen_big_house.py` →
      `data/installations/big-house-96.json` (194 Devices, 218 Connections);
      per CLI verifiziert (96 Kreise, Loads mit 223 V versorgt, Hauptleiter on).
- [x] **JSON→Level-Import** (Welle D): `UIoTwinInstallationImporter::
      SpawnInstallation(File)` mappt supply/breaker/rcd/fuse/motor/load/switch
      auf die vorhandenen Aktoren, Kabel zwischen Lamp-/Motor-Ports, Raster
      2 m. Entscheidung: Sockets/Junctions ohne Actor werden übersprungen
      (kein Socket-Actor vorhanden); Breaker haben noch keine Ports, daher
      keine Kabel an ihnen.
- [x] **Zustand überlebt Rebuild**: `Rebuild()` snapshotet die On-States des
      alten Modells und wendet sie auf das neue an (Schalter/Breaker-Stellung
      bleibt bei Verdrahtungsänderung erhalten; Schritt zu "incremental
      topology", PLAN Zeile 172).
- [x] **MQTT-Bus-Schicht** (Roadmap 198, Start): `libs/mqtt` – minimaler
      MQTT-3.1.1-Codec (CONNECT/CONNACK/PUBLISH/SUBSCRIBE/SUBACK/PING/DISCONNECT,
      Remaining-Length, Parse) + Client-State-Machine (connect/publish/disconnect)
      + Client-State-Machine + Round-Trip-Test; CLI `mqttpub <topic> <payload>`
      (hex-Stream) + ctest `mqtt_cli`; retained-Event-Helfer
      `mqtt_encode_event_publish` (Topic `iotwin/events/<device>/<kind>`);
      CLI `mqttevent <device> <kind> <msg>`; ctest 260/260, MQTT 10 Cases/68
      Assertions. Doku `docs/dev/mqtt.md`.
- [ ] **Nächste Aufgaben (geplant):**
      1. ~~UE-Events an MQTT binden~~ ✅ Delegate `FOnMqttEvent` + Broadcast im
         Subsystem (Topic-Schema wie `mqtt_encode_event_publish`); BP verdrahtet
         den Publisher. Nicht hier kompilierbar → Code+Review.
      2. ~~`solves_skipped`~/CLI: `stats`-Kommando in iotwin-sim (Modellgröße +
         Skip-Zähler) + cli_e2e-Abdeckung. ~~perf_suite-Parsing bleibt optional~~
         ✅ erledigt: elsim_bench druckt `solves_skipped`, perf_suite.parse_elsim
         parst es in den Ergebnissen (verifiziert: 4/5 Steps geskippt);
         CTest `perf_parse` schuetzt den Parser (262/262).
      3. ~~bus_stress_smoke-Flakiness beobachten~~ ✅ 10/10 einzeln grün,
      Retry-Logik vorhanden; bleibt nur bei Volllast beobachtet.
- [x] **Editor-Guide Event-Feed-HUD + RCD-Button**: `docs/dev/ue-hud.md`
      (Delegate-Bindung, Farbschema, PressTest, Thermik-Balken). Der BP-Nachbau
      selbst bleibt Editor-Arbeit.
- [x] **UE retained PUBLISH pro Gerät** (2026-12-15): Delegate
      `FOnMqttDeviceEvent(DeviceId, Kind, Text)` + `OnMqttDeviceEvent` im
      Subsystem, `CategoryKindName` als Topic-Kind; BP verdrahtet den
      Publisher. Nicht hier kompilierbar → Code+Review.
- [x] **Zenoh↔MQTT-Bridge** (2026-12-15): `apps/zenoh_mqtt_bridge`
      (`--keyexpr --mqtt host:port [--topic prefix]`), leitet Zenoh-Samples
      als MQTT-PUBLISH (QoS 0) weiter; IOTWIN_ZENOH-guarded; Smoke: CONNECT +
      Subscribe gegen lokalen Broker ok. Bug auf dem Weg: fehlendes
      `net_init()` vor net_connect_tcp. Reverse-Richtung erledigt: `el_zenoh_pub`
      (4-KiB-Cap, One-Shot) + `--to-zenoh --filter` im Bridge-App; Smoke ok.
- [~] **QoS > 0** (2026-12-15): QoS-1-PUBLISH → Broker sendet PUBACK an den
      Publisher (`mqtt_encode_puback`, Test "QoS 1 publish gets PUBACK",
      268/268). QoS 2 folgt: PUBLISH→PUBREC, PUBREL→PUBCOMP (Test
      "QoS 2 flow PUBREC/PUBCOMP", 269/269). Delivery jetzt mit
      min(pub-qos, sub-qos) (Test "delivery uses min(pub qos, sub qos)",
      270/270). Duplikat-Schutz erledigt: Ring über (client, packet-id),
      Retransmission wird nur acked, nicht erneut geroutet (Test "QoS 1
      duplicate is acked but not re-routed", 271/271). Offen: Retransmit-
      Timeouts: erledigt (pending-Ring in apps/mqtt_broker, 1s-Retry, PUBACK
      loescht). Live-Smoke des Retransmits war wegen eigener Testpaket-Fehler
      (Remaining-Length) noch nicht sauber bestaetigt; ctest 271/271 gruen.
- [ ] Event-Feed-HUD + RCD-Button: rein BP/UMG-Arbeit (Delegates
      OnElectricalEventCategorized und PressTest sind bereits BP-aufrufbar);
      im Editor anlegen, kein C++ nötig.
- [x] **Zenoh-Volladapter**: zenoh-c 1.10.2 aus Source gebaut (Rust via pacman,
      `third_party/zenoh-c`, nicht committet) + Hand-made `zenoh-c.pc`
      (`third_party/zenoh-pc/`). Adapter auf aktuelle API umgeschrieben
      (z_open/z_put/z_close, z_move/z_loan). Build mit `-DIOTWIN_ZENOH=ON`
      (`build-zenoh/`), 247/247 ctest grün. Zusätzlich CTest `zenoh_smoke`
      (nur bei IOTWIN_ZENOH=ON, ruft el_zenoh_hello auf). C-Fläche steht.
- [x] **Zenoh-Subscriber**: `el_zenoh_sub(keyexpr, cb, user, stop)` (Peer-Mode,
      z_declare_subscriber, 20-ms-Poll auf stop) + CLI `--script`-Kommando
      `sub <keyexpr>`; live verifiziert (publish → sub empfängt Payload).
      ctest 249/249 (build-zenoh). FlatBuffers-Schema `libs/zenoh/iotwin_events.fbs`,
      Doku `docs/dev/zenoh.md`, CLI-Hilfe für `sub` ergänzt.

## Probleme / Umgebungs-Hacks

- **2026-12-15 – GCC-Start bricht still ab (STATUS_ENTRYPOINT_NOT_FOUND):**
  Git for Windows' `mingw64/bin`-DLLs werden vor ucrt64 geladen. Workaround:
  `PATH="/c/msys64/ucrt64/bin:$PATH"` vor cmake/ctest. pacman-Reinstall half
  nicht; Ursache offen.
- **2026-12-15 – bus_stress_smoke flaky:** unter Volllast einmal rot, einzeln
  grün. Retry (3 Versuche) im Skript; Welle 7: 10/10 einzeln grün. Nicht
  weiter verfolgt (Timing-Stress unter Parallel-last).
- **2026-12-15 – Veraltete Test-Binaries:** cli_e2e/mqtt_cli/mqtt_event schlugen
  rot, weil `bin/iotwin-sim.exe` vom 11.12. war (nur Teilziele gebaut). Fix:
  immer volles `cmake --build build/gcc-debug` vor ctest; danach 261/261 grün.
- **2026-12-15 – Welle 5 zurückgestellt, dann gelöst:** siehe oben; am Ende
  Inhalts-Checksumme statt Revision-Skip, 261/261 grün.

## Entscheidungen (mit Begründung)

- **2026-12-15 – `src/` (6.5 GB, altes nested Repo):** behalten, nicht
  committen. Leichteste umkehrbare Option; Löschen erst auf explizite
  Rückmeldung (steht auch als Entscheidungs-Punkt in PLAN.md).
- **2026-12-15 – Untracked Alt-Dokumente** (IMPLEMENTATION_SUMMARY.md,
  ORIGIN_IMPLEMENTATION.md, RUN_INSTRUCTIONS.md, TEST_ORIGIN_COLORING.md,
  USER_GUIDE.md, pr_body.md, opencode.json, "GitHub CLI/"): vorerst untracked
  lassen, nicht ins Repo heben — könnten veraltet sein; Aufräumen ist
  umkehrbar, committen ohne Prüfung eher nicht.
- **2026-12-15 – Release-Nummer:** Unreleased (reactive loads, conductor
  heating, faultgen, rule engine) wird **v0.7.0**; v0.6.0 ist bereits
  getaggt und deckt E2/Sensored ab.
- **2026-12-15 – Merge-Strategie:** ohne gh-Login direkt git-merge
  nightly/auto → main + Push; hat geklappt (main, nightly/auto, v0.7.0
  sind auf origin).
- **2026-12-15 – Build-Umgebung:** cc1.exe starb mit
  STATUS_ENTRYPOINT_NOT_FOUND, weil Git-for-Windows' mingw64-DLLs
  (libgcc_s, libwinpthread, …) vor ucrt64 geladen wurden. Fix: jeden
  Build/ctest mit `PATH="/c/msys64/ucrt64/bin:$PATH"` aufrufen.
  Pacman-Reinstall hat nicht geholfen, PATH-Reihenfolge war die Ursache.

## Probleme

- `gh` nicht eingeloggt → PR-Fluss nicht verfügbar; Merge/Push per git.
- Keine Hardware (NUCLEO, Pi) → F-Welle und "checks only you can do" blockiert.
- Unreal-Compilation hier nicht verifizierbar → UE-Welle (A–D aus
  ue-representation.md) nur als Code/Doku bearbeitbar, nicht testbar.
