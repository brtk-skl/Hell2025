# Hell 2025: Entwickeln ohne Windows-PC

Dieser Fork baut das Spiel automatisch in der Cloud (GitHub Actions, Windows-Server mit Visual Studio 2022).
Du brauchst lokal **keinen** Windows-Rechner zum Kompilieren, nur zum Spielen.

## So läuft es

```
Code ändern (Mac / Server)  →  git push  →  GitHub baut (ca. 15–30 min)  →  Release "build-N"
                                                                                  ↓
                                         Windows-PC: Hell2025Launcher.exe → "Aktualisieren" → "Spielen"
```

- **Builds und Fehler-Logs:** https://github.com/brtk-skl/Hell2025/actions
- **Fertige Builds:** https://github.com/brtk-skl/Hell2025/releases
- **Launcher (einmal laden):** https://github.com/brtk-skl/Hell2025/releases/latest/download/Hell2025Launcher.exe

## Der Launcher (Windows)

1. `Hell2025Launcher.exe` herunterladen und starten. Windows SmartScreen meckert beim ersten Mal,
   weil die exe nicht signiert ist: **"Weitere Informationen" → "Trotzdem ausführen"**.
2. **Installieren:** Ordner wählen. Beim ersten Mal werden ca. 11 GB Assets geladen.
   Abbrechen ist kein Problem, es geht beim nächsten Mal an derselben Stelle weiter.
3. Danach lädt **Aktualisieren** nur noch das, was sich wirklich geändert hat (meist nur die exe, ein paar MB).
4. Der Launcher zeigt an, ob auf GitHub gerade ein Build läuft oder fehlgeschlagen ist (Klick öffnet das Log).
5. Der Launcher aktualisiert sich selbst, wenn sich sein Code ändert.

Jede Datei wird nach dem Download mit der Git-Prüfsumme verglichen. **Dateien prüfen** repariert kaputte oder fehlende Dateien.

## Code bearbeiten auf dem Mac

Nur den Code holen, ohne die 11 GB Assets:

```bash
git clone --filter=blob:none --sparse https://github.com/brtk-skl/Hell2025.git
cd Hell2025
git sparse-checkout set .github Launcher Hell2025/Hell2025/src Hell2025/Hell2025/vendor Hell2025/Hell2025/res/shaders Hell2025/Hell2025/res/config Hell2025/Hell2025/res/maps
```

Bearbeiten mit VS Code / Cursor / Claude Code, dann:

```bash
git add -A && git commit -m "Was ich geändert habe" && git push
```

Der Commit-Text taucht im Launcher unter "Änderungen" auf.

Shader (`res/shaders`) und Configs sind Assets: Änderungen daran kommen ebenfalls über den Launcher an.

## Updates vom Original-Entwickler

Der Workflow **"Original-Updates holen"** schaut jeden Morgen, ob es bei `livinamuk/Hell2025` neue Commits gibt,
übernimmt sie und startet einen Build. Manuell starten: Actions → "Original-Updates holen" → "Run workflow".
Wenn eigene Änderungen mit dem Original kollidieren, schlägt er fehl, dann muss von Hand gemergt werden.
Abschalten: Actions → "Original-Updates holen" → "…" → "Disable workflow".

## Warum nicht nativ auf dem Mac?

- Das Spiel braucht **OpenGL 4.6 mit Bindless Textures**, macOS kann nur OpenGL 4.1 (ohne Compute Shader).
- PhysX 5, FMOD, Compressonator usw. liegen nur als fertige Windows-Bibliotheken (`.lib`/`.dll`) im Repo.
- Auch Windows in einer VM auf Apple Silicon (Parallels/VMware) liefert kein OpenGL 4.6 mit Bindless Textures.

Spielen geht also nur auf einem Windows-PC mit ordentlicher Grafikkarte (oder einem Cloud-Gaming-PC).
