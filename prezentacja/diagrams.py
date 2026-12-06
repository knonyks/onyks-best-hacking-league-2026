# Diagrams for the presentation and the technical documentation (PNG, matplotlib).
import os
import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import FancyBboxPatch, FancyArrowPatch, Circle

INK = "#1D2733"
ACC = "#D9622B"   # accent (warning orange)
BLUE = "#2B6CB0"
GREY = "#8A94A0"
LIGHT = "#F2F4F7"
plt.rcParams["font.family"] = "DejaVu Sans"


def box(ax, x, y, w, h, title, lines=(), fc="white", ec=INK, tc=INK, fs=12, lw=1.8):
    ax.add_patch(FancyBboxPatch((x, y), w, h, boxstyle="round,pad=0.02,rounding_size=0.12", fc=fc, ec=ec, lw=lw))
    ax.text(x + w / 2, y + h - 0.28, title, ha="center", va="top", fontsize=fs, weight="bold", color=tc)
    for i, ln in enumerate(lines):
        ax.text(x + w / 2, y + h - 0.75 - i * 0.36, ln, ha="center", va="top", fontsize=fs - 3, color=tc)


def arrow(ax, p, q, color=INK, text=None, both=False, lw=2, ls="-", tpos=0.5, toff=(0, 0.18), fs=9.5):
    ax.add_patch(FancyArrowPatch(p, q, arrowstyle="<|-|>" if both else "-|>", mutation_scale=16, color=color, lw=lw,
                                 linestyle=ls))
    if text:
        mx = p[0] + (q[0] - p[0]) * tpos + toff[0]
        my = p[1] + (q[1] - p[1]) * tpos + toff[1]
        ax.text(mx, my, text, ha="center", va="bottom", fontsize=fs, color=color,
                bbox=dict(fc="white", ec="none", pad=1.5))


def canvas(w, h):
    fig, ax = plt.subplots(figsize=(w, h), dpi=200)
    ax.set_xlim(0, w)
    ax.set_ylim(0, h)
    ax.axis("off")
    return fig, ax


def save(fig, path):
    fig.savefig(path, bbox_inches="tight", facecolor="white", pad_inches=0.05)
    plt.close(fig)


# ---------------------------------------------------------------- system architecture
def architecture(path):
    fig, ax = canvas(12, 5.6)
    for i, (bid, inc) in enumerate([("BUNKIER B1", ["ID 1, pozycja", "OGIEŃ +120 m E / −35 m N"]),
                                     ("BUNKIER B2", ["ID 2, pozycja", "WODA −40 m E / +210 m N"])]):
        y = 3.2 - i * 2.6
        box(ax, 0.2, y, 3.3, 1.9, bid, ["ESP32 + SX1278 + OLED", *inc], fc=LIGHT)
        arrow(ax, (3.6, y + 0.95), (7.4, 2.75), color=ACC, text="LoRa 433 MHz, co ~5 s", tpos=0.45,
              toff=(0, 0.12 if i == 0 else -0.45))
    box(ax, 7.5, 1.3, 4.3, 2.9, "ODBIORNIK", ["ESP32 + SX1278 (RX)", "mapa offline z karty SD", "e-papier 2,9\"",
                                              "GPS NEO-8M + barometr BMP280", "enkoder + 2 przyciski"], fc="white", ec=INK, lw=2.4)
    ax.add_patch(Circle((9.65, 5.15), 0.28, fc=BLUE, ec="none"))
    ax.text(10.05, 5.15, "satelity GPS\n(mogą być zagłuszane)", va="center", fontsize=9.5, color=BLUE)
    arrow(ax, (9.65, 4.85), (9.65, 4.25), color=BLUE, ls="--")
    ax.text(5.5, 0.15, "bez sieci komórkowej i internetu  ·  odbiornik na akumulatorze Li-ion, bunkry zasilane z USB",
            ha="center", fontsize=10, color=GREY, style="italic")
    save(fig, path)


# ---------------------------------------------------------------- receiver wiring
def receiver_wiring(path):
    fig, ax = canvas(13, 8.2)
    ax.add_patch(FancyBboxPatch((4.9, 0.2), 3.2, 7.8, boxstyle="round,pad=0.02,rounding_size=0.1", fc=INK, ec=INK))
    ax.text(6.5, 7.55, "ESP32 DevKit", ha="center", fontsize=14, weight="bold", color="white")
    ax.text(6.5, 7.15, "(ESP32-WROOM-32)", ha="center", fontsize=9, color="#C8D0DA")

    def module(x, y, w, h, name, pins, side):
        ax.add_patch(FancyBboxPatch((x, y), w, h, boxstyle="round,pad=0.02,rounding_size=0.1", fc=LIGHT, ec=INK,
                                    lw=1.6))
        ax.text(x + w / 2, y + h - 0.22, name, ha="center", va="top", fontsize=10.5, weight="bold", color=INK)
        n = len(pins)
        for i, (gpio, sig) in enumerate(pins):
            py = y + h - 0.65 - i * (h - 0.8) / max(n - 1, 1) if n > 1 else y + h / 2 - 0.2
            if side == "L":
                ax.text(x + w - 0.1, py, sig, ha="right", va="center", fontsize=8.5, color=INK)
                ax.plot([x + w, 4.9], [py, py], color=GREY, lw=0.9)
                ax.text(4.85, py + 0.02, gpio, ha="right", va="bottom", fontsize=7.5, color=ACC, weight="bold")
            else:
                ax.text(x + 0.1, py, sig, ha="left", va="center", fontsize=8.5, color=INK)
                ax.plot([8.1, x], [py, py], color=GREY, lw=0.9)
                ax.text(8.15, py + 0.02, gpio, ha="left", va="bottom", fontsize=7.5, color=ACC, weight="bold")

    module(0.2, 5.1, 3.0, 2.9, "E-papier 2,9\" SSD1680", [("IO13", "MOSI"), ("IO14", "SCK"), ("IO4", "CS"),
                                                         ("IO33", "DC"), ("IO32", "RST"), ("IO34", "BUSY")], "L")
    module(0.2, 2.6, 3.0, 2.2, "Karta microSD", [("IO13", "MOSI"), ("IO12", "MISO"), ("IO14", "SCK"),
                                                  ("IO15", "CS")], "L")
    module(0.2, 0.2, 3.0, 2.1, "Barometr BMP280", [("IO21", "SDA"), ("IO22", "SCL")], "L")
    module(9.8, 5.1, 3.0, 2.9, "LoRa SX1278 433 MHz", [("IO23", "MOSI"), ("IO19", "MISO"), ("IO18", "SCK"),
                                                        ("IO5", "NSS"), ("IO36", "DIO0")], "R")
    module(9.8, 3.1, 3.0, 1.7, "GPS NEO-8M", [("IO35", "TX → RX ESP"), ("IO2", "RX ← TX ESP")], "R")
    module(9.8, 0.2, 3.0, 2.6, "Enkoder + przyciski", [("IO27", "enkoder A"), ("IO26", "enkoder B"),
                                                         ("IO25", "enkoder SW"), ("IO16", "przycisk 1"),
                                                         ("IO17", "przycisk 2")], "R")
    ax.text(6.5, 3.9, "HSPI: e-papier + SD\nVSPI: LoRa\nUART2: GPS\nI²C: barometr", ha="center", va="center",
            fontsize=9.5, color="#C8D0DA", linespacing=1.6)
    ax.text(6.5, 0.5, "zasilanie: Li-ion → przetwornica 5 V", ha="center", fontsize=8.5, color="#C8D0DA")
    save(fig, path)


# ---------------------------------------------------------------- beacon wiring
def beacon_wiring(path):
    fig, ax = canvas(10, 4.6)
    ax.add_patch(FancyBboxPatch((0.3, 0.1), 3.0, 4.1, boxstyle="round,pad=0.02,rounding_size=0.1", fc=INK, ec=INK))
    ax.text(1.8, 3.8, "ESP32 DevKit", ha="center", fontsize=13, weight="bold", color="white")
    pins = [("IO23", "MOSI"), ("IO19", "MISO"), ("IO18", "SCK"), ("IO5", "NSS"), ("IO36", "DIO0")]
    ax.add_patch(FancyBboxPatch((6.2, 1.6), 3.4, 2.6, boxstyle="round,pad=0.02,rounding_size=0.1", fc=LIGHT, ec=INK,
                                lw=1.6))
    ax.text(7.9, 3.95, "LoRa SX1278 433 MHz", ha="center", va="top", fontsize=10.5, weight="bold", color=INK)
    for i, (g, s) in enumerate(pins):
        y = 3.35 - i * 0.4
        ax.plot([3.3, 6.2], [y, y], color=GREY, lw=0.9)
        ax.text(3.4, y + 0.03, g, fontsize=8, color=ACC, weight="bold", va="bottom")
        ax.text(6.3, y, s, fontsize=8.5, va="center", color=INK)
    ax.text(9.75, 2.9, "antena\n433 MHz", fontsize=8.5, color=INK, va="center")
    ax.text(1.8, 1.75, "IO2 → dioda LED\n(świeci przy nadawaniu)", ha="center", fontsize=8.5, color="#C8D0DA")
    ax.text(1.8, 1.0, "USB 5 V: zasilanie\n+ konsola konfiguracji", ha="center", fontsize=8.5, color="#C8D0DA")
    ax.add_patch(FancyBboxPatch((6.2, 0.1), 3.4, 1.2, boxstyle="round,pad=0.02,rounding_size=0.1", fc=LIGHT, ec=INK,
                                lw=1.6))
    ax.text(7.9, 1.12, "OLED 1,3\" SH1106 (I²C)", ha="center", va="top", fontsize=10.5, weight="bold", color=INK)
    for i, (g, sg) in enumerate([("IO21", "SDA"), ("IO22", "SCL")]):
        y = 0.6 - i * 0.32
        ax.plot([3.3, 6.2], [y, y], color=GREY, lw=0.9)
        ax.text(3.4, y + 0.03, g, fontsize=8, color=ACC, weight="bold", va="bottom")
        ax.text(6.3, y, sg, fontsize=8.5, va="center", color=INK)
    save(fig, path)


# ---------------------------------------------------------------- frame layout
def frame(path):
    fig, ax = canvas(12, 2.6)
    fields = [("wersja", 1, LIGHT), ("ID", 1, "#FBE3D6"), ("nr", 1, LIGHT), ("szerokość × 1e7", 4, "#DCE8F5"),
              ("długość × 1e7", 4, "#DCE8F5"), ("N", 1, LIGHT), ("typ", 1, "#FBE3D6"), ("dx [m] E", 2, "#FBE3D6"),
              ("dy [m] N", 2, "#FBE3D6"), ("… × N", 2, "white")]
    unit = 11.6 / sum(f[1] for f in fields)
    x = 0.2
    b = 0
    for name, n, c in fields:
        w = n * unit
        ax.add_patch(FancyBboxPatch((x, 0.9), w, 1.0, boxstyle="square,pad=0", fc=c, ec=INK, lw=1.2))
        ax.text(x + w / 2, 1.4, name, ha="center", va="center", fontsize=9.5, color=INK)
        if name != "… × N":
            ax.text(x + 0.03, 2.0, str(b), fontsize=7.5, color=GREY)
            b += n
        x += w
    ax.annotate("", xy=(0.2, 0.7), xytext=(0.2 + 12 * unit, 0.7),
                arrowprops=dict(arrowstyle="<->", color=INK, lw=1.2))
    ax.text(0.2 + 6 * unit, 0.35, "nagłówek 12 B", ha="center", fontsize=10, color=INK, weight="bold")
    ax.annotate("", xy=(0.2 + 12 * unit, 0.7), xytext=(0.2 + 17 * unit, 0.7),
                arrowprops=dict(arrowstyle="<->", color=ACC, lw=1.2))
    ax.text(0.2 + 14.5 * unit, 0.35, "zagrożenie 5 B", ha="center", fontsize=10, color=ACC, weight="bold")
    save(fig, path)


# ---------------------------------------------------------------- position source
def position_logic(path):
    fig, ax = canvas(12, 2.8)
    steps = [("1. GPS", ["fix aktualny (< 5 s)", "i niepodejrzany"], BLUE),
             ("2. Bunkry LoRa", ["trilateracja RSSI", "(≥ 3 bunkry)"], ACC),
             ("3. Ostatnia pewna", ["pozycja", "(lub punkt startowy)"], GREY)]
    for i, (t, l, c) in enumerate(steps):
        x = 0.2 + i * 4.1
        box(ax, x, 0.9, 3.4, 1.7, t, l, fc="white", ec=c, tc=INK, fs=13, lw=2.4)
        if i < 2:
            arrow(ax, (x + 3.45, 1.75), (x + 4.05, 1.75), color=INK, text="nie", toff=(0, 0.08))
    ax.text(6.0, 0.25, "GPS podejrzany (zagłuszanie / fałszowanie), gdy: pozycja „skacze” > 70 m/s   lub   "
                       "różni się od pozycji z bunkrów o > 300 m", ha="center", fontsize=10, color=INK)
    save(fig, path)


def main(out):
    os.makedirs(out, exist_ok=True)
    architecture(os.path.join(out, "architektura.png"))
    receiver_wiring(os.path.join(out, "schemat_odbiornik.png"))
    beacon_wiring(os.path.join(out, "schemat_bunkier.png"))
    frame(os.path.join(out, "ramka.png"))
    position_logic(os.path.join(out, "pozycja.png"))


if __name__ == "__main__":
    main(os.path.join(os.path.dirname(os.path.abspath(__file__)), "img"))
