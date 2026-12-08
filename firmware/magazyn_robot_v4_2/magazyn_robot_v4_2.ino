/*
 * MAGAZYN PRÓBEK + OŚ Z + ŚWIDER – ESP32 na robocie (odbiornik)
 * ---------------------------------------------------------------
 * Wersja 4.2 (poprawka 12.2026): pomiar prądu świdra wyłączony (POMIAR_PRADU = false) – w prototypie wyjścia
 *   R_IS/L_IS mostka BTS7960 nie są podłączone; funkcja zostaje do późniejszego użycia.
 * Wersja 4.2: kalibracja poziomu gruntu (półka modułu ok. 110 mm nad podłożem, bez przedłużki świdra).
 *   Wysokość gruntu nie jest już stałą w programie: ustawia się ją poleceniem 'g'
 *   (głowicę zjeżdża się ręcznie, aż ostrze dotknie ziemi) i zapisuje w pamięci flash ESP32.
 *   Po zmianie podłoża lub wysokości platformy wystarczy powtórzyć kalibrację – bez wgrywania programu.
 * Wersja 4.1: silnik świdra = motoreduktor Chihai 24 V, 23 obr/min, i = 515 (moment znam. 4,9 Nm,
 *   dopuszczalny przekładni 5,9 Nm) + pomiar prądu BTS7960 chroniący przekładnię.
 * Wersja 4: do magazynu rewolwerowego (v3) dodano oś Z (NEMA17 + śruba Tr8x2),
 * dwie krańcówki osi Z, silnik świdra (mostek BTS7960)
 * i automatyczny cykl poboru uruchamiany jednym poleceniem.
 * 04.12: silnik wibracyjny usunięty – zrzut samymi impulsami obrotów świdra (GPIO23 wolny).
 *
 * CYKL POBORU (c / pilot): puste pole pod świdrem -> włączenie obrotów -> szybki zjazd do 5 mm nad grunt
 *   -> wwiercanie posuwem 0,6 mm/s na 100 mm -> wyłączenie obrotów na dnie -> wyjazd do góry
 *   -> obrót magazynu do pustego kubeczka -> delikatny zjazd nad kubeczek (VZ_ZRZUT)
 *   -> zrzut: ZRZUT_IMPULSY impulsów obrotów do przodu -> wyjazd do góry -> powrót pustego pola.
 *
 * Biblioteki: AccelStepper (Mike McCauley)
 * Płytka:     ESP32 Dev Module (rdzeń Arduino-ESP32 2.x lub 3.x)
 *
 * POŁĄCZENIA
 *   Zasilanie silników: akumulator 24 V. ESP32 z przetwornicy 5 V (VIN).
 *   Masy akumulatora, przetwornicy, sterowników i ESP32 MUSZĄ być wspólne.
 *
 *   A4988 – MAGAZYN               A4988 – OŚ Z
 *     STEP -- GPIO26                STEP -- GPIO18
 *     DIR  -- GPIO27                DIR  -- GPIO19
 *     EN   -- GPIO25                EN   -- GPIO21
 *   Oba: VMOT +24 V (100 µF przy sterowniku), VDD 3V3, MS1..MS3 -> VDD (1/16),
 *        RESET <-> SLEEP zmostkowane. Prąd ustaw potencjometrem (Vref) pod silnik.
 *
 *   Krańcówki (jeden styk -> GND, drugi -> pin, wewnętrzny pull-up) – piny jak na schemacie KiCad:
 *     magazyn  -- GPIO33   styk NC (MAG_KRANC_NC = true)
 *     Z górna  -- GPIO32   styk NC (Z_KRANC_NC = true), bazowanie osi Z
 *     Z dolna  -- GPIO13   styk NC, krańcówka bezpieczeństwa
 *   Przy NC zerwany przewód wygląda jak wciśnięta krańcówka, więc ruch się zatrzyma.
 *
 *   BTS7960 (silnik świdra)
 *     RPWM -- GPIO16 (obroty do przodu = wiercenie)
 *     LPWM -- GPIO17 (obroty wstecz = zrzut)
 *     R_EN i L_EN razem -- GPIO22
 *     VCC -- 3V3 ESP32, GND -- GND, B+ -- 24 V przez bezpiecznik F1, B- -- GND, M+/M- -- silnik
 *     R_IS, L_IS -- w prototypie niepodłączone (POMIAR_PRADU = false).
 *     Do późniejszego użycia: R_IS -- 10 kΩ -- GPIO34, L_IS -- 10 kΩ -- GPIO35 (po 100 nF do GND).
 *     GPIO34/35 to wejścia ADC1 – działają razem z Wi-Fi/ESP-NOW (ADC2 nie działa).
 *     Rezystor 10 kΩ chroni ESP32, gdy BTS7960 przy awarii podniesie IS powyżej 3,3 V.
 *
 *   Nie odłączaj silników przy włączonym zasilaniu – to uszkadza A4988.
 *
 * WSPÓŁRZĘDNA OSI Z
 *   z = 0 mm w punkcie zadziałania GÓRNEJ krańcówki, wartości dodatnie W DÓŁ
 *   (z = głębokość zjazdu głowicy). Przykład: z = 2 – głowica tuż pod krańcówką.
 *
 * POLECENIA Z SERIAL MONITORA (115200)
 *   h – bazowanie całości (najpierw oś Z, potem magazyn)
 *   c – cykl poboru                s – STOP wszystkiego
 *   n – następny sektor magazynu   k – stan krańcówek
 *   u / d – oś Z 10 mm w górę / w dół   U / D – 1 mm
 *   w – test świdra (2 s do przodu)   W – test świdra wstecz (2 s)
 *   Z – test zrzutu impulsowego (ZRZUT_IMPULSY impulsów)
 *   r – licznik kubków od nowa (po opróżnieniu magazynu)   i – prąd świdra (gdy POMIAR_PRADU)
 *   .  :  – dosuwanie magazynu o 20 / 200 mikrokroków (kalibracja HOME_OFFSET)
 *   g – zapisz obecne z jako poziom gruntu (ostrze dotyka ziemi)
 *   G – przywróć domyślny poziom gruntu   p – parametry cyklu
 *
 * KALIBRACJA GRUNTU (po zmianie podłoża lub wysokości platformy)
 *   1. h – bazowanie (puste pole magazynu pod świdrem).
 *   2. d / D – zjeżdżaj głowicą, aż ostrze świdra dotknie powierzchni ziemi.
 *   3. g – zapis. Program sprawdza, czy grunt + głębokość poboru mieszczą się w skoku osi Z.
 *   Zasięg: grunt może być najwyżej ok. Z_SKOK_MM - Z_GLEBOKOSC pod górną krańcówką;
 *   przy dalszym gruncie potrzebna przedłużka świdra i większy skok osi Z.
 */

#include <WiFi.h>
#include <esp_now.h>
#include <AccelStepper.h>
#include <Preferences.h>

// ======================= PINY =======================
const int PIN_STEP  = 26;     // magazyn
const int PIN_DIR   = 27;
const int PIN_EN    = 25;
const int PIN_KRANC = 33;

const int PIN_Z_STEP = 18;    // oś Z
const int PIN_Z_DIR  = 19;
const int PIN_Z_EN   = 21;
const int PIN_Z_GORA = 32;
const int PIN_Z_DOL  = 13;

const int PIN_RPWM   = 16;    // BTS7960
const int PIN_LPWM   = 17;
const int PIN_BTS_EN = 22;
const int PIN_R_IS   = 34;    // prąd BTS7960, półmostek R (wiercenie)
const int PIN_L_IS   = 35;    // prąd BTS7960, półmostek L (zrzut)

const bool MAG_KRANC_NC = true;   // mikrostyk magazynu: styk NC
const bool Z_KRANC_NC   = true;   // krańcówki osi Z: styk NC (jak na schemacie)

// ======================= MAGAZYN =======================
const float KROKI_SILNIKA  = 200.0;
const float MIKROKROK      = 16.0;
const float PRZELOZENIE    = 72.0 / 24.0;     // koło magazynu / zębnik silnika
const float KROKI_NA_OBROT = KROKI_SILNIKA * MIKROKROK * PRZELOZENIE;   // 9600
const int   SEKTORY        = 6;               // sektor 0 = puste pole, 1..5 = kubeczki
const long  HOME_OFFSET    = 0;               // wyznacz poleceniami '.' i ':'
const bool  BAZOWANIE_BEZ_KRANCOWKI = false;  // tylko do testów bez krańcówki magazynu
const bool  ODWROC_KIERUNEK = false;

const float V_MAX = 1600;     // mikrokroki/s
const float A_MAX = 2500;     // mikrokroki/s^2
const float V_BAZ = 800;
const float V_JOG = 300;

// ======================= OŚ Z =======================
const float Z_KROKI_NA_MM = 200.0 * 16.0 / 2.0;   // Tr8x2, 1/16 -> 1600 mikrokroków/mm
const bool  ODWROC_Z      = false;  // zmień, jeśli przy "d" głowica jedzie w górę

const float Z_SKOK_MM   = 300.0;    // użyteczny skok (z modelu CAD) – sprawdzić na prototypie
const float Z_BEZP      = 2.0;      // pozycja bezpieczna: świder nad kubeczkami, magazyn może się obracać
const float Z_ZRZUT     = 5.0;      // pozycja zrzutu urobku do kubeczka
const float Z_GLEBOKOSC = 100.0;    // głębokość poboru
const float Z_GRUNT_DOMYSLNY = 150.0;  // używany tylko do pierwszej kalibracji poleceniem 'g'
const float Z_GRUNT_MIN = Z_ZRZUT + 20.0;   // grunt musi być wyraźnie poniżej magazynu
const float Z_PODEJSCIE = 5.0;      // mm nad gruntem kończy się szybki zjazd (tolerancja nierówności ziemi)
float zGrunt = Z_GRUNT_DOMYSLNY;    // z, przy którym ostrze dotyka gruntu – z pamięci flash
bool  zGruntSkalibrowany = false;   // cykl startuje dopiero po kalibracji 'g'
Preferences pamiec;

const float VZ_SZYBKO = 5.0;        // mm/s – przejazdy w powietrzu
const float VZ_POSUW  = 0.6;        // mm/s – posuw przy wierceniu: ok. 2 mm/obr przy 18 obr/min (posuw mm/obr = VZ_POSUW*60/obroty)
const float VZ_BAZ    = 3.0;        // mm/s – szukanie górnej krańcówki
const float AZ        = 20.0;       // mm/s^2

// ======================= ŚWIDER =======================
const int  PWM_WIERCENIE = 255;     // silnik 24 V zasilany 24 V – pełne wypełnienie
const int  PWM_ZRZUT     = 255;
const int  PWM_RAMPA     = 6;       // przyrost wypełnienia co 10 ms (łagodny rozruch, 255/6 x 10 ms = ok. 0,4 s)
const uint32_t T_ROZPED   = 500;    // ms – rozpędzenie świdra przed zjazdem
const uint32_t T_DNO      = 300;    // ms – pauza na dnie po zatrzymaniu obrotów, przed wyjazdem w górę
const uint32_t T_ZRZUT    = 7000;   // ms – zrzut ciągłym obrotem wstecznym (gdy ZRZUT_PULSY = false)
// Zrzut impulsowy (próby 4.12: ciągły obrót wsteczny nie zrzuca ziemi, szarpanie zatrzymaniem/startem – tak)
const bool ZRZUT_PULSY      = true;  // true: impulsy start/stop, false: ciągły obrót wsteczny
const int  ZRZUT_KIER       = 1;     // +1 impulsy do przodu (test 4.12: działa), -1 wstecz, 2 naprzemiennie
const int  ZRZUT_IMPULSY    = 3;     // liczba impulsów (test 4.12: 2–3 impulsy do przodu opróżniają świder)
const uint32_t ZRZUT_T_WL   = 250;   // ms – czas włączenia w impulsie (pełne PWM, bez rampy)
const uint32_t ZRZUT_T_WYL  = 150;   // ms – przerwa między impulsami (min. 100 ms przy zmianie kierunku)
const float VZ_ZRZUT        = 2.0;   // mm/s – delikatny zjazd nad kubeczek przed zrzutem

// ======================= POMIAR PRĄDU ŚWIDRA (BTS7960) =======================
// I = U_IS * A_NA_V. Moduł BTS7960 (IBT-2): IS = I/8500 przez 1 kΩ -> ok. 8,5 A/V. SKALIBROWAĆ amperomierzem.
// W prototypie wyjścia R_IS/L_IS NIE są podłączone -> pomiar i ochrona prądowa wyłączone.
// Po podłączeniu (przez 10 kΩ do GPIO34/35) ustawić true i skalibrować A_NA_V.
const bool  POMIAR_PRADU = false;
const float A_NA_V       = 8.5;
const float I_MAX        = 3.0;     // A – ok. 60 kgf·cm, dopuszczalny moment przekładni (znam. 2,6 A = 50 kgf·cm)
const uint32_t T_PRZECIAZ = 300;    // ms – tyle prąd musi przekraczać I_MAX, żeby zatrzymać
const uint32_t T_ROZRUCH  = 500;    // ms po starcie / zmianie kierunku – ignoruj prąd rozruchowy

// ======================= PROTOKÓŁ (zgodny z pilotem) =======================
const uint32_t MAGIC_KOMENDA = 0x4D41474B;   // "MAGK"
const uint32_t MAGIC_STATUS  = 0x4D414753;   // "MAGS"

enum TypKomendy : uint8_t { CMD_NASTEPNY = 1, CMD_BAZUJ = 2, CMD_IDZ_DO = 3, CMD_CYKL = 4, CMD_STOP = 5 };
enum Stan : uint8_t { ST_NIEBAZOWANY = 0, ST_GOTOWY = 1, ST_RUCH = 2, ST_BAZOWANIE = 3, ST_BLAD = 4,
                      ST_CYKL = 5, ST_PELNY = 6 };

struct __attribute__((packed)) Komenda { uint32_t magic; uint8_t typ; uint8_t arg; };
struct __attribute__((packed)) Status  { uint32_t magic; uint8_t pozycja; uint8_t stan; };

uint8_t ADRES_BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// ======================= ZMIENNE =======================
AccelStepper silnik (AccelStepper::DRIVER, PIN_STEP,   PIN_DIR);
AccelStepper zSilnik(AccelStepper::DRIVER, PIN_Z_STEP, PIN_Z_DIR);

// magazyn
enum Faza { F_STOP, F_RUCH, F_BAZ_ZJAZD, F_BAZ_SZUKANIE, F_BAZ_OFFSET };
Faza faza = F_STOP;
Stan stan = ST_NIEBAZOWANY;          // stan magazynu
long sektorAbs = 0;
long startBazowania = 0;

// oś Z
enum ZFaza { ZF_STOP, ZF_RUCH, ZF_BAZ_ZJAZD, ZF_BAZ_SZUKANIE };
ZFaza zFaza = ZF_STOP;
bool  zBazowana = false;
long  zStartBaz = 0;
bool  bazujMagazynPoZ = false;       // pełne bazowanie: po osi Z bazuj magazyn

// świder
int swiderKier = 0, swiderCel = 0, swiderAkt = 0;   // kier: 1 przód, -1 wstecz, 0 stop
int swiderKierAkt = 0;                               // kierunek faktycznie podany na mostek
uint32_t tRampa = 0;
// zrzut impulsowy
bool pulsyAktywne = false; int pulsyKier = 1, pulsNr = 0; bool pulsWl = false; uint32_t tPulsu = 0;

// cykl poboru
enum KrokCyklu { CK_BRAK, CK_Z_GORA, CK_MAG_PUSTE, CK_ROZPED, CK_ZJAZD, CK_WIERCENIE, CK_DNO,
                 CK_WYJAZD, CK_MAG_KUBEK, CK_ZJAZD_ZRZUT, CK_ZRZUT, CK_WYJAZD_ZRZUT, CK_MAG_POWROT };
KrokCyklu krok = CK_BRAK;
uint32_t tKroku = 0;
int nastepnyKubek = 1;               // 1..5; 6 = magazyn pełny
bool bladAktywny = false;

volatile bool    nowaKomenda = false;
volatile uint8_t komendaTyp = 0;
volatile uint8_t komendaArg = 0;
uint32_t ostatniStatus = 0;

// ======================= KRAŃCÓWKI (z eliminacją drgań) =======================
struct Krancowka {
  int pin; bool nc; bool stabilny, poprzedni; uint32_t tZmiany;
  bool odczyt() {
    bool surowy = (digitalRead(pin) == (nc ? HIGH : LOW));
    if (surowy != poprzedni) { poprzedni = surowy; tZmiany = millis(); }
    if (millis() - tZmiany >= 3) stabilny = surowy;
    return stabilny;
  }
};
Krancowka krMag  = {PIN_KRANC,  MAG_KRANC_NC, false, false, 0};
Krancowka krGora = {PIN_Z_GORA, Z_KRANC_NC,   false, false, 0};
Krancowka krDol  = {PIN_Z_DOL,  Z_KRANC_NC,   false, false, 0};

// ======================= POMOCNICZE =======================
int pozycja() { return (int)(((sektorAbs % SEKTORY) + SEKTORY) % SEKTORY); }
long krokiDlaSektora(long k) { return lround((double)k * KROKI_NA_OBROT / SEKTORY); }

float zPozycja() { return zSilnik.currentPosition() / Z_KROKI_NA_MM; }
float zCel()     { return zSilnik.targetPosition()  / Z_KROKI_NA_MM; }
bool  zStoi()    { return zFaza == ZF_STOP; }
bool  zBezpieczna() { return zBazowana && zStoi() && zPozycja() <= Z_BEZP + 0.5; }
bool  magStoi()  { return faza == F_STOP && stan == ST_GOTOWY; }

Stan stanZbiorczy() {
  if (bladAktywny) return ST_BLAD;
  if (krok != CK_BRAK) return ST_CYKL;
  if (zFaza == ZF_BAZ_ZJAZD || zFaza == ZF_BAZ_SZUKANIE || bazujMagazynPoZ) return ST_BAZOWANIE;
  if (stan == ST_GOTOWY && !zBazowana) return ST_NIEBAZOWANY;
  if (stan == ST_GOTOWY && zFaza == ZF_RUCH) return ST_RUCH;
  if (stan == ST_GOTOWY && nastepnyKubek > SEKTORY - 1) return ST_PELNY;
  return stan;
}

void wyslijStatus() {
  Status s = { MAGIC_STATUS, (uint8_t)pozycja(), (uint8_t)stanZbiorczy() };
  esp_now_send(ADRES_BROADCAST, (uint8_t*)&s, sizeof(s));
}

// ======================= ŚWIDER =======================
void swider(int kier, int pwm) {     // ustawia cel; rampa w obsluzSwider()
  swiderKier = kier;
  swiderCel  = (kier == 0) ? 0 : constrain(pwm, 0, 255);
}

void obsluzSwider() {
  if (millis() - tRampa < 10) return;
  tRampa = millis();
  // zmiana kierunku zawsze przez zatrzymanie
  if (pulsyAktywne) return;            // impulsy sterują mostkiem bezpośrednio
  int &kierAkt = swiderKierAkt;
  int cel = (swiderKier != kierAkt) ? 0 : swiderCel;
  if (swiderAkt < cel) swiderAkt = min(cel, swiderAkt + PWM_RAMPA);
  else if (swiderAkt > cel) swiderAkt = max(cel, swiderAkt - 4 * PWM_RAMPA);
  if (swiderAkt == 0) kierAkt = swiderKier;

  digitalWrite(PIN_BTS_EN, (kierAkt != 0 && swiderAkt > 0) ? HIGH : LOW);
  analogWrite(PIN_RPWM, kierAkt > 0 ? swiderAkt : 0);
  analogWrite(PIN_LPWM, kierAkt < 0 ? swiderAkt : 0);
}

void swiderStopNatychmiast() {
  pulsyAktywne = false;
  swiderKier = 0; swiderCel = 0; swiderAkt = 0; swiderKierAkt = 0;
  analogWrite(PIN_RPWM, 0); analogWrite(PIN_LPWM, 0);
  digitalWrite(PIN_BTS_EN, LOW);
}

// ---- zrzut impulsowy: szybkie włączanie/wyłączanie obrotów, bez rampy ----
void mostek(int kier, int pwm) {
  swiderKier = kier; swiderKierAkt = kier; swiderCel = swiderAkt = (kier ? pwm : 0);
  digitalWrite(PIN_BTS_EN, kier ? HIGH : LOW);
  analogWrite(PIN_RPWM, kier > 0 ? pwm : 0);
  analogWrite(PIN_LPWM, kier < 0 ? pwm : 0);
}
void zrzutImpulsowyStart() {
  pulsyAktywne = true; pulsNr = 0; pulsWl = true; tPulsu = millis();
  pulsyKier = (ZRZUT_KIER == -1) ? -1 : 1;
  mostek(pulsyKier, PWM_ZRZUT);
}
void obsluzImpulsy() {
  if (!pulsyAktywne) return;
  uint32_t t = millis() - tPulsu;
  if (pulsWl && t >= ZRZUT_T_WL) {
    mostek(0, 0); pulsWl = false; tPulsu = millis(); pulsNr++;
    if (pulsNr >= ZRZUT_IMPULSY) pulsyAktywne = false;
  } else if (!pulsWl && t >= max(ZRZUT_T_WYL, (uint32_t)(ZRZUT_KIER == 2 ? 100 : 0))) {
    if (ZRZUT_KIER == 2) pulsyKier = -pulsyKier;
    mostek(pulsyKier, PWM_ZRZUT); pulsWl = true; tPulsu = millis();
  }
}

// ---- pomiar prądu ----
float pradSwidra = 0;                 // A, po filtrze
uint32_t tStartuSwidra = 0, tPrzeciazenia = 0, tPomiaru = 0;
int ostatniKier = 0;
void blad(const char* opis);          // deklaracja (definicja niżej)

float zmierzPrad() {
  int pin = (swiderKier < 0) ? PIN_L_IS : PIN_R_IS;
  uint32_t mv = 0;
  for (int i = 0; i < 4; i++) mv += analogReadMilliVolts(pin);
  return (mv / 4.0f) / 1000.0f * A_NA_V;
}

void obsluzPrad() {
  if (!POMIAR_PRADU) { pradSwidra = 0; return; }   // tor pomiaru niepodłączony
  if (millis() - tPomiaru < 10) return;
  tPomiaru = millis();
  if (swiderKier != ostatniKier) { ostatniKier = swiderKier; tStartuSwidra = millis(); tPrzeciazenia = 0; }
  if (swiderKier == 0) { pradSwidra = 0; return; }
  pradSwidra = 0.8f * pradSwidra + 0.2f * zmierzPrad();      // filtr dolnoprzepustowy (~50 ms)
  if (millis() - tStartuSwidra < T_ROZRUCH) return;           // rozruch
  if (pradSwidra > I_MAX) {
    if (tPrzeciazenia == 0) tPrzeciazenia = millis();
    else if (millis() - tPrzeciazenia > T_PRZECIAZ) {
      Serial.printf("Prad swidra %.2f A > %.2f A\n", pradSwidra, I_MAX);
      blad("przeciazenie swidra (zablokowany w gruncie) – zatrzymano, zeby chronic przekladnie");
    }
  } else tPrzeciazenia = 0;
}

// ======================= STOP / BŁĄD =======================
void zatrzymajWszystko() {
  silnik.setCurrentPosition(silnik.currentPosition());   // natychmiastowe zatrzymanie
  silnik.disableOutputs();
  zSilnik.setCurrentPosition(zSilnik.currentPosition());
  zSilnik.disableOutputs();                              // śruba samohamowna – głowica nie opada
  swiderStopNatychmiast();
  faza = F_STOP;
  zFaza = ZF_STOP;
  krok = CK_BRAK;
  bazujMagazynPoZ = false;
}

void blad(const char* opis) {
  zatrzymajWszystko();
  bladAktywny = true;
  stan = ST_BLAD;
  Serial.printf("BLAD: %s\n", opis);
  Serial.println("Usun przyczyne i zbazuj ponownie (h albo przytrzymanie przycisku na pilocie).");
  wyslijStatus();
}

// ======================= MAGAZYN =======================
void rozpocznijBazowanie() {
  if (!zBezpieczna()) { blad("bazowanie magazynu: os Z nie jest w pozycji bezpiecznej"); return; }
  if (BAZOWANIE_BEZ_KRANCOWKI) {
    silnik.setCurrentPosition(0);
    sektorAbs = 0;
    faza = F_STOP;
    stan = ST_GOTOWY;
    Serial.println("Bazowanie TESTOWE magazynu (bez krancowki): obecna pozycja = sektor 0");
    wyslijStatus();
    return;
  }
  Serial.println("Bazowanie magazynu...");
  silnik.enableOutputs();
  stan = ST_BAZOWANIE;
  startBazowania = silnik.currentPosition();
  faza = krMag.odczyt() ? F_BAZ_ZJAZD : F_BAZ_SZUKANIE;
  wyslijStatus();
}

bool jedzDoSektora(long k) {
  if (!zBezpieczna()) { Serial.println("Magazyn stoi: swider nie jest nad magazynem"); return false; }
  sektorAbs = k;
  silnik.enableOutputs();
  silnik.setMaxSpeed(V_MAX);
  silnik.moveTo(krokiDlaSektora(sektorAbs));
  faza = F_RUCH;
  stan = ST_RUCH;
  Serial.printf("Jade do sektora %d\n", pozycja());
  wyslijStatus();
  return true;
}

bool jedzDoPozycji(int cel) {                 // zawsze do przodu
  long d = ((long)cel - pozycja() + SEKTORY) % SEKTORY;
  if (d == 0) return true;
  return jedzDoSektora(sektorAbs + d);
}

void obsluzMagazyn(bool kr) {
  switch (faza) {
    case F_STOP: break;
    case F_RUCH:
      silnik.run();
      if (silnik.distanceToGo() == 0) {
        silnik.disableOutputs();
        faza = F_STOP;
        stan = ST_GOTOWY;
        Serial.printf("Magazyn: pozycja %d (krok %ld)\n", pozycja(), silnik.currentPosition());
        wyslijStatus();
      }
      break;
    case F_BAZ_ZJAZD:
      silnik.setSpeed(V_BAZ);
      silnik.runSpeed();
      if (!kr) { startBazowania = silnik.currentPosition(); faza = F_BAZ_SZUKANIE; }
      else if (silnik.currentPosition() - startBazowania > KROKI_NA_OBROT / SEKTORY)
        blad("krancowka magazynu nie puszcza (zablokowana albo zerwany przewod)");
      break;
    case F_BAZ_SZUKANIE:
      silnik.setSpeed(V_BAZ);
      silnik.runSpeed();
      if (kr) {
        silnik.setCurrentPosition(0);
        long offset = HOME_OFFSET;
        while (offset < 0) offset += lround(KROKI_NA_OBROT);
        silnik.setMaxSpeed(V_MAX);
        silnik.moveTo(offset);
        faza = F_BAZ_OFFSET;
      } else if (silnik.currentPosition() - startBazowania > 1.1 * KROKI_NA_OBROT) {
        blad("nie znaleziono krancowki magazynu w 1,1 obrotu");
      }
      break;
    case F_BAZ_OFFSET:
      silnik.run();
      if (silnik.distanceToGo() == 0) {
        silnik.setCurrentPosition(0);
        sektorAbs = 0;
        silnik.disableOutputs();
        faza = F_STOP;
        stan = ST_GOTOWY;
        Serial.println("Magazyn zbazowany: puste pole pod swidrem (sektor 0)");
        wyslijStatus();
      }
      break;
  }
}

// ======================= OŚ Z =======================
void zJedz(float mm, float v) {
  // poniżej pozycji zrzutu wolno zjechać tylko przez puste pole magazynu
  float zMax = (pozycja() == 0 && magStoi()) ? Z_SKOK_MM - 1.0 : Z_ZRZUT;
  mm = constrain(mm, 0.5f, zMax);
  zSilnik.enableOutputs();
  zSilnik.setMaxSpeed(v * Z_KROKI_NA_MM);
  zSilnik.moveTo(lround(mm * Z_KROKI_NA_MM));
  zFaza = ZF_RUCH;
}

void zRozpocznijBazowanie() {
  Serial.println("Bazowanie osi Z (do gornej krancowki)...");
  zBazowana = false;
  zSilnik.enableOutputs();
  zStartBaz = zSilnik.currentPosition();
  zFaza = krGora.odczyt() ? ZF_BAZ_ZJAZD : ZF_BAZ_SZUKANIE;
  wyslijStatus();
}

void obsluzOsZ(bool gora, bool dol) {
  const long skokKroki = lround(Z_SKOK_MM * Z_KROKI_NA_MM);
  switch (zFaza) {
    case ZF_STOP: break;

    case ZF_RUCH: {
      bool wDol = zSilnik.distanceToGo() > 0;
      if (wDol && dol)               { blad("dolna krancowka osi Z"); return; }
      if (!wDol && gora && zCel() > 0.0f) { blad("gorna krancowka osi Z poza bazowaniem"); return; }
      zSilnik.run();
      if (zSilnik.distanceToGo() == 0) {
        if (krok == CK_BRAK) zSilnik.disableOutputs();   // w cyklu trzyma do końca kroku
        zFaza = ZF_STOP;
        Serial.printf("Os Z: %.2f mm\n", zPozycja());
      }
      break;
    }

    case ZF_BAZ_ZJAZD:                   // głowica stoi na krańcówce – zjedź w dół, aż puści
      zSilnik.setSpeed(VZ_BAZ * Z_KROKI_NA_MM);
      zSilnik.runSpeed();
      if (!gora) { zStartBaz = zSilnik.currentPosition(); zFaza = ZF_BAZ_SZUKANIE; }
      else if (zSilnik.currentPosition() - zStartBaz > lround(10 * Z_KROKI_NA_MM))
        blad("gorna krancowka Z nie puszcza (zablokowana albo zerwany przewod)");
      if (dol) blad("dolna krancowka osi Z przy bazowaniu");
      break;

    case ZF_BAZ_SZUKANIE:                // jedź w górę do zadziałania górnej krańcówki
      zSilnik.setSpeed(-VZ_BAZ * Z_KROKI_NA_MM);
      zSilnik.runSpeed();
      if (gora) {
        zSilnik.setCurrentPosition(0);
        zBazowana = true;
        Serial.println("Os Z zbazowana");
        zFaza = ZF_STOP;
        zJedz(Z_BEZP, VZ_SZYBKO);        // zjedź z krańcówki do pozycji bezpiecznej
      } else if (zStartBaz - zSilnik.currentPosition() > lround(1.1 * skokKroki)) {
        blad("nie znaleziono gornej krancowki Z");
      }
      break;
  }
}

// ======================= CYKL POBORU =======================
void przejdz(KrokCyklu k) { krok = k; tKroku = millis(); }

bool rozpocznijCykl() {
  if (krok != CK_BRAK) return false;
  if (!zBazowana || stan != ST_GOTOWY || faza != F_STOP || !zStoi()) {
    Serial.println("Cykl: najpierw zbazuj (h)"); return false;
  }
  if (nastepnyKubek > SEKTORY - 1) { Serial.println("Cykl: magazyn pelny – oproznij i wyslij r"); return false; }
  if (!zGruntSkalibrowany) { Serial.println("Cykl: najpierw kalibracja gruntu (d/D do ziemi, potem g)"); return false; }
  if (zGrunt + Z_GLEBOKOSC > Z_SKOK_MM - 1.0) { Serial.println("Cykl: za maly skok osi Z"); return false; }
  Serial.printf("Cykl poboru – probka do kubeczka %d\n", nastepnyKubek);
  przejdz(CK_Z_GORA);
  zJedz(Z_BEZP, VZ_SZYBKO);
  wyslijStatus();
  return true;
}

void obsluzCykl() {
  if (krok == CK_BRAK) return;
  uint32_t t = millis() - tKroku;

  switch (krok) {
    case CK_Z_GORA:                      // świder nad magazynem
      if (zStoi()) { if (jedzDoPozycji(0)) przejdz(CK_MAG_PUSTE); else blad("cykl: magazyn"); }
      break;

    case CK_MAG_PUSTE:                   // puste pole pod świdrem
      if (magStoi()) { swider(1, PWM_WIERCENIE); przejdz(CK_ROZPED); }
      break;

    case CK_ROZPED:
      if (t >= T_ROZPED) { zJedz(zGrunt - Z_PODEJSCIE, VZ_SZYBKO); przejdz(CK_ZJAZD); }
      break;

    case CK_ZJAZD:                       // szybko na Z_PODEJSCIE nad grunt, dalej posuwem roboczym
      if (zStoi()) { zJedz(zGrunt + Z_GLEBOKOSC, VZ_POSUW); przejdz(CK_WIERCENIE); }
      break;

    case CK_WIERCENIE:                   // posuw wymuszony osią Z
      if (zStoi()) { swider(0, 0); przejdz(CK_DNO); }      // na dnie: wyłącz obroty
      break;

    case CK_DNO:                         // czekaj, aż świder stanie, dopiero potem w górę
      if (swiderAkt == 0 && t >= T_DNO) { zJedz(Z_BEZP, VZ_SZYBKO); przejdz(CK_WYJAZD); }
      break;

    case CK_WYJAZD:                      // urobek na zwojach, wyjazd nad magazyn
      if (zStoi()) { if (jedzDoPozycji(nastepnyKubek)) przejdz(CK_MAG_KUBEK); else blad("cykl: magazyn"); }
      break;

    case CK_MAG_KUBEK:
      if (magStoi()) { zJedz(Z_ZRZUT, VZ_ZRZUT); przejdz(CK_ZJAZD_ZRZUT); }   // delikatnie w dół nad kubeczek
      break;

    case CK_ZJAZD_ZRZUT:
      if (zStoi()) {
        if (ZRZUT_PULSY) zrzutImpulsowyStart(); else swider(-1, PWM_ZRZUT);
        przejdz(CK_ZRZUT);
      }
      break;

    case CK_ZRZUT:                       // impulsy (albo obrót wsteczny)
      if (ZRZUT_PULSY ? !pulsyAktywne : t >= T_ZRZUT) { swider(0, 0); zJedz(Z_BEZP, VZ_SZYBKO); przejdz(CK_WYJAZD_ZRZUT); }
      break;

    case CK_WYJAZD_ZRZUT:
      if (zStoi()) {
        nastepnyKubek++;
        if (jedzDoPozycji(0)) przejdz(CK_MAG_POWROT); else blad("cykl: magazyn");
      }
      break;

    case CK_MAG_POWROT:                  // puste pole z powrotem pod świdrem
      if (magStoi()) {
        zSilnik.disableOutputs();
        krok = CK_BRAK;
        Serial.printf("Cykl zakonczony. Wolnych kubeczkow: %d\n", SEKTORY - nastepnyKubek);
        wyslijStatus();
      }
      break;

    default: break;
  }
}

// ======================= PEŁNE BAZOWANIE =======================
void bazujWszystko() {
  if (krok != CK_BRAK || faza != F_STOP || !zStoi()) return;
  bladAktywny = false;
  if (stan == ST_BLAD) stan = ST_NIEBAZOWANY;
  bazujMagazynPoZ = true;
  zRozpocznijBazowanie();
}

void obsluzBazowanie() {
  if (bazujMagazynPoZ && zBezpieczna()) {
    bazujMagazynPoZ = false;
    zSilnik.disableOutputs();
    nastepnyKubek = 1;               // po bazowaniu zakładamy opróżniony magazyn
    rozpocznijBazowanie();
  }
}

// ======================= ESP-NOW =======================
void obsluzOdbior(const uint8_t* dane, int dl) {
  if (dl != sizeof(Komenda)) return;
  Komenda k; memcpy(&k, dane, sizeof(k));
  if (k.magic != MAGIC_KOMENDA) return;
  komendaTyp = k.typ;
  komendaArg = k.arg;
  nowaKomenda = true;
}

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t* info, const uint8_t* dane, int dl) { obsluzOdbior(dane, dl); }
#else
void onRecv(const uint8_t* mac, const uint8_t* dane, int dl) { obsluzOdbior(dane, dl); }
#endif

// ======================= SETUP =======================
void setup() {
  Serial.begin(115200);
  pinMode(PIN_KRANC,  INPUT_PULLUP);
  pinMode(PIN_Z_GORA, INPUT_PULLUP);
  pinMode(PIN_Z_DOL,  INPUT_PULLUP);
  pinMode(PIN_BTS_EN, OUTPUT); digitalWrite(PIN_BTS_EN, LOW);
  pinMode(PIN_RPWM,   OUTPUT); pinMode(PIN_LPWM, OUTPUT);
  analogSetPinAttenuation(PIN_R_IS, ADC_11db);   // zakres do ok. 3,1 V
  analogSetPinAttenuation(PIN_L_IS, ADC_11db);
  swiderStopNatychmiast();

  pamiec.begin("modul", false);                       // NVS: poziom gruntu przetrwa wyłączenie zasilania
  zGrunt = pamiec.getFloat("zGrunt", Z_GRUNT_DOMYSLNY);
  zGruntSkalibrowany = pamiec.getBool("zGruntOK", false);
  Serial.printf("Poziom gruntu: z = %.1f mm (%s)\n", zGrunt,
                zGruntSkalibrowany ? "z kalibracji" : "NIESKALIBROWANY – wykonaj kalibracje 'g'");

  silnik.setEnablePin(PIN_EN);
  silnik.setPinsInverted(ODWROC_KIERUNEK, false, true);
  silnik.setMaxSpeed(V_MAX);
  silnik.setAcceleration(A_MAX);
  silnik.disableOutputs();

  zSilnik.setEnablePin(PIN_Z_EN);
  zSilnik.setPinsInverted(ODWROC_Z, false, true);
  zSilnik.setMaxSpeed(VZ_SZYBKO * Z_KROKI_NA_MM);
  zSilnik.setAcceleration(AZ * Z_KROKI_NA_MM);
  zSilnik.disableOutputs();

  WiFi.mode(WIFI_STA);
  if (esp_now_init() != ESP_OK) { Serial.println("ESP-NOW: blad inicjalizacji"); return; }
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, ADRES_BROADCAST, 6);
  peer.channel = 0;
  peer.encrypt = false;
  esp_now_add_peer(&peer);
  esp_now_register_recv_cb(onRecv);

  Serial.println("Modul gotowy. Zbazuj (h albo przytrzymanie przycisku na pilocie).");
}

// ======================= SERIAL =======================
void zReczny(float dmm) {
  if (!zBazowana || !zStoi() || krok != CK_BRAK) { Serial.println("Os Z: najpierw bazowanie / poczekaj"); return; }
  zJedz(zPozycja() + dmm, VZ_SZYBKO);
}

void zapiszGrunt() {                  // polecenie 'g'
  if (!zBazowana || !zStoi() || krok != CK_BRAK) { Serial.println("Grunt: najpierw bazowanie, glowica musi stac"); return; }
  float z = zPozycja();
  if (z < Z_GRUNT_MIN) { Serial.printf("Grunt: z = %.1f mm to jeszcze nad magazynem – zjedz nizej (d/D)\n", z); return; }
  if (z + Z_GLEBOKOSC > Z_SKOK_MM - 1.0) {
    Serial.printf("Grunt: z = %.1f mm + glebokosc %.0f mm przekracza skok %.0f mm – brakuje %.0f mm zasiegu (obniz modul lub dodaj przedluzke)\n",
                  z, Z_GLEBOKOSC, Z_SKOK_MM, z + Z_GLEBOKOSC - (Z_SKOK_MM - 1.0));
    return;
  }
  zGrunt = z;
  zGruntSkalibrowany = true;
  pamiec.putFloat("zGrunt", zGrunt);
  pamiec.putBool("zGruntOK", true);
  Serial.printf("Zapisano poziom gruntu: z = %.1f mm (dno otworu z = %.1f mm)\n", zGrunt, zGrunt + Z_GLEBOKOSC);
}

void pokazParametry() {               // polecenie 'p'
  float zjazd   = zGrunt - Z_PODEJSCIE - Z_BEZP;           // szybko w dół
  float wyjazd  = zGrunt + Z_GLEBOKOSC - Z_BEZP;           // szybko w górę z dna otworu
  float tZrzutu = ZRZUT_PULSY ? ZRZUT_IMPULSY * (ZRZUT_T_WL + ZRZUT_T_WYL) / 1000.0f : T_ZRZUT / 1000.0f;
  float czas = (zjazd + wyjazd + (Z_ZRZUT - Z_BEZP)) / VZ_SZYBKO + (Z_ZRZUT - Z_BEZP) / VZ_ZRZUT
               + (Z_PODEJSCIE + Z_GLEBOKOSC) / VZ_POSUW
               + (T_ROZPED + T_DNO) / 1000.0f + tZrzutu;
  Serial.printf("Grunt z = %.1f mm (%s), glebokosc %.0f mm, skok %.0f mm\n", zGrunt,
                zGruntSkalibrowany ? "skalibrowany" : "NIESKALIBROWANY", Z_GLEBOKOSC, Z_SKOK_MM);
  Serial.printf("Posuw %.2f mm/s, przejazdy %.1f mm/s, I_MAX %.1f A, kubeczek nr %d\n",
                VZ_POSUW, VZ_SZYBKO, I_MAX, nastepnyKubek);
  Serial.printf("Szacowany czas cyklu bez obrotow magazynu: ok. %.0f s\n", czas);
}

void obsluzSerial() {
  if (!Serial.available()) return;
  char c = Serial.read();
  switch (c) {
    case 's': zatrzymajWszystko(); bladAktywny = true; stan = ST_BLAD; Serial.println("STOP"); wyslijStatus(); break;
    case 'h': bazujWszystko(); break;
    case 'c': rozpocznijCykl(); break;
    case 'n': if (magStoi() && krok == CK_BRAK) jedzDoSektora(sektorAbs + 1); break;
    case 'k': Serial.printf("Magazyn: %s | Z gora: %s | Z dol: %s | Z = %.2f mm\n",
                            krMag.odczyt() ? "WCISNIETA" : "wolna",
                            krGora.odczyt() ? "WCISNIETA" : "wolna",
                            krDol.odczyt() ? "WCISNIETA" : "wolna", zPozycja()); break;
    case 'u': zReczny(-10); break;
    case 'd': zReczny(+10); break;
    case 'U': zReczny(-1);  break;
    case 'D': zReczny(+1);  break;
    case 'w': if (krok == CK_BRAK) { swider(1, PWM_WIERCENIE); tKroku = millis(); Serial.println("Test swidra"); } break;
    case 'W': if (krok == CK_BRAK) { swider(-1, PWM_ZRZUT); tKroku = millis(); Serial.println("Test zrzutu (obrot wsteczny)"); } break;
    case 'Z': if (krok == CK_BRAK) { zrzutImpulsowyStart(); tKroku = millis(); Serial.println("Test zrzutu impulsowego"); } break;
    case 'i':
      if (POMIAR_PRADU) Serial.printf("Prad swidra: %.2f A (limit %.2f A)\n", pradSwidra, I_MAX);
      else Serial.println("Pomiar pradu wylaczony (POMIAR_PRADU = false)");
      break;
    case 'r': nastepnyKubek = 1; Serial.println("Licznik kubeczkow wyzerowany"); wyslijStatus(); break;
    case 'g': zapiszGrunt(); break;
    case 'G':
      zGrunt = Z_GRUNT_DOMYSLNY; zGruntSkalibrowany = false;
      pamiec.putFloat("zGrunt", zGrunt); pamiec.putBool("zGruntOK", false);
      Serial.println("Poziom gruntu skasowany – przed cyklem wykonaj kalibracje 'g'");
      break;
    case 'p': pokazParametry(); break;
    case '.': case ':':
      if (magStoi() && krok == CK_BRAK && zBezpieczna()) {
        silnik.enableOutputs();
        silnik.setMaxSpeed(V_JOG);
        silnik.move(c == '.' ? 20 : 200);
        faza = F_RUCH;
        stan = ST_RUCH;
      }
      break;
  }
}

// ======================= LOOP =======================
void loop() {
  bool kr   = krMag.odczyt();
  bool gora = krGora.odczyt();
  bool dol  = krDol.odczyt();
  obsluzSerial();

  // --- polecenia z pilota ---
  if (nowaKomenda) {
    nowaKomenda = false;
    uint8_t typ = komendaTyp, arg = komendaArg;
    Serial.printf("Komenda z pilota: %u\n", typ);
    if (typ == CMD_STOP) {
      zatrzymajWszystko(); bladAktywny = true; stan = ST_BLAD; wyslijStatus();
    } else if (typ == CMD_BAZUJ) {
      bazujWszystko();
    } else if (typ == CMD_CYKL) {
      rozpocznijCykl();
    } else if (magStoi() && krok == CK_BRAK && zBezpieczna()) {   // ręczny obrót tylko ze świdrem nad magazynem
      if (typ == CMD_NASTEPNY) jedzDoSektora(sektorAbs + 1);
      else if (typ == CMD_IDZ_DO && arg < SEKTORY) jedzDoPozycji(arg);
    }
  }

  obsluzMagazyn(kr);
  obsluzOsZ(gora, dol);
  obsluzBazowanie();
  obsluzCykl();
  obsluzImpulsy();
  obsluzSwider();
  obsluzPrad();

  // podgląd położenia osi Z (i prądu, gdy POMIAR_PRADU) przy wierceniu – do dobrania VZ_POSUW
  static uint32_t tLogu = 0;
  if (swiderKier != 0 && millis() - tLogu > 1000) {
    tLogu = millis();
    if (POMIAR_PRADU) Serial.printf("Swider: %.2f A, z = %.1f mm\n", pradSwidra, zPozycja());
    else Serial.printf("Swider: z = %.1f mm\n", zPozycja());
  }

  // testy świdra z Serial Monitora wyłączają się po 2 s
  if (krok == CK_BRAK && !pulsyAktywne && swiderKier != 0 && millis() - tKroku > 2000) { swider(0, 0); }

  if (millis() - ostatniStatus > 250) {
    ostatniStatus = millis();
    wyslijStatus();
  }
}
