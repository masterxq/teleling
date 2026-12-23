# Teleling: Architektur

Nativer, inoffizieller Telegram-Client für Linux-Telefone mit Plasma Mobile.

```
QML / Kirigami (qml/)       Seiten, Delegates
C++ / Qt 6 / KF6 (src/)     app, models, platform, sync, bridge, log, demo
------------------------- cxx, JSON -------------------------
Rust (core/)                teleling-core   Übersetzer TDLib <-> Schnittstelle, Spiegel im Speicher
                            teleling-ffi    cxx-Brücke, keine Logik
                            teleling-cli    Kommandozeile zum Testen
TDLib (libtdjson.so.1)      Netz, Verschlüsselung, Datenbank, Reihenfolge der Updates
```

- TDLib ist die einzige dauerhafte Ablage. Der Kern führt keine eigene Nachrichtendatenbank, sondern einen Spiegel im
  Speicher (Chats, Personen, geladene Nachrichten offener Chats), aus dem synchrone Abfragen sofort antworten.
- TDLib wird über seine C-JSON-Schnittstelle zur Laufzeit geladen (Debian: `libtdjson1`, ab 1.8.66).
- Zwischen Kern und TDLib liegt eine schmale Schicht (JSON senden/empfangen). Der Demo-Modus ersetzt genau sie durch
  eine Attrappe; alles darüber ist derselbe Code.
- Die Oberfläche kennt weder TDLib noch dessen Typen, nur `docs/schnittstelle.md`.
- `api_id`/`api_hash` kommen aus der Umgebung des Baus (`TELELING_API_ID`, `TELELING_API_HASH`), zur Laufzeit durch
  dieselben Variablen ersetzbar. Ohne sie läuft nur der Demo-Modus.
- `TELELING_TEST_DC=1` verbindet zur Laufzeit mit Telegrams Testservern (eigene Konten, für die Entwicklung). Konten dort
  lassen sich nur noch mit einer offiziellen Mobil-App anlegen, die festen Codes der Nummern 99966… gelten nicht mehr.

## Vorgaben von Telegram
- Lesestatus, Online-Status und Tippanzeige verhalten sich wie bei offiziellen Clients; keine Schalter, die sie verfälschen.
- Selbstzerstörende Inhalte verschwinden wie vorgesehen; geschützte Inhalte (`can_be_saved:false`) sind nicht speicherbar.
- Gesponserte Nachrichten in Kanälen müssen angezeigt werden, bevor eine Fassung mit Kanälen veröffentlicht wird.
- Name ohne "Telegram", kein Telegram-Logo, Hinweis "inoffiziell, nutzt die Telegram-API" auf der Startseite.
