# Prezentacja ONYKS (LaTeX Beamer, 16:9)

- `main.tex` – slajdy (13), `figures/` – logo i diagramy TikZ użyte na slajdach
- zrzuty ekranów, schemat i font (IBM Plex) są brane z `../docs` – po zmianie w dokumentacji wystarczy przekompilować
- `ONYKS_prezentacja.pdf` – gotowy plik do wysłania

```
cd presentation
latexmk main.tex      # .latexmkrc wybiera XeLaTeX
```

Slajd „Jak zbudowaliśmy prototyp” pokazuje zdjęcia `docs/figures/zdjecie_odbiornik.png` i `docs/figures/cad_obudowa_widok.png`,
gdy tylko pojawią się w dokumentacji (do tego czasu jest ramka z nazwą pliku).
