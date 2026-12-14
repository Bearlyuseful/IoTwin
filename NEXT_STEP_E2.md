# Plan für den nächsten Schritt: E2 – Sensoren und Automation

Status: erledigt (2026-12-11) — alle Schritte 0–7 abgeschlossen.
Offen bleibt nur der bewusst nicht enthaltene optionale Schritt
"echter LDR am NUCLEO". Changelog v0.5.0 angelegt, Version auf 0.5.0
gezogen (CMake + ProjectVersion).
Erstellt 2026-12-09 nach v0.4.0.
Begründung: `PLAN.md` markiert E2 als "Next"; E1 (Power/Dimming) ist fertig;
kein neues Fundament nötig, keine neue Hardware nötig. Deckt die gesamte
Kette ab: Bus → ECU-Logik → Datenbanken → Visualizer → Szenarien.
Alternativen (Zenoh-Adapter, Drehstrom/Blindlast, Fehlergenerator) sind
größer bzw. hängen an offenen Architektur-/Lizenzentscheidungen.

## Schritt 0 (Vorbingung): Working Tree aufräumen ✅ erledigt 2026-12-09

- Origin-Based-Light-Coloring (uncommittiert vom 4.12.) geprüft, zwei Fehler
  behoben und als `feature/origin-coloring` gemerged:
  - `CanByteSignalComponent::Transmit()` sendete einen eigenen 3-Byte-Frame
    auf 0x200, was den Frame des `CanSignalComponent` (Byte 0 = Switch-On)
    überschrieb → die ECU las den Schalter als AUS. Fix: Transmit merkt den
    letzten Frame derselben ID und setzt nur sein eigenes Byte.
  - Firmware `gateway_on_button` sendete jetzt 3 Bytes mit Origin 0x01
    (NUCLEO), damit die Lampe im Visualizer grün wird.
- DBC: `SWITCH_STATE` auf 3 Bytes erweitert, Signal `SwitchOrigin` + VAL-Tabelle
  ergänzt, `test_dbc.cpp` angepasst.
- Session-Dokus (IMPLEMENTATION_SUMMARY, ORIGIN_IMPLEMENTATION,
  TEST_ORIGIN_COLORING, RUN_INSTRUCTIONS, USER_GUIDE) lokal excludded;
  die Kurzfassung liegt unter `docs/dev/origin-coloring.md`.

## Schritt 1: Protokoll & DBC (S) ✅ erledigt 2026-12-09

- Neue Nachricht `SENSOR_DATA` (ID `0x202`, Producer `SensorNode`):
  - Signal `AmbientLux` (0..65535 lx, 1 lx/Bit), zyklisch ~200–500 ms
  - Optional `SensorOk`-Bit für Injected-Tests
- `data/dbc/iotwin.dbc` erweitert: `BO_ 514 SENSOR_DATA: 3` mit `AmbientLux`
  (0|16@1+, 1 lx/Bit) + `SensorOk` (16|1) inkl. VAL-Tabelle und `CM_`-
  Kommentaren im Stil von `LAMP_STATUS`; DBC-Version 0.3 → 0.4;
  `SensorNode` in `BU_` aufgenommen.
- `docs/dev/protocol.md`: Zeile `202` in der Signaltabelle plus Hinweis auf
  den Rückwärtskompibilitäts-Fallback (fehlende oder fehlerhafte Sensorframes, manueller Vorrang).
- `apps/can_sim/light_ecu.h`: `LIGHT_ECU_ID_SENSOR_DATA 0x202` und
  `LIGHT_ECU_SENSOR_TIMEOUT_MS 5000` vorab definiert (Schritt 2 baut darauf auf).
- Rückwärtskompatibilität: ECU toleriert fehlende Sensorframes (Fallback) —
  per Test abgesichert.
- Tests: `test_dbc.cpp` dekodiert einen 300-lx-`SENSOR_DATA`-Frame
  (`SENSOR_DATA AmbientLux=300 lx SensorOk=1 (Ok)`), `test_light_ecu.cpp`
  prüft, dass die ECU `SENSOR_DATA` ignoriert und der Lampenzustand
  unverändert bleibt. ctest: **153/153 bestanden**.

## Schritt 2: Light-ECU Auto-Modus in `can_sim` (M) ✅ erledigt 2026-12-11 (`73b8822`)

In `apps/can_sim/light_ecu.c` (Muster beibehalten: Logik frei von I/O und
Zeitquellen → Catch2-testbar):

- Zustands-Erweiterung: `auto_mode`, `lux`, `last_valid_rx_ms`, `threshold_on/off`
- Verhalten: bei `lux < 30` einschalten, `> 50` ausschalten (Hysterese);
  Helligkeit invers zur Lux-Stärke adaptiert (z. B. 100 % bei 0 lx, clamp auf
  20 % bei Tag)
- Priorität: manuelles `DIMMER_CMD`/`SWITCH_STATE` schaltet Auto-Modus aus
  (explizit definieren und im Header dokumentieren)
- Sensorausfall: kein Frame > 5 s → Auto-Modus greift nicht; per Test-Bench
  `@ecu sensor fail` injizierbar → DTC über den bestehenden UDS-Fehlerpfad
- Steuerung: Test-Bench-Befehl `@ecu mode auto|manual` (Kanal existiert schon)

## Schritt 3: Sensor-Simulator (S–M) ✅ erledigt 2026-12-11 (`249f156`)

- Neue App `apps/can_sensor` (eigener Bus-Knoten im System-File):
  - sendet `SENSOR_DATA` zyklisch
  - Test-Bench-Befehle: `lux <wert>`, `dusk` (Rampe runter), `sensor fail`
  - wiederverwendet `libs/can`, Catch2-Test für Zykluszeit

## Schritt 4: Daten & Validierung (S) ✅ erledigt 2026-12-11 (`465bbc7`)

- Komponenten-Datenbank: `data/components/sensors/generic-lux-sensor.json`
  (Kategorie `sensor`, Quellen/Datasheet, `verified`-Flag wie beim NUCLEO)
- Systembeschreibung `data/systems/light-demo.json`: Sensor-Knoten,
  Bus-Member, `SENSOR_DATA` als producer/consumer
- `tools/validate_data.py` (CTest) muss über beide Dateien bestehen

## Schritt 5: Visualizer (M) ✅ erledigt 2026-12-11 (`9683abd`)

- `FSchematicSensorState`: `SENSOR_DATA` wird mit der Live-DBC dekodiert
  (AmbientLux, SensorOk) und vom Subsystem getrackt.
- HUD 3D-Ansicht: Zeile "Ambient: N lx  sensor ok|FAULTY".
- Schaltplan: Sensor-Knoten erscheint datengetrieben automatisch; die
  Activity-Zeile dekodiert die Frames bereits.
- Automation-Test in `SchematicTests.cpp` erweitert (Knoten, Dekodierung,
  State-Tracking, Fehlerpfad). UE-Build/-Test läuft beim Anwender.
- "Tageslicht einstellbar" = `@sensor lux|dusk|dawn` bzw. Szenarien;
  der Smoke-Test ist automatisiert durch `dusk-auto.scn` abgedeckt.

- Schaltplan: Sensor erscheint automatisch als Node (Renderer ist datengetrieben),
  Live-Lux-Dekodierung über die bestehende `CanDatabase`
- 3D/HUD: Lux-Wert sichtbar, einstellbares "Tageslicht" ( simulated ambient value)
- Smoke-Test: Tageslicht runterregeln → Lampe geht im Auto-Modus an, dimmt mit

## Schritt 6: Szenarien & Tests (S–M) ✅ erledigt 2026-12-11 (`7f59d02`)

- `dusk-auto.scn`: Rampe 80→5 lx, An bei <30 lx (Hysterese-Grenzfälle
  exakt 30 lx = noch AUS, 50 lx = noch AN), Dimmkurve invers (71 %→90 %→50 %).
- `sensor-fail.scn`: `@sensor sensor fail` → ok-Bit 0; `@* sensor ok` =
  Recovery-Broadcast; DTC `B1004-11` (0x900411) via UDS-Read und
  Clear-Verhalten; Timeout-Pfad (>5 s ohne gültigen Frame) mit abgedeckt.
- Catch2-Teile (Hysterese-Grenzfälle, Timeout, Prioritäts-Override) bereits
  in Schritt 2 (`73b8822`) abgedeckt.
- ctest: **165/165 bestanden**, Szenario-Suite 11/11 (28,8 s).

- Neue Szenarien in `data/scenarios/light-demo/`:
  - `dusk-auto.scn`: Lux-Rampe → Schwelle unterschritten → Lampe an, Hysterese prüfen
  - `sensor-fail.scn`: Sensor fällt aus → DTC gesetzt, Auto-Modus kippt
- Läuft wie die bestehenden 9 via `run_scenarios.py` in CTest (Linux + Windows)
- Catch2: Hysterese-Grenzfälle (exakt 30/50 lx), Timeout-Logik, Prioritäts-Override

## Schritt 7: Doku & Release-Vorbereitung (S) ✅ erledigt 2026-12-11

- `docs/dev/sensors.md` neu, mkdocs-Navi ergänzt.
- `docs/roadmap.md` Feature-E-Zeile aktualisiert, `PLAN.md` E2 abgehakt.
- CHANGELOG v0.5.0; `CMakeLists.txt` + `DefaultGame.ini` auf 0.5.0.

- `docs/dev/sensors.md` (neu oder Abschnitt in `docs/dev/power.md`), mkdocs-nav
- Roadmap-Statuszeile mitziehen, `PLAN.md` abhaken, CHANGELOG für v0.5.0

## Akzeptanzkriterien (Done, wenn …)

1. CI grün (Linux + Windows), alle neuen Catch2- und Szenario-Tests bestanden
2. Unreal-Automation bleibt 10/10, `validate_data.py` besteht beide neuen Dateien
3. Manuell: Tageslicht absenken → Lampe auto-um und dimmt; `@ecu sensor fail`
   → DTC im Visualizer/`uds_client` sichtbar
4. Ein Branch + PR, gemergt mit Merge-Commit

## Reihenfolge & Aufwand

| # | Paket | Größe |
|---|-------|-------|
| 0 | Working-Tree-Bereinigung | S ✅ |
| 1 | DBC + Protokoll | S ✅ |
| 2 | ECU-Auto-Logik + Unit-Tests | M ✅ |
| 3 | `can_sensor` | S–M ✅ |
| 4 | Komponenten + Systembeschreibung | S ✅ |
| 5 | Visualizer (Schematic + HUD) | M ✅ |
| 6 | Szenarien | S–M ✅ |
| 7 | Doku | S ✅ |

Gesamt ca. M–L, teilbar in 2–3 PRs (z. B. PR1: Schritte 1–4 + Tests;
PR2: Schritte 5–7).

## Bewusst nicht enthalten

- Echter LDR am NUCLEO (ADC): Hardware-Thema, später als eigener Schritt
- Zenoh-Adapter: eigenständige Architektur-Entscheidung (ADR 0008)
