# Naučene lekcije — test-agent

<!-- Upisuje isključivo /uci, uz korisnikovo odobrenje. Ti ovu datoteku samo čitaš.
     Budžet: najviše 8 lekcija, svaka najviše 2 retka. -->

### L-TE-001 · Pisanje alatima
Datoteke u `tests/` i `bench/` piši i mijenjaj isključivo alatima `Write` i `Edit`, nikad bash
heredocom (`cat >`), `sed -i` ni python skriptom — inače se `clang-format` hook ne pokrene i CI padne.
<!-- id=L-TE-001 created=2026-12-06 hits=4 status=aktivno
     dokaz=run:ad59e9e20bd626e4f(5.1),run:a5a81c6b3903a25ae(5.6),run:afa3a66e1d1767134(6.1,2x) veze=nema -->
