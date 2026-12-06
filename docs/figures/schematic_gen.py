#!/usr/bin/env python3
"""Generates the wiring schematics (TikZ / circuitikz) of the receiver and the bunker
from the pin assignment in esp_remote_device/include/pins.h and esp_bunker_beacon/include/pins.h.

    python3 schematic_gen.py          -> schemat_odbiornik.tex, schemat_bunkier.tex (in this folder)

Style: net labels. A wire ends in a label with the net name; every pin with the same label is
connected (as in KiCad global labels). The ESP32 DevKit pins are drawn in their physical order.
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent

# ESP32 DevKit (30 pins, ESP-WROOM-32, CP2102) - physical order, top (antenna) to bottom (USB)
LEFT = [("EN", "EN"), ("VP", "36"), ("VN", "39"), ("D34", "34"), ("D35", "35"), ("D32", "32"), ("D33", "33"),
        ("D25", "25"), ("D26", "26"), ("D27", "27"), ("D14", "14"), ("D12", "12"), ("D13", "13"),
        ("GND", ""), ("VIN", "")]
RIGHT = [("D23", "23"), ("D22", "22"), ("TX0", "1"), ("RX0", "3"), ("D21", "21"), ("D19", "19"), ("D18", "18"),
         ("D5", "5"), ("TX2", "17"), ("RX2", "16"), ("D4", "4"), ("D2", "2"), ("D15", "15"), ("GND", ""),
         ("3V3", "")]

PITCH = 0.58       # ESP32 pin pitch [cm]
MPITCH = 0.42      # module pin pitch [cm]
POWER = {"+5V", "+3V3", "GND"}


def esc(s):
    return s.replace("_", r"\_").replace("#", r"\#")


def net(x, y, name, anchor):
    """net label at (x, y); anchor east = label left of the point, west = right of it."""
    style = "pwr" if name in POWER else "net"
    return rf"\node[{style}, anchor={anchor}] at ({x:.2f},{y:.2f}) {{{esc(name)}}};" + "\n"


def esp32(nets_left, nets_right, x0=0.0, top=4.3, title="ESP32 DevKit"):
    w = 1.75
    n = len(LEFT)
    bottom = top - PITCH * (n - 1)
    out = [rf"\draw[esp] ({x0 - w:.2f},{top + 0.75:.2f}) rectangle ({x0 + w:.2f},{bottom - 0.45:.2f});",
           rf"\node[font=\small\bfseries, text=white] at ({x0:.2f},{top + 0.42:.2f}) {{{title}}};",
           rf"\node[font=\tiny, text=white!80!black] at ({x0:.2f},{top + 0.12:.2f}) {{ESP32-WROOM-32}};",
           rf"\node[font=\tiny, text=white!80!black, align=center] at ({x0:.2f},{bottom - 0.12:.2f}) {{USB (CP2102)}};"]
    for side, pins, nets in (("L", LEFT, nets_left), ("R", RIGHT, nets_right)):
        sgn = -1 if side == "L" else 1
        for i, (pin, gpio) in enumerate(pins):
            y = top - 0.35 - PITCH * i
            px = x0 + sgn * w
            lab = pin if not gpio or pin == f"D{gpio}" else f"{pin} ({gpio})"
            out.append(rf"\node[pinl, text=white, anchor={'west' if side == 'L' else 'east'}] at "
                       rf"({px - sgn * 0.08:.2f},{y:.2f}) {{{esc(lab)}}};")
            name = nets.get(pin)
            if name is None:
                continue
            ex = px + sgn * 0.75
            out.append(rf"\draw[wire] ({px:.2f},{y:.2f}) -- ({ex:.2f},{y:.2f});")
            out.append(rf"\fill ({px:.2f},{y:.2f}) circle (1.1pt);")
            if name == "n.c.":
                out.append(rf"\node[font=\tiny, anchor={'east' if side == 'L' else 'west'}] at ({ex:.2f},{y:.2f}) {{n.c.}};")
            else:
                out.append(net(ex, y, name, "east" if side == "L" else "west"))
    return "\n".join(out) + "\n"


def module(x, top, title, sub, pins, side, width=3.0):
    """Module box; pins on the side facing the ESP32 (side 'R' = pins on the right edge)."""
    h = 0.62 + MPITCH * len(pins)
    x1, x2 = (x - width, x) if side == "R" else (x, x + width)
    out = [rf"\draw[mod] ({x1:.2f},{top:.2f}) rectangle ({x2:.2f},{top - h:.2f});",
           rf"\node[font=\scriptsize\bfseries, anchor=north, align=center] at ({(x1 + x2) / 2:.2f},{top - 0.04:.2f}) {{{title}}};"]
    if sub:
        out.append(rf"\node[font=\tiny, anchor=north, align=center, text=black!65] at ({(x1 + x2) / 2:.2f},{top - 0.32:.2f}) {{{sub}}};")
    for i, (pin, name) in enumerate(pins):
        y = top - 0.62 - MPITCH * i - 0.12
        if side == "R":
            out.append(rf"\node[pinl, anchor=east] at ({x2 - 0.06:.2f},{y:.2f}) {{{esc(pin)}}};")
            if name:
                out.append(rf"\draw[wire] ({x2:.2f},{y:.2f}) -- ({x2 + 0.55:.2f},{y:.2f});")
                out.append(net(x2 + 0.55, y, name, "west") if name != "n.c." else
                           rf"\node[font=\tiny, anchor=west] at ({x2 + 0.55:.2f},{y:.2f}) {{n.c.}};" + "\n")
        else:
            out.append(rf"\node[pinl, anchor=west] at ({x1 + 0.06:.2f},{y:.2f}) {{{esc(pin)}}};")
            if name:
                out.append(rf"\draw[wire] ({x1:.2f},{y:.2f}) -- ({x1 - 0.55:.2f},{y:.2f});")
                out.append(net(x1 - 0.55, y, name, "east") if name != "n.c." else
                           rf"\node[font=\tiny, anchor=east] at ({x1 - 0.55:.2f},{y:.2f}) {{n.c.}};" + "\n")
    return "\n".join(out) + "\n", top - h


def button(x, y, name, label):
    """push button from a net label to ground (pins pulled up inside the ESP32)."""
    return (net(x, y, name, "east") +
            rf"\draw[wire] ({x:.2f},{y:.2f}) to[push button, l={{\tiny {label}}}] ({x + 1.6:.2f},{y:.2f}) "
            rf"-- ({x + 1.6:.2f},{y - 0.25:.2f}) node[ground, scale=0.6]{{}};" + "\n")


PREAMBLE = r"""% generated by figures/schematic_gen.py - edit the generator, not this file
\begin{circuitikz}[x=1cm, y=1cm, font=\scriptsize,
  esp/.style={draw=onyks, fill=onyks, rounded corners=2pt},
  mod/.style={draw=onyks, thick, fill=onyks!5, rounded corners=2pt},
  pinl/.style={font=\tiny\ttfamily, inner sep=1pt},
  wire/.style={draw=black!70, line width=0.5pt},
  net/.style={draw=onyks!70, fill=white, font=\tiny\ttfamily, inner sep=1.4pt, rounded corners=1pt},
  pwr/.style={draw=accent, fill=accent!12, font=\tiny\ttfamily\bfseries, inner sep=1.4pt, rounded corners=1pt},
  blk/.style={draw=onyks, thick, fill=onyks!5, rounded corners=2pt, align=center, font=\scriptsize, minimum height=0.9cm},
  arr/.style={-{Stealth[length=2mm]}, thick, accent},
]
"""


def receiver():
    nl = {"VP": "LORA_DIO0", "D34": "EPD_BUSY", "D35": "GPS_TXD", "D32": "EPD_RST", "D33": "EPD_DC",
          "D25": "ENC_SW", "D26": "ENC_DT", "D27": "ENC_CLK", "D14": "HSPI_SCK", "D12": "HSPI_MISO",
          "D13": "HSPI_MOSI", "GND": "GND", "VIN": "+5V"}
    nr = {"D23": "VSPI_MOSI", "D22": "I2C_SCL", "D21": "I2C_SDA", "D19": "VSPI_MISO", "D18": "VSPI_SCK",
          "D5": "LORA_NSS", "TX2": "BTN2", "RX2": "BTN1", "D4": "EPD_CS", "D2": "GPS_RXD", "D15": "SD_CS",
          "GND": "GND", "3V3": "+3V3"}
    s = PREAMBLE + esp32(nl, nr)
    # left column (pins on the right edge, facing the ESP32)
    xl = -6.2
    t, b = module(xl, 5.0, "E-papier 2,9''", "SSD1680, 296$\\times$128",
                  [("VCC", "+3V3"), ("GND", "GND"), ("DIN", "HSPI_MOSI"), ("CLK", "HSPI_SCK"), ("CS", "EPD_CS"),
                   ("DC", "EPD_DC"), ("RST", "EPD_RST"), ("BUSY", "EPD_BUSY")], "R")
    s += t
    t, b = module(xl, b - 0.35, "Czytnik microSD", "SPI, zasilanie 5 V",
                  [("VCC", "+5V"), ("GND", "GND"), ("MOSI", "HSPI_MOSI"), ("MISO", "HSPI_MISO"), ("SCK", "HSPI_SCK"),
                   ("CS", "SD_CS")], "R")
    s += t
    t, b = module(xl, b - 0.35, "Enkoder obrotowy", "z przyciskiem (KY-040)",
                  [("CLK (A)", "ENC_CLK"), ("DT (B)", "ENC_DT"), ("SW", "ENC_SW"), ("+", "+3V3"), ("GND", "GND")], "R")
    s += t
    # right column (pins on the left edge)
    xr = 6.2
    t, b = module(xr, 5.0, "LoRa SX1278", "433 MHz + antena",
                  [("3.3V", "+3V3"), ("GND", "GND"), ("MOSI", "VSPI_MOSI"), ("MISO", "VSPI_MISO"), ("SCK", "VSPI_SCK"),
                   ("NSS", "LORA_NSS"), ("DIO0", "LORA_DIO0"), ("RST", "n.c."), ("ANT", "")], "L")
    s += t
    s += rf"\draw[wire] ({xr + 3.0:.2f},{5.0 - 0.62 - MPITCH * 8 - 0.12:.2f}) -- ++(0.35,0) node[antenna, scale=0.6]{{}};" + "\n"
    t, b = module(xr, b - 0.35, "Odbiornik GPS", "u-blox NEO-6M/8M",
                  [("VCC", "+3V3"), ("GND", "GND"), ("TX", "GPS_TXD"), ("RX", "GPS_RXD")], "L")
    s += t
    t, b = module(xr, b - 0.35, "Barometr BMP280", "I\\textsuperscript{2}C, adres 0x76",
                  [("VCC", "+3V3"), ("GND", "GND"), ("SDA", "I2C_SDA"), ("SCL", "I2C_SCL")], "L")
    s += t
    s += button(xr + 0.9, b - 0.75, "BTN1", "B1 WSTECZ")
    s += button(xr + 0.9, b - 1.75, "BTN2", "B2 AKCJA")
    # power supply
    y = -8.2
    s += rf"""
\node[font=\scriptsize\bfseries, text=onyks, anchor=west] at (-9.4,{y + 0.95}) {{Zasilanie}};
\node[blk] (usb) at (-8.0,{y}) {{USB 5 V\\[-1pt]\tiny (ładowanie)}};
\node[blk] (chg) at (-4.6,{y}) {{Moduł ładowania\\[-1pt]\tiny Li-ion (TP4056)}};
\draw[wire] (-5.4,{y - 0.45}) -- (-5.4,{y - 1.3}) to[battery1, l_={{\tiny Li-ion 3,7 V}}] (-3.8,{y - 1.3}) -- (-3.8,{y - 0.45});
\node[font=\tiny, anchor=south west] at (-5.35,{y - 0.95}) {{B$-$}};
\node[font=\tiny, anchor=south east] at (-3.85,{y - 0.95}) {{B+}};
\node[blk] (boost) at (-0.6,{y}) {{Przetwornica\\[-1pt]\tiny step-up 5 V}};
\draw[arr] (usb) -- (chg);
\node[blk] (crank) at (-8.0,{y - 1.9}) {{Wajcha (korbka)\\[-1pt]\tiny silnik DC 6 V, 1:48}};
\draw[wire] (crank.east) -- (-6.4,{y - 1.9}) to[D*, l_={{\tiny Schottky}}] (-6.4,{y - 0.25});
\draw[arr] (-6.4,{y - 0.25}) -- (-5.9,{y - 0.25});
\draw[arr] (chg) -- node[above, font=\tiny]{{OUT}} (boost);
\draw[arr] (boost) -- (1.4,{y}) node[pwr, anchor=west]{{+5V}};
\node[font=\tiny, align=left, anchor=north west] at (1.4,{y - 0.25}) {{VIN ESP32,\\czytnik SD}};
\node[pwr, anchor=east] at (3.3,{y}) {{+5V}};
\node[blk] (reg) at (5.3,{y}) {{Stabilizator 3,3 V\\[-1pt]\tiny na płytce ESP32 (AMS1117)}};
\draw[arr] (3.3,{y}) -- (reg);
\draw[arr] (reg) -- (7.6,{y}) node[pwr, anchor=west]{{+3V3}};
\node[font=\tiny, align=left, anchor=north west] at (7.6,{y - 0.25}) {{e-papier, LoRa, GPS,\\BMP280, enkoder}};
"""
    s += r"\end{circuitikz}" + "\n"
    return s


def beacon():
    nl = {"VP": "LORA_DIO0", "GND": "GND", "VIN": "+5V"}
    nr = {"D23": "VSPI_MOSI", "D22": "I2C_SCL", "D21": "I2C_SDA", "D19": "VSPI_MISO", "D18": "VSPI_SCK",
          "D5": "LORA_NSS", "D2": "LED", "GND": "GND", "3V3": "+3V3"}
    s = PREAMBLE + esp32(nl, nr)
    xr = 6.0
    t, b = module(xr, 5.0, "LoRa SX1278", "433 MHz + antena",
                  [("3.3V", "+3V3"), ("GND", "GND"), ("MOSI", "VSPI_MOSI"), ("MISO", "VSPI_MISO"), ("SCK", "VSPI_SCK"),
                   ("NSS", "LORA_NSS"), ("DIO0", "LORA_DIO0"), ("RST", "n.c."), ("ANT", "")], "L")
    s += t
    s += rf"\draw[wire] ({xr + 3.0:.2f},{5.0 - 0.62 - MPITCH * 8 - 0.12:.2f}) -- ++(0.35,0) node[antenna, scale=0.6]{{}};" + "\n"
    t, b = module(xr, b - 0.35, "OLED 1,3''", "SH1106, I\\textsuperscript{2}C 0x3C",
                  [("VCC", "+3V3"), ("GND", "GND"), ("SDA", "I2C_SDA"), ("SCL", "I2C_SCL")], "L")
    s += t
    y = b - 0.8
    s += net(xr, y, "LED", "east")
    s += (rf"\draw[wire] ({xr:.2f},{y:.2f}) to[R, l={{\tiny R}}] ({xr + 1.4:.2f},{y:.2f}) to[led, l={{\tiny LED}}] "
          rf"({xr + 2.8:.2f},{y:.2f}) -- ({xr + 2.8:.2f},{y - 0.25:.2f}) node[ground, scale=0.6]{{}};" + "\n")
    s += rf"\node[font=\tiny, anchor=north west, text=black!65] at ({xr:.2f},{y - 0.55:.2f}) {{dioda wbudowana w płytkę (GPIO2)}};" + "\n"
    s += r"""
\node[blk] (usb) at (-6.2,-6.0) {USB 5 V\\[-1pt]\tiny zasilacz / powerbank, konsola};
\draw[arr] (usb) -- (-3.6,-6.0) node[pwr, anchor=west]{+5V};
\node[font=\tiny, anchor=north west] at (-3.6,-6.3) {VIN ESP32 (gniazdo USB płytki)};
\node[blk] (reg) at (1.6,-6.0) {Stabilizator 3,3 V\\[-1pt]\tiny na płytce ESP32};
\draw[arr] (reg) -- (3.6,-6.0) node[pwr, anchor=west]{+3V3};
\node[font=\tiny, anchor=north west] at (3.6,-6.3) {LoRa, OLED};
"""
    s += r"\end{circuitikz}" + "\n"
    return s


if __name__ == "__main__":
    (HERE / "schemat_odbiornik.tex").write_text(receiver(), encoding="utf-8")
    (HERE / "schemat_bunkier.tex").write_text(beacon(), encoding="utf-8")
    print("schemat_odbiornik.tex, schemat_bunkier.tex")
