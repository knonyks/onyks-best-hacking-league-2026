# Dokumentacja techniczna ONYKS (LaTeX)

- `main.tex` – dokument główny (strona tytułowa, spisy, rozdziały)
- `chapters/` – rozdziały: wstęp, architektura, sprzęt, firmware odbiornika i schronu, biblioteki,
  generator map, narzędzia i diagnostyka, ograniczenia, dodatek z ustawieniami kompilacji
- `figures/` – zrzuty ekranów odbiornika wygenerowane z prawdziwego kodu UI (`gen_screens.cpp` + `to_png.py`)
- `ONYKS_dokumentacja.pdf` – skompilowana wersja

## Kompilacja

```
cd docs
latexmk main.tex             # .latexmkrc wybiera XeLaTeX; albo: xelatex main.tex (2 razy)
```

**Font: IBM Plex Sans** (tekst) i **IBM Plex Mono** (kod), licencja SIL OFL 1.1 (`fonts/OFL.txt`). Pliki są
w `docs/fonts/` – nie trzeba nic instalować; prezentacja (`../presentation`) korzysta z tych samych plików.
Z `pdflatex` dokument też się skompiluje, ale w Latin Modern.

Wymaga XeLaTeX (lub LuaLaTeX) z pakietami: fontspec, tikz, siunitx, listings, booktabs, tabularx, longtable, titlesec, fancyhdr,
caption/subcaption, hyperref. Pakiet języka polskiego (babel `polish`) jest używany, jeśli jest zainstalowany;
bez niego dokument też się skompiluje (polskie nazwy spisów są ustawione ręcznie).

## Odświeżenie zrzutów ekranów

Po zmianie wyglądu ekranów w `esp_remote_device/src/app.cpp`: skompiluj i uruchom `figures/gen_screens.cpp`
(polecenie w nagłówku pliku), potem `python3 figures/to_png.py <katalog z .pbm> figures`.
