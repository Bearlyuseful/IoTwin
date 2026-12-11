# Performance

## Methodik

Alle Messungen mit `tools/perf_suite.py` (Ergebnisse: `build/perf/perf_results.json`,
Report: `build/perf/perf_results.md`). Zwei Messwege:

1. **`apps/bus_stress`** — synthetische Bus-Last: N TCP-Clients senden je R Frames/s an
   den `iotwin-bus`, jeder Client empfacht den Loopback aller Frames und misst die
   End-to-End-Latenz (µs, p50/p90/p99/max). Der Bus-`!status`-Zaehler liefert die
   verlustfreien Gegenpruefung (gesendet vs. empfangen pro Knoten).
2. **Elsim-Scaling** — `iotwin-elsim` mit synthetischen Hausgroessen (6–96 Stromkreise,
   bis 4790 Solver-Knoten): Erstschritt-Zeit, Steady-State-Mittel, Schaltvorgang,
   Kurzschluss; plus Vergleich `dense`-Matrix an/aus.
3. **Multi-ECU** — mehrere `can_sim`-Instanzen an einem Bus, geroutete Frames/s.

## Befund 1 (groesster Faktor): Bus-Saettigung bei ~8–16k Frames/s gesamt

| Szenario | Frames/s | Verlust | Latenz avg | Latenz p99 |
|---|---:|---:|---:|---:|
| 8 × 1000 Hz | 8 000 | 0 | 42 µs | 84 µs |
| 16 × 1000 Hz | 16 000 | **122 072** | **8.14 ms** | > 8.19 ms (Bucket-Cap) |
| 16 × 500 Hz | 8 000 | 0 | 81 µs | 279 µs |
| 32 × 500 Hz | 16 000 | **883 741** | **8.16 ms** | > 8.19 ms |

- Der Bus ist ein einziger Worker-Thread mit blockierendem `recv`/`send` pro Knoten.
  Ab ~8k Frames/s total bricht der Durchsatz ein; Wartezeit akkumuliert zu Sekunden-
  Latenz (p50 = 8192 µs ist der Mess-Bucket-Cap — real noch hoerher).
- **Log-Frames haben kaum Einfluss**: `--log-frames` kostet nur ~10–30 µs extra Latenz
  und veraendert das Saeftigungs-Verhalten nicht (Saeftigung weiterhin bei 16k).
- Bis 8k Frames/s ist der Bus verlustfrei und schnell (avg 30–100 µs, p99 < 300 µs) —
  fuer das aktuelle Szenario (eine Handvoll ECU + Visualizer) ist das mehr als genug.
- Ein frueherer scheinbarer "Frame-Verlust beim ersten Frame" war ein separater Bug
  (nur ein neuer Client pro Poll-Zyklus) — behoben via Accept-Drain in `bus_server.c`.

### Loesungsvorschlaege (der Reihe nach)

1. **Backpressure-Cap pro Client** (einfachster Grossgewinn): Wenn ein Client laenger
   nicht liest, seinen Output-Puffer bounded halten und ueberlaufte Frames verwerfen
   (CAN-Zustandsmeldungen sind idempotent — der letzte Stand waere irrelevant).
   Verhindert, dass ein langsamer Consumer den ganzen Bus aufhaelt.
2. **epoll/IOCP statt Poll-Loop** (Windows: Select-Set skaliert ab ~64 Knoten; mit
   32+ Knoten lineares Scannen pro Iteration).
3. **Batch-Write pro Client**: mehrere Frames in einem `send()` bundeln (ein Frame
   ≈ 16 Byte, bei 1kHz × 32 Nodes = 512 syscalls/s mehr als noetig).
4. **Worker-Threads**: Sockets in 2–4 Threads aufteilen; der Bus routet nur noch
   memcpy, I/O parallel.
5. **Visualizer-Seite**: Frames ausserhalb des Sichtbereichs / aelter als 1 Tick
   im selben Frame sameln (dedupe), damit 200 Actors nicht 200× ticken.

## Befund 2: Elektro-Simulation skaliert gut linear

| Kreise | Knoten | Steady-State | Erstschritt | Kurzschluss |
|---:|---:|---:|---:|---:|
| 6 | 164 | 25 µs | 175 µs | 230 µs |
| 24 | 1 202 | 199 µs | 1.18 ms | 1.61 ms |
| 96 | 4 790 | 783 µs | 4.88 ms | 6.56 ms |

- ~0.16 µs pro Solver-Knoten pro Schritt, stabil bis 96 Stromkreise.
- **`dense`-Matrix bringt bei dieser Groesse keinen messbaren Vorteil** (< 1 %) —
  die Sparse-Struktur reicht. Erst bei deutlich groesseren Netzen erneut pruefen.
- Auch im groessten gemessenen Haus (96 Kreise) bleibt ein Simulationsschritt
  unter 1 ms — die Elektro-Sim ist **nicht** der Performance-Flaschenhals; der
  Bus-Transport ist es.

## Befund 3: Multi-ECU-AlltagLast ist trivial

4 ECUs zu 10 ms = 28 Frames/s — drei Ordenungen unter der Saettigungsgrenze.
Hinweis: der Lauf "8 ECUs @ 10 ms" startete die Instanzen nicht rechtzeitig
(0 Bus-Knoten sichtbar), Wert ungültig; 8 ECUs @ 1 ms (82 Frames/s) liefen sauber.

## Visualizer-Szenen-Scaling (UE, gemessen)

`-IoTwinSceneScale=N` (in `GM_Simulation`) erzeugt N × (Relais + Lampe + Kabel +
Schalter) ohne Labels; `IoTwinStats` loggt FPS/Actor-Anzahl alle 5 s, der Bus lief
auf Port 8080. Messung: `-IoTwinQuitAfter=20 -unattended -nosound -abslog=...`
(Stats = Steady-State-Mittel uebersamples, jeweils nach dem ersten 5-s-Fenster;
Logs: `build/logs/scene_*.log`).

| SceneScale | Actors | FPS (Steady) | FPS (erster Sample) |
|---:|---:|---:|---:|
| 1 | 29 | 223 | 180 |
| 10 | 65 | 214 | 203 |
| 50 | 225 | 180 | 160 |
| 100 | 425 | 152 | 147 |
| 200 | 825 | 107 | 97 |

- Deutlich sanfter Anstieg als beim Bus: von 1 auf 200 Einheiten (29 → 825 Actors)
  kostet nur ~52 % FPS — die Simulation (ElectricalCable/Device-Ticks) bleibt
  der groesste Term, aber der Visualizer bleibt auch bei 825 Actors deutlich
  ueber 100 FPS.
- Hinweis `GM_Simulation`: `AGameModeBase` tickt standardmaessig **nicht**
  (`PrimaryActorTick.bCanEverTick = false`); fuer Stats/Quit-Hooks wurde Tick
  im Konstruktor aktiviert.

## Fazit

Der **Bus-Transport ist der dominierende Performance-Faktor**, nicht die
Elektro-Simulation, nicht das Logging und nicht der Visualizer: Der Bus kollabiert
bei ~16k Frames/s (Verluste + Sekunden-Latenz), wogegen 825 Actors im Visualizer
noch ~107 FPS ergeben und 96-Stromkreise-Haeuser den Solver unter 1 ms halten.
Fuer aktuelle Szenarien (≤ 8k Frames/s) ist alles verlustfrei. Die erste
gempfohlene Massnahme ist der **Backpressure-Cap** (pro Client, mit
Frame-Verwerfung), weil er den Saeftigungs-Kollaps verhindert, bevor
epoll/Threads noetig werden.
