# Moduł pobierania próbek podłoża dla platformy mobilnej

Materiały do pracy dyplomowej inżynierskiej **„Platforma mobilna z adaptacyjnym modułem pobierania próbek podłoża”**
(Iwo Tychanowicz, Mechatronika, Wydział Mechaniczny, Politechnika Wrocławska, 2026).

Moduł montowany na platformie mobilnej pobiera próbki gleby świdrem spiralnym (głębokość ok. 100 mm) i odkłada je
do magazynu rewolwerowego z pięcioma kubeczkami. Sterowanie odbywa się z bezprzewodowego pilota (dwa ESP32, ESP-NOW).

![Schemat blokowy układu sterowania](elektronika/schemat_blokowy.png)

## Zawartość

| Folder | Zawartość |
| --- | --- |
| `firmware/magazyn_robot_v4_2/` | program sterownika na robocie (ESP32): magazyn, oś Z, silnik świdra, automatyczny cykl poboru |
| `firmware/magazyn_pilot_v4/` | program pilota (ESP32 + wyświetlacz LCD 128×64 ST7920 i enkoder z Endera 3 Pro) |
| `elektronika/kicad/` | projekt KiCad – schemat hierarchiczny: robot (napęd magazynu, napęd osi Z, silnik świdra) i pilot |
| `elektronika/schematy.pdf` | wszystkie arkusze schematu w PDF |
| `druk3d/magazyn/` | części drukowane magazynu rewolwerowego (segmenty, łączniki, kubeczek z lejkiem, zębnik z24 m1,5, osłona silnika) |
| `druk3d/os_z/` | części drukowane osi Z i głowicy (stojak silnika, wspornik nakrętki, obudowa krańcówek, blok mocowania silnika Chihai, adapter D8 → hex 1/4") |
| `druk3d/pilot/` | obudowa pilota |

## Oprogramowanie

- Środowisko: Arduino IDE 2, płytka **ESP32 Dev Module** (rdzeń Arduino-ESP32 2.x lub 3.x).
- Biblioteki: [AccelStepper](https://www.airspayce.com/mikem/arduino/AccelStepper/) (sterownik), [U8g2](https://github.com/olikraus/u8g2) (pilot);
  ESP-NOW, WiFi i Preferences są częścią rdzenia ESP32.
- Przypisanie wyprowadzeń i parametry (prędkości, głębokość poboru, zrzut urobku) są opisane w nagłówku i stałych na początku każdego programu.

### Pierwsze uruchomienie sterownika

1. Wgraj `magazyn_robot_v4_2.ino`, otwórz monitor portu szeregowego (115 200 bit/s).
2. `h` – bazowanie: najpierw oś Z do górnej krańcówki, potem magazyn do mikrostyku.
3. `d` / `D` – zjedź głowicą, aż ostrze świdra dotknie gruntu, potem `g` – zapis poziomu gruntu w pamięci flash.
4. `c` albo „Pobierz próbkę” na pilocie – automatyczny cykl poboru.

Pozostałe polecenia serwisowe (`n`, `k`, `u`/`d`, `w`, `Z`, `r`, `p`, `s` …) są wymienione w nagłówku programu.

## Elektronika

- Sterownik: ESP32, 2 × A4988 (magazyn, oś Z; mikrokrok 1/16), mostek H BTS7960 (motoreduktor Chihai 24 V),
  przetwornica LM2596 24 V → 5 V, bezpiecznik F1 w torze mostka, krańcówki NC.
- Pilot: ESP32, LCD 128×64 (ST7920) z enkoderem i brzęczykiem, zasilanie z powerbanku.
- Wyjścia pomiaru prądu mostka (R_IS, L_IS) nie są w prototypie podłączone; funkcja ochrony prądowej jest w programie
  wyłączona stałą `POMIAR_PRADU = false`.

## Druk 3D

Części drukowano z PLA, a elementy przy silnikach z PETG. Otwory poziome mają kształt łezki, dzięki czemu części drukują się bez podpór.
