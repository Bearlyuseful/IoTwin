# PROGRESS — autonomer Abarbeitungslauf (nightly/auto)

Letzter Durchlauf: 2026-12-15 (Welle 1 fertig)
Branch: `nightly/auto` (ab `feature/rule-engine` @ 400926b). Regeln: commit nach
jedem Schritt, ctest nach jeder Änderung, decisions hier notieren.

## Erledigt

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
3. **Welle 2 – Faultgen-Reservierung (PLAN):** Faults reservieren Elemente,
   damit neue Faults die Topologie/Ordering nicht ändern.
4. **Welle 3 – Training flow (PLAN, Produkt 3):** five safety rules,
   messen, fixen, assessment — Lib + CLI + Tests.
5. **Welle 4 – Schematic aus Installationsbeschreibung (PLAN):**
   z. B. `iotwin-sim schematic` (SVG/Graphviz-Text), CTest.
6. **Welle 5 – Incremental topology changes (PLAN):** rebuild statt full,
   Breaker-States erhalten. (Schwieriger; nach 3 Versuchen notieren.)
7. **Welle 6 – Zenoh adapter (PLAN):** hängt an zenoh-c-Dependency; erst
   prüfen, ob verfügbar — sonst als CMake-Option `IOTWIN_ZENOH=OFF` stubben.
8. Danach: selbst geplante Folgeaufgaben (Bugs/Tests/Doku/Refactoring) hier
   nachtragen und nach denselben Regeln abarbeiten.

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
