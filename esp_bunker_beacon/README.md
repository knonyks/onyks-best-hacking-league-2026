# esp_bunker_beacon – nadajnik bunkra (LoRa)

Beacon bunkra dla odbiornika `esp_remote_device`. Co `period` (domyślnie 5 s, plus losowo 0–1 s, żeby
bunkry nie nadawały ciągle w tej samej chwili) wysyła ramkę protokołu z `esp_libraries/lora/bunker_lora`:
**ID bunkra, jego pozycja, lista zagrożeń** (typ + przesunięcie w metrach na wschód / północ od bunkra).

Odbiornik rysuje bunkry i zagrożenia na mapie, a z RSSI ≥ 3 bunkrów liczy własną pozycję
(gdy GPS nie ma fixa albo jest zakłócony).

## Sprzęt

ESP32 DevKit + SX1278 (433 MHz) – podłączone tak samo jak w odbiorniku:

| GPIO | SX1278 |
|---|---|
| GPIO23 | MOSI |
| GPIO19 | MISO |
| GPIO18 | SCK |
| GPIO5  | NSS (CS) |
| GPIO36 | DIO0 (koniec nadawania – **wymagane**) |
| –      | RST niepodłączony |
| GPIO2  | dioda LED płytki – świeci podczas nadawania (`PIN_LED -1` = brak) |
| GPIO21 | OLED 1,3" SH1106 – SDA (I2C, adres 0x3C) |
| GPIO22 | OLED 1,3" SH1106 – SCL |

Zasilanie: USB 5 V (zasilacz / powerbank) – to samo złącze służy do konfiguracji z konsoli.

Piny: `include/pins.h`. **Antena musi być podłączona** przed nadawaniem (bez niej można uszkodzić SX1278).

## Ekran OLED

```
BUNKIER 2      radio OK      <- w czasie nadawania: NADAJE (odwrócone kolory)
52.216500 21.015000
TX 12 bl 0 za 4s             <- wysłane ramki, błędy, odliczanie do następnej
ZAGROZENIA: 2
1 OGIEN  +120E   -35N
2 WODA    -40E  +210N
```

Odświeżany co 1 s i po każdej komendzie. Bez wyświetlacza bunkier działa normalnie (w logu `no OLED`).
SSD1306 0,96": `OLED_COL_OFFSET 0` w `src/main.cpp`; `USE_OLED 0` wyłącza ekran.
Obraz do góry nogami (wyświetlacz zamontowany odwrotnie): `OLED_FLIP_180` (domyślnie 1, czyli obrócony).

## Wgranie i konfiguracja

Jeden firmware dla wszystkich bunkrów – każdy ustawia się raz przez monitor portu (zapis w pamięci flash):

```
cd esp_bunker_beacon
pio run -t upload
pio device monitor
```

W monitorze:

```
id 2                    # inne ID na każdym bunkrze!
pos 52.2165 21.0150     # pozycja bunkra (stopnie)
clear                   # usuń przykładowe zagrożenia
add OGIEN 120 -35       # pożar 120 m na wschód, 35 m na południe od bunkra
add WODA -40 210
status
```

| Komenda | Działanie |
|---|---|
| `status` | ustawienia, zagrożenia, licznik wysłanych ramek |
| `id N` | ID bunkra 1–255 |
| `pos LAT LON` | pozycja bunkra |
| `period MS` | odstęp między ramkami (≥ 1000 ms) |
| `add TYP DX DY` | zagrożenie: `TUNEL` / `WODA` / `OGIEN` / `GAZ`, DX m na wschód, DY m na północ |
| `del N` | usuń zagrożenie nr N |
| `clear` | usuń wszystkie |
| `demo` | przykładowe zagrożenia |
| `send` | wyślij ramkę od razu |

Przy pierwszym starcie: ID 1, pozycja 52.2190 21.0110, dwa przykładowe zagrożenia.

## System wykrywania zagrożeń

Konsola zastępuje system wykrywania zagrożeń bunkra. Prawdziwy system wywołuje w `src/main.cpp`
`setIncidents(lista, n)` albo `addIncident(typ, dx, dy)` – zmiana idzie w najbliższej ramce.
Nowe typy zagrożeń: `IncidentType` w `bunker_proto.h` (i nazwy w `incidentShort` / `incidentName`) –
nadajnik i odbiornik trzeba wtedy wgrać ponownie.

## Ograniczenia radia

- 433 MHz, BW 125 kHz, SF9, CR 4/7, moc 10 dBm – **takie same we wszystkich urządzeniach**
  (`bunker::RadioConfig`). Odbiornik zamienia RSSI na odległość jednym modelem, więc wszystkie bunkry
  muszą nadawać z tą samą mocą.
- Pasmo 433 MHz w UE: najwyżej 10% czasu nadawania. Firmware sam wydłuża odstęp, gdy ramka jest długa
  (ramka 12 B ≈ 0,17 s, z 16 zagrożeniami ≈ 0,7 s); w `status` widać czas nadawania.
