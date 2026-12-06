# Builds the technical documentation (BHL 2026, Hardware): dokumentacja_ONYKS.docx
#   python diagrams.py && python build_docx.py
# Open in Word / Google Docs / LibreOffice, add the photos and CAD screenshots, export to PDF.
import os
from docx import Document
from docx.enum.table import WD_TABLE_ALIGNMENT
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Cm, Pt, RGBColor

HERE = os.path.dirname(os.path.abspath(__file__))
IMG = os.path.join(HERE, "img")
TEAM = "Cyfrowa Banda Świrów ONYKS"
ACC = RGBColor(0xD9, 0x62, 0x2B)
INK = RGBColor(0x1D, 0x27, 0x33)

doc = Document()
for s in doc.sections:
    s.left_margin = s.right_margin = Cm(2.2)
    s.top_margin = s.bottom_margin = Cm(2.0)
st = doc.styles["Normal"]
st.font.name = "Calibri"
st.font.size = Pt(11)
for name, size in (("Heading 1", 16), ("Heading 2", 13)):
    doc.styles[name].font.name = "Calibri"
    doc.styles[name].font.size = Pt(size)
    doc.styles[name].font.color.rgb = INK


def shade(cell, hex_fill):
    tcPr = cell._tc.get_or_add_tcPr()
    sh = OxmlElement("w:shd")
    sh.set(qn("w:val"), "clear")
    sh.set(qn("w:color"), "auto")
    sh.set(qn("w:fill"), hex_fill)
    tcPr.append(sh)


def table(rows, widths=None, header=True):
    t = doc.add_table(rows=len(rows), cols=len(rows[0]))
    t.style = "Table Grid"
    t.alignment = WD_TABLE_ALIGNMENT.CENTER
    for r, row in enumerate(rows):
        for c, v in enumerate(row):
            cell = t.cell(r, c)
            cell.text = str(v)
            run = cell.paragraphs[0].runs[0]
            run.font.size = Pt(10)
            if header and r == 0:
                run.font.bold = True
                run.font.color.rgb = RGBColor(0xFF, 0xFF, 0xFF)
                shade(cell, "1D2733")
            if widths:
                cell.width = Cm(widths[c])
    doc.add_paragraph()
    return t


def para(s, bold_prefix=None):
    p = doc.add_paragraph()
    if bold_prefix:
        p.add_run(bold_prefix).bold = True
    p.add_run(s)
    return p


def bullet(s, bold_prefix=None):
    p = doc.add_paragraph(style="List Bullet")
    if bold_prefix:
        p.add_run(bold_prefix).bold = True
    p.add_run(s)
    return p


def figure(name, caption, width_cm=16.5):
    doc.add_picture(os.path.join(IMG, name), width=Cm(width_cm))
    doc.paragraphs[-1].alignment = WD_ALIGN_PARAGRAPH.CENTER
    c = doc.add_paragraph(caption)
    c.alignment = WD_ALIGN_PARAGRAPH.CENTER
    c.runs[0].italic = True
    c.runs[0].font.size = Pt(9.5)


def todo(s):
    p = doc.add_paragraph()
    r = p.add_run("[DO UZUPEŁNIENIA] " + s)
    r.bold = True
    r.font.color.rgb = ACC


# ======================================================================= title page
p = doc.add_paragraph()
p.alignment = WD_ALIGN_PARAGRAPH.CENTER
r = p.add_run("\n\n\nBEST Hacking League 2026 – kategoria Hardware")
r.font.size = Pt(13)
r.font.color.rgb = ACC
r.bold = True
p = doc.add_paragraph()
p.alignment = WD_ALIGN_PARAGRAPH.CENTER
r = p.add_run("ONYKS – sieć bunkrów LoRa\ni nawigator off-grid")
r.font.size = Pt(28)
r.bold = True
r.font.color.rgb = INK
p = doc.add_paragraph()
p.alignment = WD_ALIGN_PARAGRAPH.CENTER
r = p.add_run("Dokumentacja techniczna")
r.font.size = Pt(16)
p = doc.add_paragraph()
p.alignment = WD_ALIGN_PARAGRAPH.CENTER
r = p.add_run("\n\n" + TEAM)
r.font.size = Pt(14)
r.bold = True
doc.add_page_break()

# ======================================================================= 1. description
doc.add_heading("1. Opis projektu", 1)
doc.add_heading("1.1. Cel i problem", 2)
para("Zadanie: zaprojektować i zbudować działający prototyp urządzenia lub rozproszonego systemu sprzętowego, "
     "który wspiera przetrwanie, monitoring zagrożeń, komunikację lub zarządzanie zasobami w warunkach odcięcia "
     "od zewnętrznej infrastruktury (Off-Grid).")
para("W sytuacji kryzysowej (konflikt zbrojny, katastrofa, długotrwały blackout) przestaje działać sieć komórkowa, "
     "internet i zasilanie z sieci. Sygnał GPS bywa celowo zagłuszany lub fałszowany – nawigacja w telefonie nie "
     "działa albo pokazuje złą pozycję. Ludzie potrzebują wtedy odpowiedzi na dwa pytania: gdzie jest najbliższy "
     "schron i jakie zagrożenia są po drodze (pożar, gaz, zalanie, zawalony tunel).")
doc.add_heading("1.2. Rozwiązanie", 2)
para("ONYKS to rozproszony system dwóch rodzajów urządzeń, które komunikują się radiowo (LoRa 433 MHz) bez "
     "żadnej infrastruktury:")
bullet(" stałe nadajniki LoRa z ekranem OLED, zasilane z USB. Co ok. 5 s każdy wysyła ramkę ze swoim "
       "identyfikatorem, pozycją i listą zagrożeń w okolicy (typ zagrożenia i jego przesunięcie w metrach od bunkra).",
       "Bunkry (beacony) –")
bullet(" przenośne urządzenie na akumulatorze Li-ion z ekranem e-papierowym 2,9\", mapą offline zapisaną na "
       "karcie SD, odbiornikiem GPS, barometrem BMP280 i odbiornikiem LoRa. Rysuje na mapie bunkry, zagrożenia, "
       "pozycję użytkownika i kierunek do celu, pokazuje ciśnienie, wysokość i ostrzega przed burzą.",
       "Odbiornik użytkownika –")
figure("architektura.png", "Rys. 1. Architektura systemu (prototyp: 2 bunkry + 1 odbiornik)")
doc.add_heading("1.3. Zasada działania", 2)
for n, s in enumerate([
    "Każdy bunkier ma zapisane w pamięci flash (NVS) swoje ID (1–255), pozycję geograficzną i listę do 16 zagrożeń. "
    "Wartości ustawia się przez port szeregowy; w docelowym systemie listę zagrożeń uzupełniają czujniki bunkra "
    "przez funkcję setIncidents() / addIncident().",
    "Bunkier co 5 s (plus losowo 0–1 s, aby kilka bunkrów nie nadawało stale w tej samej chwili) wysyła ramkę "
    "protokołu „Bunkier LoRa”. Firmware pilnuje limitu 10% czasu nadawania obowiązującego w paśmie 433 MHz w UE.",
    "Odbiornik dekoduje ramki, zapamiętuje do 8 bunkrów i mierzy RSSI każdego pakietu. Z mediany 7 ostatnich "
    "pomiarów szacuje odległość do bunkra (model log-distance: d = 10^((A − RSSI) / (10·n))).",
    "Na mapie rysowane są bunkry (kwadrat z etykietą B1, B2…) i zagrożenia (krzyżyk z etykietą OGIEN, GAZ, WODA, "
    "TUNEL). Przy mniej niż 3 bunkrach rysowany jest okrąg szacowanej odległości wokół każdego bunkra.",
    "Pozycja użytkownika jest wybierana w kolejności: (1) GPS – gdy fix jest aktualny i niepodejrzany, "
    "(2) trilateracja RSSI z bunkrów – metoda najmniejszych kwadratów, wymaga ≥ 3 bunkrów, (3) ostatnia pewna pozycja.",
    "GPS jest uznawany za zagłuszony lub fałszowany, gdy pozycja „skacze” szybciej niż 70 m/s albo różni się od "
    "pozycji z bunkrów o więcej niż 300 m. Na ekranie pojawia się wtedy komunikat GPS ZAKLOCONY.",
    "Barometr BMP280 mierzy ciśnienie co 2 s. Odbiornik liczy z niego wysokość (atmosfera standardowa) i co 10 minut "
    "zapisuje próbkę do historii z 3 godzin. Na mapie wyświetla ciśnienie, wysokość i trend (SPADA / ROSNIE / "
    "CISN. STALE). Spadek o co najmniej 3 hPa w 3 h – zapowiedź burzy lub silnego wiatru – daje komunikat "
    "UWAGA: BURZA. Trend jest pokazywany po pierwszej godzinie pracy.",
    "Bunkier pokazuje swój stan na ekranie OLED: ID, pozycję, liczbę wysłanych ramek i błędów, odliczanie do "
    "następnej ramki oraz listę zagrożeń. W czasie nadawania wyświetla napis NADAJE.",
], 1):
    doc.add_paragraph(s, style="List Number")
figure("pozycja.png", "Rys. 2. Wybór źródła pozycji i wykrywanie zagłuszania GPS")
doc.add_heading("1.4. Protokół radiowy „Bunkier LoRa”", 2)
para("Parametry radia (jednakowe we wszystkich urządzeniach): 433 MHz, szerokość pasma 125 kHz, SF9, CR 4/7, "
     "preambuła 8 symboli, prywatne słowo synchronizacji, moc 10 dBm. Jednakowa moc nadawania jest warunkiem "
     "przeliczania RSSI na odległość jednym modelem.")
figure("ramka.png", "Rys. 3. Ramka protokołu (little-endian): nagłówek 12 B + 5 B na każde zagrożenie")
table([("Bajty", "Pole", "Opis"),
       ("0", "wersja", "wersja protokołu (1)"),
       ("1", "ID", "identyfikator bunkra 1–255"),
       ("2", "nr", "numer sekwencyjny – odbiornik liczy zgubione pakiety"),
       ("3–6", "szerokość", "int32, stopnie × 10⁷"),
       ("7–10", "długość", "int32, stopnie × 10⁷"),
       ("11", "N", "liczba zagrożeń"),
       ("12 + 5k", "typ", "1 = zawalony tunel, 2 = zalanie, 3 = pożar, 4 = gaz"),
       ("13 + 5k", "dx", "int16, metry na wschód od bunkra"),
       ("15 + 5k", "dy", "int16, metry na północ od bunkra")], widths=(2.5, 3, 11))

# ======================================================================= 2. BOM
doc.add_heading("2. Spis wykorzystanych części", 1)
doc.add_heading("2.1. Odbiornik (1 szt.)", 2)
table([("Element", "Model / parametry", "Ilość", "Funkcja"),
       ("Mikrokontroler", "ESP32 DevKit (ESP32-WROOM-32)", "1", "sterowanie, logika, mapa"),
       ("Moduł LoRa", "SX1278, 433 MHz + antena 433 MHz", "1", "odbiór ramek bunkrów"),
       ("Wyświetlacz", "e-papier 2,9\" 296×128, sterownik SSD1680", "1", "mapa, menu"),
       ("Czytnik kart", "moduł microSD (SPI) + karta FAT32", "1", "mapy offline"),
       ("Odbiornik GPS", "u-blox NEO-8M + antena", "1", "czujnik pozycji"),
       ("Barometr", "BMP280, I²C (adres 0x76 / 0x77)", "1", "ciśnienie, wysokość, ostrzeżenie przed burzą"),
       ("Enkoder", "enkoder obrotowy z przyciskiem", "1", "sterowanie"),
       ("Przyciski", "przycisk chwilowy (tact switch)", "2", "WSTECZ / AKCJA"),
       ("Akumulator", "ogniwo Li-ion + moduł ładowania", "1", "praca off-grid"),
       ("Przetwornica", "step-up (podwyższająca) do 5 V", "1", "5 V dla ESP32 i czytnika SD"),
       ("Montaż", "płytka uniwersalna, przewody, goldpiny", "–", "połączenia"),
       ("Obudowa", "druk 3D (FDM)", "1", "ochrona elektroniki")], widths=(3, 6.5, 1.3, 5.7))
doc.add_heading("2.2. Bunkier – nadajnik (2 szt.)", 2)
table([("Element", "Model / parametry", "Ilość (na 1 bunkier)", "Funkcja"),
       ("Mikrokontroler", "ESP32 DevKit (ESP32-WROOM-32)", "1", "logika, konfiguracja"),
       ("Moduł LoRa", "SX1278, 433 MHz + antena 433 MHz", "1", "nadawanie ramek"),
       ("Wyświetlacz", "OLED 1,3\" 128×64, sterownik SH1106, I²C (0x3C)", "1", "stan bunkra i zagrożenia"),
       ("Dioda LED", "wbudowana w płytkę (GPIO2)", "1", "sygnalizacja nadawania"),
       ("Zasilanie", "USB 5 V (zasilacz / powerbank)", "1", "zasilanie i konsola konfiguracji"),
       ("Montaż", "płytka uniwersalna / stykowa, przewody", "–", "połączenia")], widths=(3, 6.5, 2.3, 4.7))
todo("Wpisz dokładne modele: akumulator (pojemność), moduł ładowania, przetwornica 5 V, materiał wydruku.")
doc.add_heading("2.3. Oprogramowanie i narzędzia", 2)
bullet(" ESP-IDF w PlatformIO (C++), biblioteka RadioLib 8 (obsługa SX1278).", "Firmware:")
bullet(" sterownik e-papieru SSD1680, wczytywanie map z karty SD, rysowanie znaczników, parser GPS NMEA "
       "(z trybem oszczędzania energii u-blox), protokół i radio „Bunkier LoRa” z trilateracją, sterowniki I²C: "
       "barometr BMP280 (z trendem ciśnienia) i wyświetlacz OLED SH1106.",
       "Własne biblioteki (esp_libraries):")
bullet(" maps.py (Python) – generuje 1-bitowe kafelki map: drogi z OpenStreetMap, poziomice z modelu "
       "terenu Copernicus GLO-30.", "Generator map:")
bullet(" ui_sim – uruchamia ekrany odbiornika na PC i zapisuje je jako obrazy.", "Symulator ekranów:")

# ======================================================================= 3. mechanical
doc.add_heading("3. Dokumentacja mechaniczna", 1)
para("Obudowa odbiornika została zaprojektowana w programie CAD i wydrukowana w technologii FDM.")
todo("Wstaw zrzuty ekranu modelu 3D obudowy (widok ogólny, przekrój / rozstrzelenie, wymiary) i zdjęcie wydruku. "
     "Podaj nazwę programu CAD i materiał (np. PLA / PETG).")
for cap in ("Rys. 4. Model 3D obudowy odbiornika – widok ogólny", "Rys. 5. Model 3D – rozmieszczenie modułów",
            "Rys. 6. Wydrukowana obudowa"):
    p = doc.add_paragraph("\n\n[ miejsce na rysunek ]\n\n")
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    c = doc.add_paragraph(cap)
    c.alignment = WD_ALIGN_PARAGRAPH.CENTER
    c.runs[0].italic = True

# ======================================================================= 4. schematic
doc.add_heading("4. Schemat elektroniczny", 1)
doc.add_heading("4.1. Odbiornik", 2)
figure("schemat_odbiornik.png", "Rys. 7. Schemat połączeń odbiornika (ESP32 DevKit)")
table([("GPIO", "Urządzenie", "Sygnał", "Magistrala"),
       ("13 / 12 / 14", "e-papier i karta SD", "MOSI / MISO / SCK", "HSPI (SPI2)"),
       ("4", "e-papier", "CS", "HSPI"), ("33", "e-papier", "DC", "–"), ("32", "e-papier", "RST", "–"),
       ("34", "e-papier", "BUSY (tylko wejście)", "–"), ("15", "karta SD", "CS", "HSPI"),
       ("23 / 19 / 18", "LoRa SX1278", "MOSI / MISO / SCK", "VSPI (SPI3)"), ("5", "LoRa SX1278", "NSS", "VSPI"),
       ("36", "LoRa SX1278", "DIO0 – koniec nadawania / odbioru", "–"), ("–", "LoRa SX1278", "RST niepodłączony", "–"),
       ("21 / 22", "barometr BMP280", "SDA / SCL", "I²C"), ("35", "GPS", "TX GPS → RX ESP", "UART2"),
       ("2", "GPS", "RX GPS ← TX ESP (tryb oszczędzania)", "UART2"),
       ("27 / 26 / 25", "enkoder", "A / B / przycisk", "–"), ("16 / 17", "przyciski 1 / 2", "do GND", "–")],
      widths=(2.8, 3.5, 6.5, 3.2))
para("Uwagi projektowe:", None)
bullet(" e-papier i karta SD dzielą jedną magistralę SPI (osobne linie CS), LoRa ma własną – transmisja radiowa "
       "nie czeka na odświeżanie ekranu.", "Dwie magistrale SPI:")
bullet(" UART0 (GPIO1/3) to konsola USB i wgrywanie firmware; GPS na UART0 przestawiał konsolę na 9600 bodów "
       "i trzeba go było odłączać przy wgrywaniu.", "GPS na UART2, nie na UART0:")
bullet(" GPIO34–36 są tylko wejściami – użyte do sygnałów wejściowych (BUSY, DIO0, RX GPS).",
       "Piny tylko-wejściowe:")
bullet(" GPIO12 (MISO karty) musi być w stanie niskim przy starcie ESP32, inaczej ustawia napięcie flash "
       "na 1,8 V; GPIO2 musi być niski przy wgrywaniu.", "Piny konfiguracyjne (strapping):")
bullet(" przyciski i enkoder zwierają do GND, podciąganie wewnętrzne ESP32.", "Wejścia:")
bullet(" akumulator Li-ion → moduł ładowania → przetwornica step-up 5 V → wejście 5 V płytki ESP32 i czytnik "
       "kart SD. Czytnik SD nie działał stabilnie przy niższym napięciu, dlatego potrzebna jest przetwornica.",
       "Zasilanie:")
doc.add_heading("4.2. Bunkier (nadajnik)", 2)
figure("schemat_bunkier.png", "Rys. 8. Schemat połączeń bunkra", width_cm=14)
table([("GPIO", "Urządzenie", "Sygnał"),
       ("23 / 19 / 18", "LoRa SX1278", "MOSI / MISO / SCK (VSPI)"), ("5", "LoRa SX1278", "NSS"),
       ("36", "LoRa SX1278", "DIO0 – koniec nadawania"), ("21 / 22", "OLED SH1106", "SDA / SCL (I²C)"),
       ("2", "dioda LED płytki", "świeci w czasie nadawania"), ("USB", "zasilanie 5 V", "i konsola konfiguracji")],
      widths=(3, 4.5, 8.5))
para("Połączenie LoRa identyczne jak w odbiorniku – obie płytki są wymienne sprzętowo. Antena musi być "
     "podłączona przed nadawaniem (bez niej można uszkodzić SX1278). Bez podłączonego OLED bunkier działa normalnie.")

# ======================================================================= 5. manufacturing
doc.add_heading("5. Techniki wytwórcze", 1)
for title, s in [
    ("Prototypowanie na płytce stykowej. ",
     "Każdy moduł (e-papier, SD, GPS, LoRa, enkoder) był najpierw uruchamiany osobno na płytce stykowej z "
     "przewodami goldpin, z osobnym programem testowym i logowaniem każdego kroku startu przez port szeregowy."),
    ("Montaż na płytce uniwersalnej. ",
     "Po sprawdzeniu połączeń moduły zostały przylutowane do płytki uniwersalnej (lutowanie THT) i połączone "
     "przewodami. Złącza goldpin pozwalają wymienić moduł bez rozlutowywania."),
    ("Obudowa z druku 3D. ",
     "Obudowa odbiornika została zaprojektowana w CAD z otworami na ekran, enkoder, przyciski, antenę i złącze USB, "
     "a następnie wydrukowana w technologii FDM."),
    ("Zasilanie. ",
     "Odbiornik zasilany jest z akumulatora Li-ion z modułem ładowania i przetwornicą step-up 5 V (czytnik kart SD "
     "wymaga 5 V) – działa bez sieci energetycznej. E-papier pobiera prąd tylko przy zmianie obrazu, a GPS pracuje "
     "w trybie oszczędzania energii. Bunkry w prototypie zasilane są z USB 5 V (zasilacz lub powerbank)."),
    ("Oprogramowanie. ",
     "Firmware w C++ (ESP-IDF, PlatformIO). Wspólna biblioteka protokołu jest używana przez nadajnik i odbiornik "
     "i da się ją testować na PC. Mapy generuje skrypt Python z otwartych danych (OpenStreetMap, Copernicus) "
     "i zapisuje na kartę SD jako 1-bitowe kafelki."),
]:
    para(s, title)
todo("Opisz, jak połączyliście elementy z obudową (śruby, wcisk, klej, zatrzaski) i ile trwał wydruk.")

# ======================================================================= 6. usage
doc.add_heading("6. Uruchomienie i obsługa", 1)
doc.add_heading("6.1. Bunkier", 2)
para("Wgranie firmware: pio run -t upload (katalog esp_bunker_beacon), następnie pio device monitor (115200 bodów). "
     "Każda zmiana od razu pojawia się na ekranie OLED. Komendy konsoli (zapis od razu w pamięci flash):")
table([("Komenda", "Działanie"), ("id N", "ID bunkra 1–255 (inne na każdym bunkrze)"),
       ("pos LAT LON", "pozycja bunkra w stopniach"), ("add TYP DX DY", "zagrożenie TUNEL / WODA / OGIEN / GAZ, "
                                                                        "DX m na wschód, DY m na północ"),
       ("del N / clear", "usunięcie jednego / wszystkich zagrożeń"), ("period MS", "odstęp między ramkami (≥ 1000)"),
       ("send / status", "wyślij ramkę teraz / pokaż ustawienia")], widths=(4, 12.5))
doc.add_heading("6.2. Odbiornik", 2)
para("Menu kafelkowe: NAWIGACJA (drogi + cel), TEREN (poziomice), GPS ON/OFF, EKRAN (orientacja). Obrót enkodera – "
     "wybór / przesuwanie mapy / zoom, klik – opcje, przycisk 1 – powrót do menu, przycisk 2 – moja pozycja. "
     "Na karcie SD (FAT32) muszą być pliki map terrain_zN.bin i roads_zN.bin wygenerowane skryptem maps.py.")
doc.add_heading("6.3. Kalibracja odległości z RSSI", 2)
para("Stanąć 1 m od bunkra i odczytać RSSI z logu odbiornika → LORA_RSSI_AT_1M. Następnie w znanej odległości "
     "(np. 50 m) dobrać LORA_PATH_LOSS_N (2 – otwarta przestrzeń, 3–4 – budynki / podziemia), aż szacowana "
     "odległość w logu zgadza się z rzeczywistą.")

# ======================================================================= 7. limits
doc.add_heading("7. Ograniczenia prototypu i dalszy rozwój", 1)
bullet(" prototyp ma 2 bunkry, a trilateracja wymaga co najmniej 3 – oprogramowanie jest gotowe, przy 2 bunkrach "
       "odbiornik rysuje okręgi szacowanej odległości.", "Liczba bunkrów:")
bullet(" RSSI zależy od otoczenia; model wymaga kalibracji w miejscu użycia.", "Dokładność odległości:")
bullet(" zagrożenia są dziś wprowadzane z konsoli. Kolejny krok to czujniki w bunkrze (gaz, dym, temperatura, "
       "woda) wywołujące setIncidents().", "Wykrywanie zagrożeń:")
bullet(" bunkry w prototypie są zasilane z USB; docelowo akumulator z panelem słonecznym.", "Zasilanie bunkrów:")
bullet(" wysokość z barometru zależy od pogody (1 hPa ≈ 8 m); dla dokładności w metrach trzeba podać aktualne "
       "ciśnienie na poziomie morza (SEA_LEVEL_HPA).", "Wysokość z barometru:")
bullet(" wiadomości zwrotne od użytkownika (SOS, stan zapasów), nawigacja do najbliższego bezpiecznego bunkra "
       "z omijaniem zagrożeń.", "Rozwój:")

out = os.path.join(HERE, "dokumentacja_ONYKS.docx")
doc.save(out)
print("saved", out)
