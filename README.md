# Flipper File Favorites

Externe Flipper-Zero-App für Momentum, mit der sich Dateien aus verschiedenen Bereichen an einer Stelle sammeln, sortieren und direkt in der zuständigen Original-App öffnen lassen.

## Download und Installation

1. Die aktuelle Datei
   [`flipper_file_favorites.fap`](https://github.com/LukasL2007/FlipperFileFavorites/releases/latest/download/flipper_file_favorites.fap)
   aus dem neuesten GitHub-Release herunterladen.
2. Den Flipper Zero per USB verbinden und qFlipper öffnen.
3. Im Dateimanager der SD-Karte den Ordner `apps/Tools/` öffnen.
4. Die `.fap` in diesen Ordner kopieren.
5. Auf dem Flipper unter **Apps → Tools → Flipper File Favorites** starten.

Beim Aktualisieren wird nur die `.fap` ersetzt. Die Favoriten-Datenbank liegt
getrennt unter `apps_data` und bleibt dadurch erhalten.

## Funktionen

- Loading Screen **„Flipper File Favorites“** beim Start
- Hauptbereiche **All Files**, **Favorites** und **Recently used**
- Automatische Kategorien für:
  - Sub-GHz (`.sub`)
  - NFC (`.nfc`)
  - 125-kHz-RFID (`.rfid`)
  - Infrared (`.ir`)
  - iButton (`.ibtn`)
  - Bad KB
  - U2F
  - JavaScript (`.js`)
  - Flipper-Apps (`.fap`)
  - sonstige Dateien
- Einzelne Dateien hinzufügen
- Ganze Ordner rekursiv importieren
- Bis zu acht importierte Ordner werden beim nächsten App-Start automatisch erneut geprüft
- Importierte Ordner in **Settings → Imported folders** anzeigen und mitsamt allen
  zugehörigen Verknüpfungen entfernen
- Vier frei umbenennbare eigene Kategorien
- Sortierung je Liste:
  - manuell
  - Name A–Z
  - Name Z–A
  - zuletzt hinzugefügt
  - zuletzt geöffnet
  - Dateityp
- Suche über Dateinamen und vollständige Pfade
- Favoriten und Verlauf der letzten 20 geöffneten Dateien
- Fehlende Dateien erkennen, neu verknüpfen oder gesammelt entfernen
- Backup und Wiederherstellung der kompletten Datenbank
- Interner Backup-Spiegel, der von qFlippers **BACKUP** erfasst wird
- Dateiinformationen mit Typ, Größe, Änderungsdatum, Pfad und Launcher
- Sicherheitsabfrage vor Sub-GHz- und Bad-KB-Dateien

## Bedienung

- **OK kurz:** Datei direkt öffnen
- **OK gedrückt halten:** Aktionsmenü öffnen
- **Zurück:** vorherige Ansicht
- Bei der Ordnerauswahl eine beliebige Datei im gewünschten Ordner auswählen; die App
  verwendet deren Elternordner. Leere Ordner können mit der aktuellen öffentlichen
  Dialog-API nicht ausgewählt werden.

Das Langdruck-Menü enthält:

- **Open in original app**
- Favorit hinzufügen/entfernen
- Dateiinformationen
- Verknüpfung umbenennen
- Launcher-App-ID festlegen
- aktuelle Liste sortieren
- manuell nach oben/unten verschieben
- Kategorie ändern
- Datei neu verknüpfen
- Eintrag aus der App entfernen

Das Entfernen eines Eintrags löscht niemals die Originaldatei.
Auch beim Entfernen eines importierten Ordners werden ausschließlich die
Verknüpfungen und der Synchronisierungseintrag gelöscht. Der Originalordner und
seine Dateien bleiben erhalten.

## Öffnen in der Original-App

Die App speichert für jeden Eintrag den vollständigen Dateipfad. Beim Öffnen wird die passende Flipper-App mit genau diesem Pfad über die Deferred-Launch-Queue gestartet. Flipper File Favorites beendet sich vorher, damit der Loader die Ziel-App sauber öffnen kann.

Der Deferred-Launch-Aufruf ist mit UFBT API 87.1 kompilierbar. Ob eine Ziel-App den
übergebenen Pfad tatsächlich direkt öffnet, hängt von deren Firmware-Implementierung
ab und muss für jeden Dateityp auf echter Hardware geprüft werden.

| Datei/Kategorie | Standard-Launcher-ID |
|---|---|
| `.sub` | `subghz` |
| `.nfc` | `nfc` |
| `.rfid` | `lfrfid` |
| `.ir` | `infrared` |
| `.ibtn` | `ibutton` |
| Bad-KB-Pfade | `bad_kb` |
| U2F-Pfade | `u2f` |
| `.js` | `js_app` |
| `.fap` | `Apps` |

Für unbekannte oder zusätzliche Dateitypen kann im Langdruck-Menü eine eigene **Launcher-App-ID** eingetragen werden. Der Wert `auto` setzt wieder auf die automatische Erkennung zurück.

Ein unsicherer generischer Archive-Fallback wird bewusst nicht verwendet, weil Archive in aktuellen Firmware-Versionen keinen normalen C-String-Dateipfad als Startargument erwartet.

## Kompilieren mit UFBT

Im Terminal in diesen Projektordner wechseln und ausführen:

```bash
ufbt
```

Die erzeugte `.fap` liegt anschließend normalerweise im Ordner `dist/`.

Bestätigter sauberer Build: UFBT Target 7, API 87.1 (2. Juli 2026).

Direkt auf einen per USB verbundenen Flipper installieren und starten:

```bash
ufbt launch
```

Alternativ die `.fap` auf der SD-Karte unter `apps/Tools/` ablegen.

## Gespeicherte Daten

```text
/ext/apps_data/flipper_file_favorites/favorites.cfg
/ext/apps_data/flipper_file_favorites/favorites.backup.cfg
/int/flipper_file_favorites/favorites.cfg
```

Der Menüpunkt **Backup** legt die Sicherung auf der SD-Karte ab und aktualisiert
zusätzlich den Spiegel im internen Speicher. qFlippers BACKUP sichert nur den
internen Speicher und nimmt dadurch diesen Spiegel mit. Fehlt die SD-Datenbank
nach einer qFlipper-Wiederherstellung, importiert die App den internen Spiegel
beim nächsten Start automatisch. Änderungen seit dem letzten in der App
ausgeführten Backup sind nicht im Spiegel enthalten.

Maximal werden 128 Dateiverknüpfungen, acht überwachte Ordner und acht Unterordnerebenen verwaltet. Diese Grenzen halten RAM-Bedarf und Startzeit auf dem Flipper berechenbar.
