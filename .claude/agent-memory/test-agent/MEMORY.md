# Naučene lekcije — test-agent

<!-- Upisuje isključivo /uci, uz korisnikovo odobrenje. Ti ovu datoteku samo čitaš.
     Budžet: najviše 8 lekcija, svaka najviše 2 retka. -->

<!-- Trenutno nema aktivnih lekcija (0 od 8).

     POVUČENO 2026-12-06 (četvrti /uci, odluka korisnika):
     L-TE-001 · Pisanje alatima — "Datoteke u `tests/` i `bench/` piši i mijenjaj isključivo
     alatima `Write` i `Edit`, nikad bash heredocom (`cat >`), `sed -i` ni python skriptom —
     inače se `clang-format` hook ne pokrene i CI padne."
     created=2026-12-06 hits=4 status=povučeno
     dokaz=run:ad59e9e20bd626e4f(5.1),run:a5a81c6b3903a25ae(5.6),run:afa3a66e1d1767134(6.1,2x)
     Razlog povlačenja: proba uvedena trećim /uci istekla bez ijedne nove pojave —
     20 uzastopnih poziva test-agenta bez shell-pisanja izvornog koda (11 u fazi 7,
     9 u fazi 8), a gate "pisanje alatima" prošao je u svih 9 poziva faze 8.
     Zaštita ostaje deterministički gate, koji je pouzdaniji od teksta u promptu.
     Ako se obrazac vrati, to je compliance gap (hook ili permissions.deny), ne nova lekcija.
     Ograničenje dokaza: zapisi sheme v1 nisu bilježili shell pisanje, pa je "zadnja pojava"
     donja procjena. -->
