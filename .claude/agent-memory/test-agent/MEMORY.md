# Naučene lekcije — test-agent

<!-- Upisuje isključivo /uci, uz korisnikovo odobrenje. Ti ovu datoteku samo čitaš.
     Budžet: najviše 8 lekcija, svaka najviše 2 retka. -->

### L-TE-001 · Pisanje alatima
Datoteke u `tests/` i `bench/` piši i mijenjaj isključivo alatima `Write` i `Edit`, nikad bash
heredocom (`cat >`), `sed -i` ni python skriptom — inače se `clang-format` hook ne pokrene i CI padne.
<!-- id=L-TE-001 created=2026-12-06 hits=4 status=na probi probation_since=2026-12-06
     dokaz=run:ad59e9e20bd626e4f(5.1),run:a5a81c6b3903a25ae(5.6),run:afa3a66e1d1767134(6.1,2x) veze=nema
     bez pojave od koraka 6.1: 11 poziva test-agenta (faza 7) bez shell-pisanja izvornog koda.
     Ako se ne vrati do sljedećeg /uci, ukloniti. Napomena: zapisi sheme v1 nisu bilježili
     shell pisanje, pa je "zadnja pojava" donja procjena. -->
