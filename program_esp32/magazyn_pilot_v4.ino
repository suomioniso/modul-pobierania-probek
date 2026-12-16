/*
 * MODUŁ POBIERANIA PRÓBEK – pilot: ESP32 + wyświetlacz z Endera 3 Pro (LCD12864, ST7920)
 * -------------------------------------------------------------------------------------
 * Wersja 4 – do pracy z magazyn_robot_v4_2.ino (magazyn + oś Z + świder).
 *
 * OBSŁUGA
 *   Obrót pokrętła          -> wybór polecenia w menu
 *   Klik                    -> wykonanie wybranego polecenia (domyślnie "Pobierz probke")
 *   Klik w czasie ruchu     -> STOP wszystkiego (zatrzymanie awaryjne)
 *   Przytrzymanie (>0,8 s)  -> bazowanie całości (oś Z, potem magazyn)
 *   Menu: Pobierz probke (cały cykl automatycznie) / Nastepny kubek / Bazowanie
 *
 * Biblioteki: U8g2 (olikraus)
 * Płytka:     ESP32 Dev Module (rdzeń Arduino-ESP32 2.x lub 3.x)
 *
 * POŁĄCZENIA (jak na schemacie KiCad, arkusz "Pilot"):
 *   EXP3  sygnał                 ESP32
 *   1     brzęczyk               GPIO26
 *   2     przycisk enkodera      GPIO25
 *   3     enkoder A (EN1)        GPIO32
 *   4     reset/kill             nie podłączać
 *   5     enkoder B (EN2)        GPIO33
 *   6     LCD SCK  (ST7920 E)    GPIO18
 *   7     LCD CS   (ST7920 RS)   GPIO5
 *   8     LCD DATA (ST7920 R/W)  GPIO23
 *   9     GND                    GND
 *   10    +5 V                   +5 V przez diodę (ok. 4,3 V na wyświetlaczu)
 *   ESP32 zasilany z powerbanku przez VIN (nie łączyć jednocześnie z USB komputera).
 *
 *   Kanały enkodera są w kodzie zamienione (A = 33, B = 32), żeby kierunek
 *   obrotu zgadzał się z ruchem w menu – tak jak w poprzedniej wersji.
 */

#include <WiFi.h>
#include <esp_now.h>
#include <U8g2lib.h>

// ======================= PINY =======================
const int PIN_BUZ   = 26;
const int PIN_BTN   = 25;
const int PIN_ENC_A = 33;   // zamienione z B: kierunek
const int PIN_ENC_B = 32;
const int PIN_LCD_SCK = 18, PIN_LCD_CS = 5, PIN_LCD_DATA = 23;
const int KROKI_NA_ZAPADKE = 4;   // impulsy enkodera na jedną zapadkę (Ender 3: 4)

U8G2_ST7920_128X64_F_SW_SPI lcd(U8G2_R0, PIN_LCD_SCK, PIN_LCD_DATA, PIN_LCD_CS, U8X8_PIN_NONE);

// ======================= PROTOKÓŁ (zgodny z robotem v4) =======================
const uint32_t MAGIC_KOMENDA = 0x4D41474B;   // "MAGK"
const uint32_t MAGIC_STATUS  = 0x4D414753;   // "MAGS"

enum TypKomendy : uint8_t { CMD_NASTEPNY = 1, CMD_BAZUJ = 2, CMD_IDZ_DO = 3, CMD_CYKL = 4, CMD_STOP = 5 };
enum Stan : uint8_t { ST_NIEBAZOWANY = 0, ST_GOTOWY = 1, ST_RUCH = 2, ST_BAZOWANIE = 3, ST_BLAD = 4,
                      ST_CYKL = 5, ST_PELNY = 6 };

struct __attribute__((packed)) Komenda { uint32_t magic; uint8_t typ; uint8_t arg; };
struct __attribute__((packed)) Status  { uint32_t magic; uint8_t pozycja; uint8_t stan; };

uint8_t ADRES_BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// ======================= ZMIENNE =======================
volatile uint8_t  rPozycja = 0;
volatile uint8_t  rStan = ST_NIEBAZOWANY;
volatile uint32_t tOstatniegoStatusu = 0;
uint8_t poprzedniStan = 255;

const uint32_t DLUGIE_WCISNIECIE = 800;    // ms
bool     dlugieWyslane = false;
uint32_t tWcisniecia = 0;
uint32_t tOdswiezenia = 0;
const char* komunikat = "";
uint32_t tKomunikatu = 0;

// menu
enum Pozycja { M_CYKL = 0, M_NASTEPNY = 1, M_BAZUJ = 2, M_LICZBA = 3 };
const char* MENU[M_LICZBA] = { "Pobierz probke", "Nastepny kubek", "Bazowanie" };
int wybor = M_CYKL;
uint32_t tRuchuMenu = 0;
const uint32_t POWROT_MENU = 10000;        // po 10 s bez ruchu pokrętła wraca do "Pobierz probke"

// enkoder (dekodowanie kwadraturowe w przerwaniu)
volatile int32_t impulsy = 0;
volatile uint8_t stanAB = 0;
int32_t impulsyPoprz = 0;

// ======================= ESP-NOW =======================
void obsluzOdbior(const uint8_t* dane, int dl) {
  if (dl != sizeof(Status)) return;
  Status s; memcpy(&s, dane, sizeof(s));
  if (s.magic != MAGIC_STATUS) return;
  rPozycja = s.pozycja;
  rStan = s.stan;
  tOstatniegoStatusu = millis();
}

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t* info, const uint8_t* dane, int dl) { obsluzOdbior(dane, dl); }
#else
void onRecv(const uint8_t* mac, const uint8_t* dane, int dl) { obsluzOdbior(dane, dl); }
#endif

void wyslij(uint8_t typ, uint8_t arg = 0) {
  Komenda k = { MAGIC_KOMENDA, typ, arg };
  esp_now_send(ADRES_BROADCAST, (uint8_t*)&k, sizeof(k));
  tone(PIN_BUZ, 2500, 25);
}

bool polaczony() { return millis() - tOstatniegoStatusu < 1000; }
bool wRuchu(uint8_t s) { return s == ST_RUCH || s == ST_BAZOWANIE || s == ST_CYKL; }
void pokaz(const char* tekst) { komunikat = tekst; tKomunikatu = millis(); }

// ======================= ENKODER =======================
void IRAM_ATTR przerwanieEnkodera() {
  // tablica przejść Graya: +1 / -1 / 0 (niedozwolone przejście = drgania)
  static const int8_t TAB[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};
  uint8_t ab = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
  stanAB = ((stanAB << 2) | ab) & 0x0F;
  impulsy += TAB[stanAB];
}

void obsluzEnkoder() {
  int32_t teraz = impulsy / KROKI_NA_ZAPADKE;
  int32_t d = teraz - impulsyPoprz;
  if (d == 0) return;
  impulsyPoprz = teraz;
  wybor = ((wybor + d) % M_LICZBA + M_LICZBA) % M_LICZBA;
  tRuchuMenu = millis();
  tone(PIN_BUZ, 4000, 5);
}

// ======================= PRZYCISK =======================
void wykonajWybor() {
  if (!polaczony())              { pokaz("Brak polaczenia!"); return; }
  if (wRuchu(rStan))             { wyslij(CMD_STOP); pokaz("STOP!"); return; }   // klik w ruchu = stop

  switch (wybor) {
    case M_BAZUJ:
      wyslij(CMD_BAZUJ); pokaz("Bazowanie...");
      return;
    case M_CYKL:
      if (rStan == ST_NIEBAZOWANY || rStan == ST_BLAD) { pokaz("Najpierw bazowanie"); return; }
      if (rStan == ST_PELNY)                            { pokaz("Magazyn pelny!");     return; }
      wyslij(CMD_CYKL); pokaz("Pobieranie probki...");
      return;
    case M_NASTEPNY:
      if (rStan == ST_NIEBAZOWANY || rStan == ST_BLAD) { pokaz("Najpierw bazowanie"); return; }
      wyslij(CMD_NASTEPNY); pokaz("Nastepny kubek");
      return;
  }
}

void obsluzPrzycisk() {
  static bool poprzedni = false, stabilny = false;
  static uint32_t tZmiany = 0;

  bool surowy = (digitalRead(PIN_BTN) == LOW);
  if (surowy != poprzedni) { poprzedni = surowy; tZmiany = millis(); }
  if (millis() - tZmiany < 20) return;                 // eliminacja drgań styku

  if (surowy == stabilny) {
    // przytrzymanie: bazowanie, wysłane raz jeszcze w trakcie trzymania
    if (stabilny && !dlugieWyslane && millis() - tWcisniecia > DLUGIE_WCISNIECIE) {
      dlugieWyslane = true;
      if (!polaczony())        pokaz("Brak polaczenia!");
      else if (wRuchu(rStan))  { wyslij(CMD_STOP); pokaz("STOP!"); }
      else                     { wyslij(CMD_BAZUJ); pokaz("Bazowanie..."); }
    }
    return;
  }
  stabilny = surowy;

  if (stabilny) {                                      // wciśnięcie
    tWcisniecia = millis();
    dlugieWyslane = false;
    // w ruchu STOP od razu przy wciśnięciu, bez czekania na puszczenie
    if (polaczony() && wRuchu(rStan)) { wyslij(CMD_STOP); pokaz("STOP!"); dlugieWyslane = true; }
  } else if (!dlugieWyslane) {                         // puszczenie po krótkim kliknięciu
    wykonajWybor();
  }
}

// ======================= SYGNAŁY DŹWIĘKOWE =======================
void obsluzZmianeStanu() {
  uint8_t s = polaczony() ? rStan : 255;
  if (s == poprzedniStan) return;
  if (poprzedniStan == ST_CYKL && s == ST_GOTOWY) { tone(PIN_BUZ, 3000, 150); pokaz("Probka pobrana"); }
  if (poprzedniStan == ST_CYKL && s == ST_PELNY)  { tone(PIN_BUZ, 3000, 150); pokaz("Probka pobrana, pelny"); }
  if (s == ST_BLAD)                               { tone(PIN_BUZ, 800, 600);  pokaz("BLAD - zobacz robota"); }
  poprzedniStan = s;
}

// ======================= EKRAN =======================
const char* nazwaStanu(uint8_t s) {
  switch (s) {
    case ST_NIEBAZOWANY: return "NIEBAZOWANY";
    case ST_GOTOWY:      return "GOTOWY";
    case ST_RUCH:        return "RUCH";
    case ST_BAZOWANIE:   return "BAZOWANIE";
    case ST_BLAD:        return "BLAD";
    case ST_CYKL:        return "POBIERANIE";
    case ST_PELNY:       return "PELNY";
  }
  return "?";
}

void rysuj() {
  char bufor[28];
  lcd.clearBuffer();

  // nagłówek
  lcd.setFont(u8g2_font_6x10_tf);
  lcd.drawStr(0, 9, "PROBKI GLEBY");
  lcd.drawStr(98, 9, polaczony() ? "[OK]" : "[--]");
  lcd.drawHLine(0, 12, 128);

  // pozycja magazynu i stan
  bool znana = polaczony() && rStan != ST_NIEBAZOWANY && rStan != ST_BLAD;
  if (znana) {
    lcd.setFont(u8g2_font_logisoso16_tn);
    snprintf(bufor, sizeof(bufor), "%d", rPozycja);
    lcd.drawStr(0, 32, bufor);
    lcd.setFont(u8g2_font_6x10_tf);
    lcd.drawStr(14, 23, rPozycja == 0 ? "puste pole" : "kubeczek");
    lcd.drawStr(14, 33, "pod swidrem");
  } else {
    lcd.setFont(u8g2_font_6x10_tf);
    lcd.drawStr(0, 28, polaczony() ? "Pozycja nieznana" : "Szukam robota...");
  }
  snprintf(bufor, sizeof(bufor), "Stan: %s", polaczony() ? nazwaStanu(rStan) : "-");
  lcd.drawStr(0, 44, bufor);
  lcd.drawHLine(0, 47, 128);

  // dolny wiersz: komunikat albo menu
  if (millis() - tKomunikatu < 1500) {
    lcd.drawStr(0, 60, komunikat);
  } else if (polaczony() && wRuchu(rStan)) {
    lcd.drawBox(0, 50, 128, 14);
    lcd.setDrawColor(0);
    lcd.drawStr(4, 60, "Klik = STOP");
    lcd.setDrawColor(1);
  } else {
    lcd.drawStr(0, 60, ">");
    lcd.drawStr(8, 60, MENU[wybor]);
    snprintf(bufor, sizeof(bufor), "%d/%d", wybor + 1, M_LICZBA);
    lcd.drawStr(104, 60, bufor);
  }

  lcd.sendBuffer();
}

// ======================= SETUP / LOOP =======================
void setup() {
  Serial.begin(115200);
  pinMode(PIN_BTN,   INPUT_PULLUP);
  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  stanAB = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), przerwanieEnkodera, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), przerwanieEnkodera, CHANGE);

  lcd.begin();

  WiFi.mode(WIFI_STA);
  if (esp_now_init() != ESP_OK) { Serial.println("ESP-NOW: blad inicjalizacji"); }
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, ADRES_BROADCAST, 6);
  peer.channel = 0;
  peer.encrypt = false;
  esp_now_add_peer(&peer);
  esp_now_register_recv_cb(onRecv);
}

void loop() {
  obsluzPrzycisk();
  obsluzEnkoder();
  obsluzZmianeStanu();
  if (wybor != M_CYKL && millis() - tRuchuMenu > POWROT_MENU) wybor = M_CYKL;
  if (millis() - tOdswiezenia > 100) {
    tOdswiezenia = millis();
    rysuj();
  }
}
