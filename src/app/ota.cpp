// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Jan Althaus (JPPeterson-lab)
// Update ueber wettercube.de (Rueckfall GitHub): version.json pruefen, firmware.bin laden und in den freien Slot schreiben (esp_ota_*)
// Vor dem Umschalten wird die WetterCube-Signatur geprueft (fw_signatur.h); ohne gueltige Signatur bleibt die laufende Firmware.
#include "app_state.h"
#include "platform/HTTPClient.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "fw_signatur.h"
#include <ArduinoJson.h>

bool   updateVerfuegbar = false;
String updateNeueVersion;
String updateLetzterFehler;
volatile bool otaLaeuft = false;
static unsigned long s_letztePruefung = 0, s_intervall = UPDATE_CHECK_ERST;

// true, wenn Version a neuer ist als b. Vorabversionen ("0.1.0-alpha1", "1.0.0-beta1", "1.0.0-rc1") sind aelter als das Release ohne Zusatz
// und werden untereinander nach Name (alpha < beta < rc) und dann nach Nummer verglichen
bool versionNeuer(const String& a, const String& b) {
  int pa[3] = {0, 0, 0}, pb[3] = {0, 0, 0};
  sscanf(a.c_str(), "%d.%d.%d", &pa[0], &pa[1], &pa[2]);
  sscanf(b.c_str(), "%d.%d.%d", &pb[0], &pb[1], &pb[2]);
  for (int i = 0; i < 3; i++) if (pa[i] != pb[i]) return pa[i] > pb[i];
  const char* sa = strchr(a.c_str(), '-');
  const char* sb = strchr(b.c_str(), '-');
  if (!sa || !sb) return sb && !sa;
  sa++; sb++;
  size_t za = 0, zb = 0;
  while (sa[za] && !isdigit((unsigned char)sa[za])) za++;
  while (sb[zb] && !isdigit((unsigned char)sb[zb])) zb++;
  int c = strncmp(sa, sb, za < zb ? za : zb);
  if (c == 0 && za != zb) c = za > zb ? 1 : -1;
  if (c != 0) return c > 0;
  return atoi(sa + za) > atoi(sb + zb);
}

// ── Aenderungsliste ("Was ist neu?") ─────────────────────────────────────────
// Liegt neben version.json unter <version>/aenderungen.md (tools/firmware-hochladen.sh erzeugt sie aus der CHANGELOG.md). Das Next holt sie,
// wenn es eine neue Version findet, und zeigt sie in der Web-Oberflaeche (das Display ist dafuer zu klein); WetterCube Control fragt /aenderungen.
String updateAenderungen;           // aufbereiteter Text (leer = keine Liste)
String updateAenderungenMd;         // Markdown wie geladen
String updateAenderungenVersion;    // zu welcher Version die Liste gehoert

// Markdown des Changelogs als einfacher Text: Ueberschriften als eigene Zeile, Punkte mit "- ", ohne ** und `. Typografische Zeichen
// (Gedankenstrich, deutsche Anfuehrungszeichen, Auslassungspunkte, Pfeil) werden ASCII, weil nicht jede Schrift sie hat.
// Hoechstens max Bytes (an einer Zeilengrenze gekuerzt, dann "...").
String aenderungenAlsText(const String& md, size_t max) {
  String aus;
  int von = 0;
  while (von < (int)md.length()) {
    int bis = md.indexOf('\n', von);
    if (bis < 0) bis = md.length();
    String z = md.substring(von, bis);
    von = bis + 1;
    z.trim();
    if (z.isEmpty() || z.startsWith("## ") || z.startsWith("# ")) continue;
    String zeile;
    if (z.startsWith("### ")) zeile = String(aus.length() ? "\n" : "") + z.substring(4) + ":";
    else if (z.startsWith("- ") || z.startsWith("* ")) zeile = String("- ") + z.substring(2);
    else zeile = z;
    zeile.replace("**", ""); zeile.replace("`", "");
    zeile.replace("\xE2\x80\x93", "-"); zeile.replace("\xE2\x80\x94", "-"); zeile.replace("\xE2\x80\xA2", "-");      // – — •
    zeile.replace("\xE2\x80\x9E", "\""); zeile.replace("\xE2\x80\x9C", "\""); zeile.replace("\xE2\x80\x9D", "\"");  // „ “ ”
    zeile.replace("\xE2\x80\x9A", "'"); zeile.replace("\xE2\x80\x98", "'"); zeile.replace("\xE2\x80\x99", "'");       // ‚ ‘ ’
    zeile.replace("\xE2\x80\xA6", "..."); zeile.replace("\xE2\x86\x92", "->"); zeile.replace("\xC2\xA0", " ");          // … → geschuetztes Leerzeichen
    if (aus.length() + zeile.length() + 1 > max) { aus += "\n..."; break; }
    if (aus.length()) aus += "\n";
    aus += zeile;
  }
  return aus;
}

// Liste fuer eine Version vom Webspace holen (nur von dort, GitHub hat keine). Leer bei Fehler.
String holeAenderungen(const String& ver) {
  if (WiFi.status() != WL_CONNECTED || ver.isEmpty() || ver.length() > 30) return "";
  for (size_t i = 0; i < ver.length(); i++) { char c = ver[i]; if (!isalnum((unsigned char)c) && c != '.' && c != '-') return ""; }
  String url = OTA_VERSION_URL; url = url.substring(0, url.lastIndexOf('/') + 1) + ver + "/aenderungen.md";
  WiFiClientSecure sc;
  HTTPClient http;
  http.begin(sc, url);
  http.setTimeout(8000);
  String text;
  if (http.GET() == 200 && http.getSize() < 16384) text = http.getString();
  http.end();
  return text.length() < 16384 ? text : String("");
}

// Liste der neuen Version laden, wenn sie noch fehlt
void aenderungenLaden(const String& ver) {
  if (ver.isEmpty() || ver == updateAenderungenVersion) return;
  String md = holeAenderungen(ver);
  updateAenderungenMd = md;
  updateAenderungen = aenderungenAlsText(md, 2400);
  updateAenderungenVersion = ver;
  logDiag("[Update] Aenderungsliste %s: %s", ver.c_str(), md.length() ? "geladen" : "keine");
}

// Welche Quelle zuletzt geantwortet hat: 0 = Webspace (wettercube.de), 1 = GitHub (Rueckfall). Die Firmware kommt von derselben Quelle wie die Versionsangabe.
static int s_otaQuelle = 0;

bool otaPruefenJetzt() {
  s_letztePruefung = millis();
  if (WiFi.status() != WL_CONNECTED) return false;
  static const char* const URLS[2] = { OTA_VERSION_URL, OTA_VERSION_URL2 };
  bool ok = false;
  for (int q = 0; q < 2 && !ok; q++) {
    WiFiClientSecure sc;
    HTTPClient http;
    http.begin(sc, URLS[q]);
    http.setTimeout(10000);
    int code = http.GET();
    if (code == 200) {
      JsonDocument doc;
      if (deserializeJson(doc, http.getString()) == DeserializationError::Ok) {
        const char* v = doc["version"] | "";
        if (v[0]) {
          String latest(v);
          updateVerfuegbar = versionNeuer(latest, FIRMWARE_VERSION);
          updateNeueVersion = latest;
          s_otaQuelle = q;
          logDiag("[Update] Pruefung%s: installiert %s, verfuegbar %s", q ? " (GitHub, Webspace nicht erreichbar)" : "", FIRMWARE_VERSION, v);
          ok = true;
        }
      }
    } else { char e[80]; sc.lastError(e, sizeof(e)); logDiag("[Update] Pruefung: HTTP %d %s", code, e); }
    http.end();
  }
  if (ok && updateVerfuegbar) aenderungenLaden(updateNeueVersion);   // "Was ist neu?" fuer Web-Oberflaeche und Control
  s_intervall = ok ? (unsigned long)cfg.updateStd * 3600000UL : UPDATE_CHECK_RETRY;
  return ok;
}

void otaTick() {
  if (!cfg.autoUpdate || otaLaeuft || millis() - s_letztePruefung < s_intervall) return;
  otaPruefenJetzt();
}

static fw_sig_t s_sig;   // Signaturpruefung des laufenden Updates (statisch: nicht auf dem Stapel des Update-Tasks)

static void installierenTask(void*) {
  String fehler;
  const esp_partition_t* ziel = esp_ota_get_next_update_partition(nullptr);
  esp_ota_handle_t h = 0; bool offen = false;
  uint8_t* buf = (uint8_t*)heap_caps_malloc(4096, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  uiHinweis("Update wird geladen", "Das Gerät bitte nicht vom Strom trennen");
  uiFortschritt(0);
  WiFi.setSleep(false);
  const char* binUrl = s_otaQuelle ? OTA_BIN_URL2 : OTA_BIN_URL;
  logDiag("[OTA] Lade %s", binUrl);
  WiFiClientSecure sc; HTTPClient http;
  int contentLen = -1; size_t geschrieben = 0;
  if (!ziel) fehler = "Kein Platz für das Update vorhanden";
  else if (!buf) fehler = "Zu wenig Speicher";
  else if (!http.begin(sc, binUrl)) fehler = "Adresse ungültig";
  if (fehler.isEmpty()) {
    http.setTimeout(20000);
    int code = http.GETStream();
    contentLen = http.getSize();
    logDiag("[OTA] nach dem Verbindungsaufbau: freier Speicher %u, kleinster Wert %u, groesster Block %u", (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    if (code != 200) { char e[80]; sc.lastError(e, sizeof(e)); fehler = String("Server antwortet mit ") + String(code) + " " + e; }
    else if (contentLen > 0 && (size_t)contentLen > ziel->size) fehler = "Die Datei ist zu groß für den Update-Platz";
    else if (esp_ota_begin(ziel, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK) fehler = "Der Update-Platz lässt sich nicht beschreiben";
    else { offen = true; fw_sig_ende(&s_sig); fw_sig_start(&s_sig); }
  }
  unsigned long letzteDaten = millis(), letzterBericht = 0;
  while (fehler.isEmpty()) {
    int n = http.read(buf, 4096);
    if (n > 0) {
      letzteDaten = millis();
      if (esp_ota_write(h, buf, n) != ESP_OK) { fehler = "Schreibfehler im Flash"; break; }
      fw_sig_daten(&s_sig, buf, n);
      geschrieben += n;
      if (contentLen > 0) uiFortschritt((int)((uint64_t)geschrieben * 100 / contentLen));
      if (millis() - letzterBericht > 5000) { letzterBericht = millis(); printf("[OTA] %u von %d Bytes\n", (unsigned)geschrieben, contentLen); }
    } else if (n == 0) break;
    else if (millis() - letzteDaten > 20000) { fehler = "Die Verbindung ist abgebrochen"; break; }
    else delay(20);
  }
  if (buf) free(buf);
  http.end();
  if (fehler.isEmpty() && contentLen > 0 && geschrieben != (size_t)contentLen) fehler = "Die Datei ist unvollständig angekommen";
  if (offen) {
    int sig = fehler.isEmpty() ? fw_sig_pruefen(&s_sig) : FW_SIG_OK;   // Signatur vor esp_ota_end und dem Umschalten
    if (fehler.isEmpty() && sig != FW_SIG_OK) {
      fehler = fw_sig_text(sig);
      logDiag("[OTA] Signatur abgelehnt (%d) nach %u Bytes", sig, (unsigned)geschrieben);
    }
    if (fehler.isEmpty()) {
      logDiag("[OTA] Signatur in Ordnung");
      esp_err_t e = esp_ota_end(h);
      if (e != ESP_OK) fehler = e == ESP_ERR_OTA_VALIDATE_FAILED ? "Die Firmware-Datei ist beschädigt" : "Abschluss fehlgeschlagen";
      else if (esp_ota_set_boot_partition(ziel) != ESP_OK) fehler = "Startpartition lässt sich nicht setzen";
    } else { fw_sig_ende(&s_sig); esp_ota_abort(h); }
  }
  if (fehler.isEmpty()) {
    logDiag("[OTA] %u Bytes geschrieben, Neustart", (unsigned)geschrieben);
    uiFortschritt(100); uiHinweis("Update installiert", "Das Gerät startet neu ...");
    delay(1500); ESP.restart();
  }
  logDiag("[OTA] Fehler: %s", fehler.c_str());
  if (s_otaQuelle == 0 && fehler.startsWith("Server antwortet mit")) {   // Webspace antwortet nicht: ein zweiter Versuch ueber GitHub
    s_otaQuelle = 1;
    logDiag("[OTA] Webspace antwortet nicht, neuer Versuch ueber GitHub");
    otaLaeuft = false; otaInstallierenStarten();
    vTaskDelete(nullptr);
    return;
  }
  updateLetzterFehler = fehler;
  WiFi.setSleep(false);
  uiHinweis("Update fehlgeschlagen", fehler.c_str());
  delay(6000);
  uiHauptseite();
  otaLaeuft = false;
  vTaskDelete(nullptr);
}

bool otaInstallierenStarten() {
  if (otaLaeuft || WiFi.status() != WL_CONNECTED) return false;
  otaLaeuft = true; updateLetzterFehler = "";
  xTaskCreatePinnedToCore(installierenTask, "ota", 8192, nullptr, 3, nullptr, 0);
  return true;
}
