# Builds the final presentation (BHL 2026, Hardware): prezentacja_ONYKS.pptx
#   python diagrams.py && python build_pptx.py
# Grey boxes "[WSTAW ...]" = place for photos / video: right click -> Change picture, or delete and insert.
import os
from pptx import Presentation
from pptx.util import Inches, Pt, Emu
from pptx.dml.color import RGBColor
from pptx.enum.shapes import MSO_SHAPE
from pptx.enum.text import PP_ALIGN, MSO_ANCHOR

HERE = os.path.dirname(os.path.abspath(__file__))
IMG = os.path.join(HERE, "img")
TEAM = "Cyfrowa Banda Świrów ONYKS"

INK = RGBColor(0x1D, 0x27, 0x33)
ACC = RGBColor(0xD9, 0x62, 0x2B)
GREY = RGBColor(0x6B, 0x75, 0x82)
LIGHT = RGBColor(0xF2, 0xF4, 0xF7)
WHITE = RGBColor(0xFF, 0xFF, 0xFF)
FONT = "Calibri"

prs = Presentation()
prs.slide_width = Inches(13.333)
prs.slide_height = Inches(7.5)
BLANK = prs.slide_layouts[6]
W, H = 13.333, 7.5


def text(slide, x, y, w, h, content, size=20, color=INK, bold=False, align=PP_ALIGN.LEFT, anchor=MSO_ANCHOR.TOP,
         italic=False):
    tb = slide.shapes.add_textbox(Inches(x), Inches(y), Inches(w), Inches(h))
    tf = tb.text_frame
    tf.word_wrap = True
    tf.vertical_anchor = anchor
    tf.margin_left = tf.margin_right = Inches(0.05)
    lines = content if isinstance(content, list) else [content]
    for i, ln in enumerate(lines):
        p = tf.paragraphs[0] if i == 0 else tf.add_paragraph()
        p.alignment = align
        r = p.add_run()
        r.text = ln
        r.font.size = Pt(size)
        r.font.bold = bold
        r.font.italic = italic
        r.font.color.rgb = color
        r.font.name = FONT
    return tb


def bullets(slide, x, y, w, h, items, size=20, gap=8):
    """items: str or (str, level) or ('**bold** rest')."""
    tb = slide.shapes.add_textbox(Inches(x), Inches(y), Inches(w), Inches(h))
    tf = tb.text_frame
    tf.word_wrap = True
    for i, it in enumerate(items):
        s, lvl = (it, 0) if isinstance(it, str) else it
        p = tf.paragraphs[0] if i == 0 else tf.add_paragraph()
        p.space_after = Pt(gap)
        mark = "▪  " if lvl == 0 else "–  "
        r0 = p.add_run()
        r0.text = ("      " * lvl) + mark
        r0.font.size = Pt(size - 2 * lvl)
        r0.font.color.rgb = ACC if lvl == 0 else GREY
        r0.font.name = FONT
        parts = s.split("**")
        for k, part in enumerate(parts):
            if not part:
                continue
            r = p.add_run()
            r.text = part
            r.font.size = Pt(size - 2 * lvl)
            r.font.bold = k % 2 == 1
            r.font.color.rgb = INK
            r.font.name = FONT
    return tb


def rect(slide, x, y, w, h, fill, line=None, shape=MSO_SHAPE.RECTANGLE):
    s = slide.shapes.add_shape(shape, Inches(x), Inches(y), Inches(w), Inches(h))
    s.fill.solid()
    s.fill.fore_color.rgb = fill
    if line is None:
        s.line.fill.background()
    else:
        s.line.color.rgb = line
        s.line.width = Pt(1.25)
    s.shadow.inherit = False
    return s


def placeholder(slide, x, y, w, h, label):
    s = rect(slide, x, y, w, h, LIGHT, RGBColor(0xB8, 0xC0, 0xCA))
    s.line.dash_style = 4
    tf = s.text_frame
    tf.word_wrap = True
    p = tf.paragraphs[0]
    p.alignment = PP_ALIGN.CENTER
    r = p.add_run()
    r.text = label
    r.font.size = Pt(16)
    r.font.color.rgb = GREY
    r.font.name = FONT
    return s


def picture(slide, name, x, y, w=None, h=None):
    path = os.path.join(IMG, name)
    kw = {}
    if w:
        kw["width"] = Inches(w)
    if h:
        kw["height"] = Inches(h)
    pic = slide.shapes.add_picture(path, Inches(x), Inches(y), **kw)
    return pic


def center_picture(slide, name, y, max_w, max_h):
    pic = picture(slide, name, 0, y, w=max_w)
    if pic.height > Inches(max_h):
        ratio = Inches(max_h) / pic.height
        pic.height = Inches(max_h)
        pic.width = int(pic.width * ratio)
    pic.left = int((prs.slide_width - pic.width) / 2)
    return pic


page = [0]


def slide(title, notes, kicker=None):
    s = prs.slides.add_slide(BLANK)
    page[0] += 1
    rect(s, 0, 0, 0.18, H, ACC)
    if kicker:
        text(s, 0.6, 0.35, 11, 0.4, kicker.upper(), size=13, color=ACC, bold=True)
    text(s, 0.6, 0.62, 12.2, 0.9, title, size=32, bold=True)
    text(s, 0.6, 7.0, 8, 0.35, TEAM + "  ·  BHL 2026 – Hardware", size=11, color=GREY)
    text(s, 11.9, 7.0, 0.9, 0.35, str(page[0]), size=11, color=GREY, align=PP_ALIGN.RIGHT)
    s.notes_slide.notes_text_frame.text = notes
    return s


# ======================================================================= 1. title
s = prs.slides.add_slide(BLANK)
page[0] += 1
rect(s, 0, 0, W, H, INK)
rect(s, 0, 0, 0.35, H, ACC)
text(s, 1.0, 1.55, 11, 0.5, "BEST HACKING LEAGUE 2026  ·  KATEGORIA HARDWARE", size=16, color=ACC, bold=True)
text(s, 1.0, 2.1, 11.5, 1.5, "ONYKS – sieć bunkrów LoRa", size=54, color=WHITE, bold=True)
text(s, 1.0, 3.2, 11.5, 1.2, "i nawigator off-grid z mapą offline na e-papierze", size=30, color=RGBColor(0xC8, 0xD0, 0xDA))
text(s, 1.0, 4.55, 11.5, 1.0, ["Gdzie jest najbliższy schron i co mi zagraża –",
                               "bez sieci komórkowej, internetu i pewnego GPS."], size=20,
     color=RGBColor(0xC8, 0xD0, 0xDA), italic=True)
text(s, 1.0, 6.2, 11, 0.5, TEAM, size=20, color=WHITE, bold=True)
s.notes_slide.notes_text_frame.text = (
    "(~20 s) Dzień dobry, jesteśmy drużyna Cyfrowa Banda Świrów ONYKS. Pokażemy system, który działa "
    "całkowicie off-grid: bunkry nadają przez LoRa swoją pozycję i zagrożenia wokół, a przenośny odbiornik "
    "pokazuje je na mapie offline – także gdy GPS jest zagłuszany.")

# ======================================================================= 2. problem
s = slide("Off-grid: brak infrastruktury, a zagrożenia rosną",
          "(~45 s) Problem: w kryzysie (wojna, katastrofa, blackout) znika sieć komórkowa, internet i prąd. "
          "GPS bywa celowo zagłuszany albo fałszowany – nawigacja w telefonie przestaje działać lub kłamie. "
          "Ludzie muszą wiedzieć, gdzie jest schron i czego unikać po drodze: pożaru, gazu, zalania, zawalonego tunelu.",
          kicker="Problem")
bullets(s, 0.6, 1.75, 6.4, 4.8, [
    "**Brak sieci** – nie działa telefonia, internet, mapy online",
    "**GPS zagłuszany lub fałszowany** – nawigacja nie działa albo pokazuje złą pozycję",
    "**Brak zasilania** z sieci – urządzenia muszą długo pracować na baterii",
    "**Ludzie nie wiedzą:**",
    ("gdzie jest najbliższy schron / bunkier", 1),
    ("gdzie jest pożar, gaz, zalanie, zawalony tunel", 1),
], size=21)
rect(s, 7.5, 1.85, 5.2, 4.6, LIGHT)
text(s, 7.8, 2.05, 4.7, 0.4, "ZADANIE BHL", size=13, color=ACC, bold=True)
text(s, 7.8, 2.45, 4.7, 4.0, [
    "Prototyp urządzenia lub rozproszonego systemu sprzętowego, który wspiera przetrwanie, "
    "monitoring zagrożeń, komunikację lub zarządzanie zasobami w warunkach odcięcia od "
    "zewnętrznej infrastruktury (Off-Grid).",
    "",
    "Platforma: Arduino / Raspberry Pi / zamiennik · min. 2 czujniki · min. 1 element wykonawczy "
    "lub moduł komunikacji bezprzewodowej."], size=15, color=INK)

# ======================================================================= 3. solution
s = slide("Rozproszony system: bunkry nadają, odbiornik prowadzi",
          "(~45 s) Rozwiązanie składa się z dwóch rodzajów urządzeń. Bunkry – stałe nadajniki LoRa – co kilka sekund "
          "wysyłają swój identyfikator, pozycję i listę zagrożeń wokół. Odbiornik użytkownika odbiera je bez żadnej "
          "infrastruktury i rysuje na mapie, która jest zapisana offline na karcie SD. Zasięg LoRa to setki metrów "
          "do kilku kilometrów, bez sieci.",
          kicker="Rozwiązanie")
center_picture(s, "architektura.png", 1.65, 11.6, 4.6)
text(s, 0.6, 6.35, 12.2, 0.5, "Prototyp: 2 bunkry + 1 odbiornik na ESP32  ·  odbiornik na akumulatorze Li-ion, bunkry z USB",
     size=17, color=GREY, align=PP_ALIGN.CENTER)

# ======================================================================= 4. how it works
s = slide("Zasada działania",
          "(~50 s) Krok po kroku: 1) każdy bunkier ma ustawione ID, pozycję i zagrożenia – zapisane w pamięci flash. "
          "2) Co około 5 sekund (plus losowe opóźnienie, żeby bunkry się nie zagłuszały) nadaje ramkę LoRa. "
          "3) Odbiornik zapamiętuje bunkry, mierzy siłę sygnału RSSI i rysuje na mapie bunkry i zagrożenia. "
          "4) Pozycję użytkownika daje GPS, a gdy jest zagłuszony – bunkry.",
          kicker="Jak to działa")
steps = [
    ("1", "Bunkier zna siebie", "ID, pozycja i zagrożenia (typ + przesunięcie w metrach) zapisane w pamięci flash"),
    ("2", "Nadaje przez LoRa", "co ~5 s + losowo 0–1 s, 433 MHz; limit 10% czasu nadawania pilnowany w firmware"),
    ("3", "Odbiornik rysuje", "bunkry (kwadrat B1, B2) i zagrożenia (krzyżyk OGIEN, GAZ, WODA, TUNEL) na mapie offline"),
    ("4", "Pozycja zawsze jest", "GPS → bunkry (RSSI) → ostatnia pewna; wykrywa zagłuszanie i fałszowanie GPS"),
]
for i, (n, t, d) in enumerate(steps):
    x = 0.6 + i * 3.1
    rect(s, x, 1.9, 2.85, 4.4, LIGHT)
    c = rect(s, x + 0.25, 2.15, 0.75, 0.75, ACC, shape=MSO_SHAPE.OVAL)
    text(s, x + 0.25, 2.15, 0.75, 0.75, n, size=26, color=WHITE, bold=True, align=PP_ALIGN.CENTER,
         anchor=MSO_ANCHOR.MIDDLE)
    text(s, x + 0.25, 3.1, 2.4, 0.9, t, size=21, bold=True)
    text(s, x + 0.25, 3.95, 2.45, 2.3, d, size=16, color=INK)

# ======================================================================= 5. receiver
s = slide("Odbiornik użytkownika",
          "(~50 s) Odbiornik to ESP32 z e-papierem 2,9 cala – e-papier pobiera prąd tylko przy zmianie obrazu, więc "
          "bateria wystarcza na długo. Mapy (drogi i poziomice terenu) generujemy z OpenStreetMap i modelu terenu "
          "Copernicus i wgrywamy na kartę SD – zero internetu. Sterowanie enkoderem i dwoma przyciskami. "
          "GPS NEO-8M w trybie oszczędzania energii. LoRa tylko odbiera. Barometr BMP280 daje wysokość (przydaje się "
          "na mapie poziomic) i trend ciśnienia: spadek o 3 hPa w 3 godziny to ostrzeżenie przed burzą – prognoza "
          "pogody bez internetu. Zasilanie: akumulator Li-ion i przetwornica 5 V (czytnik SD potrzebuje 5 V).",
          kicker="Urządzenie 1")
bullets(s, 0.6, 1.75, 6.6, 5.0, [
    "**Mapa offline** z karty SD: drogi (OpenStreetMap) i poziomice (Copernicus GLO-30), kilka poziomów zoomu",
    "**E-papier 2,9\"** – prąd tylko przy zmianie obrazu, czytelny w słońcu",
    "**Nawigacja do celu**: flaga, kompas, odległość",
    "**LoRa RX**: bunkry i zagrożenia na mapie, RSSI → odległość",
    "**GPS NEO-8M** w trybie Power Save; wykrywanie zagłuszania",
    "**Barometr BMP280**: ciśnienie, wysokość, ostrzeżenie przed burzą",
    "**Enkoder + 2 przyciski** · akumulator Li-ion + przetwornica 5 V",
], size=17, gap=6)
placeholder(s, 7.5, 1.8, 5.2, 4.7, "[WSTAW ZDJĘCIE ODBIORNIKA\nz mapą i bunkrami na ekranie]")

# ======================================================================= 6. beacon
s = slide("Nadajnik bunkra",
          "(~40 s) Bunkier to ESP32 z modułem LoRa SX1278 i ekranem OLED, zasilany z USB. Na ekranie widać ID bunkra, "
          "pozycję, liczbę wysłanych ramek, odliczanie do następnej i listę zagrożeń – w czasie nadawania pojawia się "
          "NADAJE. Jeden firmware dla wszystkich bunkrów: ID, pozycję i zagrożenia ustawia się przez port szeregowy, "
          "zapis w pamięci flash. Konsola zastępuje system wykrywania zagrożeń – w docelowym systemie czujniki bunkra "
          "wywołują w kodzie funkcję setIncidents / addIncident.",
          kicker="Urządzenie 2")
bullets(s, 0.6, 1.75, 6.6, 5.0, [
    "**ESP32 + SX1278 433 MHz**, zasilanie z **USB 5 V**",
    "**OLED 1,3\"**: ID, pozycja, licznik ramek, odliczanie, lista zagrożeń",
    "**Jeden firmware** dla wszystkich bunkrów – konfiguracja z konsoli, zapis w pamięci flash",
    "Nadaje: **ID, pozycję, do 16 zagrożeń**",
    ("TUNEL · WODA · OGIEŃ · GAZ + przesunięcie w metrach", 1),
    "**Pasmo 433 MHz (UE)**: moc 10 dBm, maks. 10% czasu nadawania, losowe opóźnienie 0–1 s",
    "Gotowy punkt wpięcia czujników zagrożeń: **setIncidents()**",
], size=17, gap=6)
placeholder(s, 7.5, 1.8, 5.2, 4.7, "[WSTAW ZDJĘCIE BUNKRA\nz ekranem OLED]")

# ======================================================================= 7. protocol
s = slide("Protokół „Bunkier LoRa”",
          "(~35 s) Własny, zwarty protokół binarny: 12 bajtów nagłówka i 5 bajtów na każde zagrożenie. Pozycja jako "
          "liczba całkowita ×10^7, czyli dokładność około centymetra. Zagrożenie to typ i przesunięcie w metrach od "
          "bunkra. Ramka z dwoma zagrożeniami to 22 bajty, około 0,2 s w eterze. Numer sekwencyjny pozwala liczyć "
          "zgubione pakiety. Wszyscy nadają z tą samą mocą – to warunek liczenia odległości z RSSI.",
          kicker="Komunikacja")
center_picture(s, "ramka.png", 1.75, 12.0, 2.6)
bullets(s, 0.6, 4.55, 6.0, 2.3, [
    "**433 MHz · BW 125 kHz · SF9 · CR 4/7**",
    "Moc **10 dBm** – taka sama we wszystkich bunkrach",
    "Prywatne słowo synchronizacji",
], size=17, gap=5)
bullets(s, 6.9, 4.55, 6.0, 2.3, [
    "Ramka: **12 B + 5 B** na zagrożenie",
    "2 zagrożenia = 22 B ≈ **0,2 s** w eterze",
    "Numer sekwencyjny → liczenie zgubionych pakietów",
], size=17, gap=5)

# ======================================================================= 8. GPS jamming
s = slide("Odporność na zagłuszanie i fałszowanie GPS",
          "(~50 s) Odbiornik nie ufa ślepo GPS. Gdy fix nie odświeżył się od 5 sekund, uznajemy go za utracony. "
          "Gdy pozycja skacze szybciej niż 70 m/s albo różni się od pozycji z bunkrów o ponad 300 m – GPS jest "
          "podejrzany i na ekranie pojawia się GPS ZAKLOCONY. Wtedy pozycję daje trilateracja z RSSI bunkrów – "
          "do tego potrzebne są co najmniej 3 bunkry. Nasz prototyp ma 2, więc pokazujemy okręgi szacowanej "
          "odległości od każdego bunkra; użytkownik jest na ich przecięciu.",
          kicker="Bezpieczeństwo")
center_picture(s, "pozycja.png", 1.7, 11.8, 2.9)
bullets(s, 0.6, 4.75, 12.2, 2.1, [
    "Odległość z RSSI: model log-distance + **mediana z 7 pomiarów** na bunkier (odporność na zakłócenia)",
    "**≥ 3 bunkry** → trilateracja metodą najmniejszych kwadratów → pozycja bez GPS",
    "**2 bunkry (nasz prototyp)** → okręgi odległości wokół bunkrów na mapie",
], size=18, gap=6)

# ======================================================================= 9. schematic
s = slide("Schemat elektroniczny",
          "(~25 s) Schemat połączeń odbiornika. E-papier i karta SD dzielą magistralę HSPI, LoRa ma osobną VSPI, "
          "GPS jest na UART2, a nie na UART0, żeby nie kolidował z wgrywaniem i konsolą. Barometr na I²C. Zasilanie "
          "z akumulatora przez przetwornicę 5 V. Bunkier: ESP32, LoRa, OLED na I²C i dioda – szczegóły w dokumentacji.",
          kicker="Elektronika – odbiornik")
center_picture(s, "schemat_odbiornik.png", 1.55, 12.0, 5.35)

# ======================================================================= 10. build
s = slide("Wykonanie prototypu",
          "(~40 s) Prototyp powstawał etapami: najpierw płytka stykowa – testy każdego modułu osobno, potem moduły "
          "przylutowane na płytce uniwersalnej, a całość w obudowie wydrukowanej w 3D. Odbiornik zasilany z akumulatora "
          "Li-ion przez przetwornicę podnoszącą do 5 V – czytnik kart SD nie działał stabilnie bez 5 V. Bunkry "
          "zasilane z USB. Oprogramowanie: ESP-IDF w PlatformIO, własne biblioteki – sterownik e-papieru, mapy, GPS, LoRa; "
          "generator map w Pythonie i symulator ekranów na PC.",
          kicker="Techniki wytwórcze")
for i, (t, d) in enumerate([("Płytka stykowa", "testy modułów i oprogramowania"),
                            ("Płytka uniwersalna", "lutowanie modułów, przewody"),
                            ("Obudowa – druk 3D", "projekt CAD, druk FDM"),
                            ("Zasilanie", "Li-ion + przetwornica 5 V")]):
    x = 0.6 + i * 3.1
    rect(s, x, 1.75, 2.85, 1.25, LIGHT)
    text(s, x + 0.2, 1.85, 2.5, 0.5, t, size=18, bold=True)
    text(s, x + 0.2, 2.3, 2.5, 0.6, d, size=14, color=GREY)
placeholder(s, 0.6, 3.25, 3.95, 3.5, "[ZDJĘCIE: płytka stykowa]")
placeholder(s, 4.7, 3.25, 3.95, 3.5, "[ZDJĘCIE: płytka uniwersalna]")
placeholder(s, 8.8, 3.25, 3.95, 3.5, "[ZRZUT CAD / wydruk 3D obudowy]")

# ======================================================================= 11. requirements
s = slide("Spełnienie wymagań zadania",
          "(~30 s) Wymagania zadania: platforma – ESP32 jako zamiennik Arduino; czujniki – odbiornik GPS, który ustala "
          "nasze położenie, i barometr BMP280; komunikacja bezprzewodowa – LoRa 433 MHz; off-grid – mapy offline, "
          "akumulator, brak sieci.",
          kicker="Wymagania")
rows = [("Wymaganie", "Nasze rozwiązanie"),
        ("Platforma (Arduino / RPi / zamiennik)", "ESP32 DevKit (ESP-IDF) – 3 sztuki"),
        ("Min. 2 różne czujniki", "GPS NEO-8M (pozycja) · barometr BMP280 (ciśnienie, wysokość, burza)"),
        ("Element wykonawczy lub moduł bezprzewodowy", "LoRa SX1278 433 MHz (nadawanie i odbiór) · e-papier, OLED, LED"),
        ("Off-grid", "mapy offline na SD, akumulator Li-ion, łączność bez infrastruktury"),
        ("Rozproszony system", "2 bunkry (nadajniki) + odbiornik, wspólny protokół")]
tbl = s.shapes.add_table(len(rows), 2, Inches(0.6), Inches(1.8), Inches(12.1), Inches(4.6)).table
tbl.columns[0].width = Inches(4.6)
tbl.columns[1].width = Inches(7.5)
for r, (a, b) in enumerate(rows):
    for c, v in enumerate((a, b)):
        cell = tbl.cell(r, c)
        cell.text = v
        cell.vertical_anchor = MSO_ANCHOR.MIDDLE
        cell.fill.solid()
        cell.fill.fore_color.rgb = INK if r == 0 else (LIGHT if r % 2 else WHITE)
        p = cell.text_frame.paragraphs[0]
        p.runs[0].font.size = Pt(18)
        p.runs[0].font.name = FONT
        p.runs[0].font.bold = r == 0 or c == 0
        p.runs[0].font.color.rgb = WHITE if r == 0 else INK

# ======================================================================= 12. demo
s = slide("Demo",
          "(~60 s) Film / pokaz na żywo: bunkry nadają (miga dioda, na OLED napis NADAJE), na odbiorniku pojawiają się kwadraty B1 i B2 "
          "oraz krzyżyki zagrożeń, napis LORA: 2 BUNKRY, okręgi odległości. Pokazać nawigację do celu i zoom. "
          "Film wysyłamy też osobno w mailu.",
          kicker="Działanie")
placeholder(s, 1.6, 1.7, 10.1, 5.0, "[WSTAW FILM Z DEMO]\nWstaw → Wideo → To urządzenie\n(film wyślij też osobno w mailu)")

# ======================================================================= 13. limits / future
s = slide("Ograniczenia i dalszy rozwój",
          "(~35 s) Uczciwie: mamy 2 bunkry, więc trilateracja – pozycja z samych bunkrów – wymaga trzeciego. "
          "Odległość z RSSI trzeba skalibrować w terenie. Zagrożenia w bunkrze wpisujemy dziś z konsoli – "
          "kolejny krok to czujniki gazu, dymu, temperatury i wody w bunkrze podpięte do gotowej funkcji setIncidents.",
          kicker="Co dalej")
text(s, 0.6, 1.75, 5.9, 0.5, "Ograniczenia prototypu", size=22, bold=True, color=ACC)
bullets(s, 0.6, 2.35, 5.9, 4.3, [
    "**2 bunkry** – trilateracja wymaga ≥ 3 (oprogramowanie jest gotowe)",
    "Odległość z RSSI **wymaga kalibracji** w terenie (2 parametry)",
    "Zagrożenia w bunkrze wpisywane **z konsoli**",
    "Bunkry zasilane **z USB** – docelowo akumulator / panel słoneczny",
], size=18)
text(s, 6.9, 1.75, 5.9, 0.5, "Dalszy rozwój", size=22, bold=True, color=ACC)
bullets(s, 6.9, 2.35, 5.9, 4.3, [
    "**Czujniki w bunkrze**: gaz, dym, temperatura, woda → automatyczne zagrożenia",
    "**Więcej bunkrów** → pozycja bez GPS",
    "**Wiadomości zwrotne** od użytkownika (SOS, stan zapasów)",
    "Nawigacja do **najbliższego bezpiecznego bunkra** z omijaniem zagrożeń",
], size=18)

# ======================================================================= 14. thanks
s = prs.slides.add_slide(BLANK)
page[0] += 1
rect(s, 0, 0, W, H, INK)
rect(s, 0, 0, 0.35, H, ACC)
text(s, 1.0, 2.4, 11, 1.2, "Dziękujemy!", size=60, color=WHITE, bold=True)
text(s, 1.0, 3.6, 11, 0.8, "Pytania?", size=32, color=ACC, bold=True)
text(s, 1.0, 6.2, 11, 0.5, TEAM + "  ·  ONYKS – sieć bunkrów LoRa", size=18, color=RGBColor(0xC8, 0xD0, 0xDA))
s.notes_slide.notes_text_frame.text = "Q&A – 5 minut."

out = os.path.join(HERE, "prezentacja_ONYKS.pptx")
prs.save(out)
print("saved", out, "-", page[0], "slides")
