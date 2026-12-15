# UE: Event-Feed-HUD und RCD-Test-Button (Editor-Arbeit)

Die C++-Seite steht (siehe `ue-representation.md`, Phase A/B). Was fehlt, ist
reine Blueprint-/UMG-Arbeit im Editor — hier die verbindliche Anleitung, damit
ein neuer Durchlauf sie ohne Nachdenken nachbaut.

## 1. Event-Feed-HUD

1. Widget-Blau print `WBP_EventFeed`: `ListView` (oder `VerticalBox` mit
   ScrollBox) + Zeilen-Widget `WBP_EventRow` (Text `EventText`, Farbbalken
   `EventColor`).
2. Im Level-Blueprint (oder Subsystem-Instanz) das Delegate
   **`OnElectricalEventCategorized`** (Text, Category) an einen
   Blueprint-Event binden:
   - Category → Farbe: Info=grau, Trip=rot, Overheat=orange,
     Residual=gelb, Fault=magenta (`EIoTwinElectricalEventCategory`).
   - Zeile ans Ende hängen, max. ~50 Zeilen, älteste verwerfen.
3. Optional MQTT-Brücke: **`OnMqttEvent`** hat identische Signatur und ist für
   einen Publisher auf `iotwin/events/<device>/<category>` gedacht
   (Topicschema wie `mqtt_encode_event_publish`, libs/mqtt).

## 2. RCD-Test-Button

1. `WBP_RcdTest`: Button `Test`, Variable `RcdId` (FString, z. B. `rcd1`).
2. OnClicked → `PressTest(RcdId)` (BlueprintCallable, IoTwin|Electrical).
   Rückgabe false = RcdId unbekannt → Info-Zeile ins Event-Feed.
3. Der Trip erscheint ohnehin über `OnElectricalEventCategorized` im Feed.

## 3. Temperatur-Anzeige

- Pro Kabel: `AElectricalCableActor` hat die Thermik-Balken
  (`UHeatBarComponent`) schon eingehängt; der Actor feuert
  `OnTemperatureChanged` (BlueprintImplementableEvent).
- Global für HUD-Zahlen: `GetConnectionTemps` (BlueprintPure) oder
  `GetCableTempC(ConnectionId)`.
- Shadertypen/Schalter/Sicherung: HeatBarComponent ist wiederverwendbar, am
  jeweiligen Actor like am Kabel anhangen und mit der jeweiligen
  Kabeltemperatur füttern.

## Verifikation

Sobald ein UE-Build möglich ist: Editor öffnen, Feed im PIE sichtbar, RCD-Test
löst Trip-Event aus, MQTT-Bridge veröffentlicht auf dem obigen Topic-Schema.
