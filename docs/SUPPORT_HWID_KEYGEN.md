# Draxo Client — Support: HWID & Lizenz-Grants

> **Nur für internen Support.** Diese Anleitung ist nicht für Endkunden bestimmt.

---

## 1. Was ist die HWID?

Die Draxo-HWID ist ein 32-stelliger Hex-String, der deine Maschine **eindeutig identifiziert**.  
Sie wird beim Injizieren der DLL automatisch berechnet und im LICENSE-Bereich des Menüs angezeigt.

**Berechnungsformel (deterministisch, kein WMI, kein COM):**

```
HWID = SHA-256( CPU_Brand + "|" + C_VolumeSerial + "|" + MachineGuid ) [erste 16 Bytes → 32 Hex-Zeichen]
```

| Quelle | API | Was es ist |
|--------|-----|------------|
| **CPU Brand** | `CPUID (0x80000002–0x80000004)` | CPU-Modellname (z. B. `12th Gen Intel(R) Core(TM) i5-12500H`) |
| **Volume Serial** | `GetVolumeInformationA("C:\\")` | Seriennummer des C:-Laufwerks (z. B. `E22A7B90`) |
| **MachineGuid** | Registry `HKLM\SOFTWARE\Microsoft\Cryptography` | Eindeutige Windows-Installations-ID (GUID) |

**Alle drei Quellen sind prozessunabhängig** — die HWID ist in PowerShell, CMD und javaw.exe **immer gleich**.

---

## 2. Wann ändert sich die HWID?

Der Grant ist **HWID-gebunden** (sofern er mit HWID ausgestellt wurde). Die HWID ändert sich, wenn **mindestens eine** der drei Quellen anders ist:

| Ereignis | HWID ändert sich? |
|----------|-------------------|
| CPU-Tausch | ✅ Ja — CPU Brand ist anders |
| Windows-Neuinstallation | ✅ Ja — neue MachineGuid |
| C:-Laufwerk formatiert | ✅ Ja — neue Volume Serial |
| Windows-Update / Treiber-Update | ❌ Nein |
| Minecraft-Version wechseln | ❌ Nein |
| GPU-Tausch / RAM-Tausch | ❌ Nein |
| Draxo neu installieren | ❌ Nein |

**Faustregel:** CPU-Tausch, Windows-Neuinstallation oder C:-Formatierung → neuer Grant nötig.

---

## 3. Woran erkennt der Kunde eine HWID-Änderung?

### Im Menü (CONFIG → LICENSE)

Seit dem HWID-Preview-Update sieht der Kunde **live**, ob sein Grant zur Maschine passt:

| Anzeige | Bedeutung |
|---------|-----------|
| 🟢 `Key expects: A1B2…` + ✅ Match | Grant passt — alles gut |
| 🔴 `Key expects: X9Y8…` + ⚠ Mismatch | **HWID hat sich geändert!** Neuer Grant nötig |
| ⚠ `Invalid key format` | Grant ist falsch geschrieben / beschädigt |

### Verhalten der DLL

- **Grant ist INVALID** → Alle Module bleiben **LOCKED** (kein Modul lässt sich aktivieren)
- **Grant ist EXPIRED** → Roter Banner, alle Module werden deaktiviert
- Das Menü selbst funktioniert immer (damit man den neuen Grant eingeben kann)

---

## 4. Kunden-Support: Schritt-für-Schritt

Wenn ein Kunde meldet: *"Mein Grant funktioniert nicht mehr"*:

### Schritt 1: HWID prüfen lassen

Bitte den Kunden:
1. DLL injizieren → Menü öffnen (`RSHIFT`/`INSERT`)
2. **CONFIG** Tab → nach unten scrollen zu **LICENSE**
3. Screenshot vom LICENSE-Bereich schicken

Dort steht:
- Die aktuelle HWID (z. B. `FB58633AE62CAD4C54FCBB74293D5E9F`)
- Ob der Grant als INVALID/EXPIRED/ACTIVE angezeigt wird
- Die Live-Grant-Vorschau (Match/Mismatch)

### Schritt 2: Ursache identifizieren

- **🔴 Mismatch** → HWID hat sich geändert (Hardware-Tausch / Windows neu installiert)
- **⚠ EXPIRED** → Grant ist abgelaufen (Standard: 24 h)
- **Ungültiges Format** → Grant falsch kopiert (Leerzeichen, Zeilenumbruch, alter `DRAXO-`-Key)

### Schritt 3: Neuen Grant ausstellen

Siehe Abschnitt 5.

---

## 5. Internes Support-Tool: Grant ausstellen

Es gibt keinen Offline-Keygen mehr. Signieren kann nur der Server (Discord-Bot) mit dem privaten Schlüssel in `DRAXO_SIGNING_KEY`. Alte `DRAXO-`-Keys werden abgelehnt.

### Voraussetzung

- Bot ist auf dem Server installiert und läuft
- `DRAXO_SIGNING_KEY` und `API_TOKEN` stehen in `/opt/draxo-bot/.env`
- `API_ENABLED=1`

### 5.1 Grant per Discord-Bot

Der Kunde führt im Discord-Server `/key hwid:<HWID>` aus (oder klickt **🔑 Key holen**). Der Bot schickt den Grant per DM. Die Laufzeit kommt aus `KEY_HOURS` (Standard 24 h), das Rate-Limit aus `KEY_MAX_PER_DAY`.

### 5.2 Grant per API ausstellen

Auf dem Bot-Server:

```bash
curl -s -X POST http://127.0.0.1:8787/api/v1/issue \
  -H "Authorization: Bearer <API_TOKEN>" \
  -H "Content-Type: application/json" \
  -d '{"discord_id":"1534959905104986314","hwid":"FB58633AE62CAD4C54FCBB74293D5E9F"}'
```

Antwort bei Erfolg: `"ok":true` und `"grant":"DRAXO3-…"`. Der Grant ist an die Discord-ID und die HWID gebunden und läuft nach `KEY_HOURS` ab. Rate-Limit (`KEY_MAX_PER_DAY`) beachten.

### 5.3 Grant an Kunden senden

Den Grant per DM/Support-Ticket schicken. Der Kunde trägt ihn im Launcher oder im Menü ein:

1. Launcher → Grant in das Lizenzfeld pasten → **Activate**
2. Oder Menü → **CONFIG** → **LICENSE** → Grant pasten → **Activate**
3. Modul-Liste wird automatisch entsperrt

---

## 6. HWID des Kunden herausfinden (wenn er keinen Screenshot schicken kann)

### Variante A: PowerShell (funktioniert immer)

```powershell
$cpu = (Get-ItemProperty "HKLM:\HARDWARE\DESCRIPTION\System\CentralProcessor\0" -Name ProcessorNameString).ProcessorNameString.Trim()
$volSer = (Get-Volume -DriveLetter C).FileSystemLabel  # oder: cmd /c "vol C:" → Seriennummer

# MachineGuid
$mg = (Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Cryptography" -Name MachineGuid).MachineGuid

# Kombiniert:
$comb = "$cpu|$volSer|$mg"

# SHA-256 → erste 16 Bytes als Hex
$sha = [System.Security.Cryptography.SHA256]::Create()
$hash = $sha.ComputeHash([System.Text.Encoding]::UTF8.GetBytes($comb))
$hwid = -join ($hash[0..15] | ForEach-Object { $_.ToString("X2") })
Write-Output "HWID: $hwid"
```

> ⚠️ **Wichtig:** Die PowerShell-Methode ist **nur als Fallback** gedacht. Die echte HWID steht **im Menü** und ist der einzig verlässliche Wert. PowerShell kann bei fehlenden Admin-Rechten oder leerer Volume-Serial andere Werte liefern.

### Variante B: Der Kunde liest sie aus der Config

Die DLL schreibt die HWID in `build/vanilla/Release/draxo_config.ini`:

```
License.hwid=FB58633AE62CAD4C54FCBB74293D5E9F
```

---

## 7. FAQ

### „Der Kunde hat einen Lifetime-Grant, aber nach Windows-Neuinstallation geht er nicht."

→ HWID hat sich geändert (neue MachineGuid). Einen neuen Grant für die neue HWID ausstellen. Einen unbefristeten Grant (`hours=0`) kann nur `draxo_bot.signing.Signer().issue(..., hours=0)` direkt auf dem Server erzeugen.

### „Ich will einem Tester einen 7-Tage-Grant geben."

`KEY_HOURS=168` in `/opt/draxo-bot/.env` setzen und den Dienst neu starten. Erlaubt sind 1 bis 720 Stunden (30 Tage).

### „Der Grant wird im Menü als INVALID angezeigt, obwohl er frisch ausgestellt wurde."

1. HWID im Menü mit der HWID vergleichen, für die der Grant ausgestellt wurde
2. Sind sie **unterschiedlich**? → Grant für die richtige HWID neu ausstellen
3. Sind sie **gleich**? → Grant auf Tippfehler prüfen (Leerzeichen, Zeilenumbrüche, Groß-/Kleinschreibung)
4. Beginnt der Grant mit `DRAXO3-`? Alte `DRAXO-`-Keys sind ungültig.

### „Kann ein Kunde die HWID fälschen?"

Nein. Die HWID-Berechnung läuft in der DLL (`auth.cpp`, `getHWID()`). Es gibt keinen User-seitigen Weg, die HWID zu manipulieren. Der Grant ist an `SHA-256(CPU-Modell + VolumeSerial + MachineGuid)` gebunden — alle drei Werte sind hardware- bzw. installationsseitig festgelegt.

---

## 8. Quick-Reference

| Aktion | Befehl / Ort |
|--------|-------------|
| **HWID anzeigen** | Launcher (📋 Copy) oder Menü → CONFIG → LICENSE |
| **Grant holen** | Discord `/key hwid:<HWID>` oder `POST /api/v1/issue` mit `API_TOKEN` |
| **Laufzeit ändern** | `KEY_HOURS` in `/opt/draxo-bot/.env` (1–720 Stunden) |
| **Grant-Validierung (Launcher)** | `launcher/license_signing.py` → `verify_grant()` |
| **Grant-Formatprüfung (C++)** | `src/core/auth.cpp` → `validateKey()` |
| **HWID-Berechnung (C++)** | `src/core/auth.cpp` → `getHWID()` |
| **Config-Datei** | `build/vanilla/Release/draxo_config.ini` |

---

> **Letzte Aktualisierung:** Dezember 2026
> **Nur für Draxo-Team.** Nicht an Endkunden weitergeben.
