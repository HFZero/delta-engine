Skrzypce SM_Vn_Solo, Timbral Shaping CC91 (ciepło -> jasność), żywy M1, 11.12.2026.
Nagrane z żywego silnika: nuty grane przez mostek MIDI (port 8792, commit 80c1bde8) -> performer violin_1 -> SM_Vn_Solo.
Suchy part (bez akustyki), velocity 100. Każda nuta 1,2 s, potem 0,4 s ciszy.

Kolejność w obu plikach (15 nut):
  1-3   C#4 (61): CC91 17, 64, 127
  4-6   D#4 (63): CC91 17, 64, 127
  7-9   E4  (64): CC91 17, 64, 127
  10-12 A4  (69): CC91 17, 64, 127
  13-15 B6  (95): CC91 17, 64, 127
CC91 = 0 jest nieosiągalne z padu (pad: baza 80 +/- 63), dlatego najcieplejsza wartość to 17.

violin_trim_pitch.mp3  - z kompensacją głośności zależną od wysokości (tak gra teraz M1).
violin_trim_off.mp3    - to samo nagranie z cofniętą kompensacją (bez trimu): do każdej nuty
                         przyłożone dokładnie przeciwne wzmocnienie do tego, które wysłał mostek
                         (trim to czyste wzmocnienie wyjścia partu, więc to jest równoważne graniu bez trimu).
Oba pliki mają to samo wzmocnienie (+16,7 dB, szczyt -3 dBFS), więc można je porównywać 1:1.
Cel: w pliku z trimem trzy wersje każdej nuty powinny być równie głośne, różnić się tylko barwą.
