# lusql — Dnevnik napretka

Kronološki zapis napretka, odluka i testova Faze 1–13 (vidi `PLAN.md`). Redoslijed: najnoviji unosi na dnu.

---

## 2026-12-04 — Faza 1, korak 1.3: .gitignore, .clang-format i konfiguracija radnog toka

**Što je napravljeno:**
- `.gitignore` — među ostalim: build/, cmake-build-*/, *.db, *.tbl, .DS_Store, .claude/state/, .claude/settings.local.json, __pycache__/, *.pyc
- `.clang-format`: LLVM bazni stil, C++20, IndentWidth 4, ColumnLimit 100, PointerAlignment Left, AllowShortFunctionsOnASingleLine Inline, AllowShortIfStatementsOnASingleLine Never, SortIncludes CaseSensitive
- Hook `.claude/hooks/plan_progress.py` i Claude Code konfiguracija (subagenti, skillovi orkestratora, radni tok)
- `PLAN.md` s detaljnim fazama i zahtjevima
- `docs/lusql-zahtjevi.md` s funkcionalnim zahtjevima iz arhitekture (§1–§16)

**Ključne odluke i zašto:**
- `.clang-format` se primjenjuje automatski nakon svake izmjene .cpp/.h (hook) kako bi kod bio konzistentan
- `.gitignore` uključuje build direktorije i CMake cachee jer se koriste različiti direktoriji za Debug/Release
- __pycache__ i .pyc dodani jer se koriste Python skripte (hookovi)
- .claude/ direktoriji (state, settings) su lokalni korisnikove konfiguracije i nisu dio repo-a

**Testovi:** nema testova u ovom koraku (infrastruktura)

**Napomena:** `.DS_Store` je praćen u gitu od initial commita pa ga `.gitignore` ne pokriva; commitovi ga izostavljaju.

**Commits:** fdef757 (početni), 8a8846c (popravka: .pyc/pycache)

---

## 2026-12-04 — Faza 1, korak 1.1: CMake projekt s ciljevima lusql_core, lusql, lusql_tests, lusql_bench

**Što je napravljeno:**
- CMakeLists.txt s baznom konfiguracijskom podrškom (C++20, `std::extensions OFF`, export compile commands)
- Dva INTERFACE cilja: `lusql::warnings` (-Wall -Wextra -Wpedantic -Werror), `lusql::sanitizers` (-fsanitize=address,undefined)
- `lusql_core` (statička biblioteka, bez vanjskih ovisnosti): `src/common/version.cpp`, javni headeri `include/lusql/`
- `lusql` (CLI, placeholder): `src/cli/main.cpp`, ispisuje verziju
- `lusql_bench` (placeholder za fazu 13): `bench/bench_main.cpp`
- Opcije: `LUSQL_SANITIZE` (automatski ON u Debug, OFF u Release), `LUSQL_BUILD_TESTS` (ON)
- Verzija 0.1.0 iz `project(... VERSION)` kao `LUSQL_VERSION_STRING` compile definicija (jedan izvor istine)
- Upozorenja linkana PRIVATE na `lusql_core` kako vanjski kod (GoogleTest) ne bi pucao na -Werror
- Sanitizeri linkani PUBLIC na jezgru pa ih nasljeđuju svi ciljevi koji linkaju jezgru

**Ključne odluke i zašto:**
- Podržani su Clang i GCC; za ostale kompajlere CMake ispisuje upozorenje
- Upozorenja (`-Werror`) linkana PRIVATE na naše ciljeve da ne djeluju na vanjski kod; sanitizeri PUBLIC na `lusql_core` da ih nasljeđuju svi ciljevi koji linkaju jezgru
- Zadani tip builda je Debug (tada su sanitizeri automatski uključeni)
- Verzija centralizirana u CMakeLists.txt (`project(...VERSION)`) jer se koristi kao `LUSQL_VERSION_STRING`
- Uz sanitizere se koristi `-fno-omit-frame-pointer` radi boljih stack traceova

**Testovi:** nema testova u ovom koraku (infrastruktura gradnje)

**Commit:** 3d7ff97

---

## 2026-12-04 — Faza 1, korak 1.2: GoogleTest integracija i smoke test

**Što je napravljeno:**
- GoogleTest v1.15.2 povučen preko `FetchContent` s URL zipom (brže, ponovljivo)
- `BUILD_GMOCK OFF`, `INSTALL_GTEST OFF`, `DOWNLOAD_EXTRACT_TIMESTAMP TRUE` (CMP0135)
- `lusql_tests` cilj: `unit/smoke_test.cpp` (testira `lusql::version()`)
- GoogleTest postoji samo u `tests/CMakeLists.txt`, linka se samo na `lusql_tests`, jezgra ostaje bez vanjskih ovisnosti
- `lusql::core` i `lusql::warnings` linkani na testove
- `gtest_discover_tests` za automatsku registraciju testova

**Ključne odluke i zašto:**
- FetchContent umjesto git submodula — nije potreban git pri buildu, brže je
- GoogleTest nikad nije PUBLIC ovisnost jezgre — ostaje čista bez vanjskih ovisnosti (§1)
- Smoke test je trivijalnost: testira samo `lusql::version()` kako bi se provjerio build pipeline
- `src/` direktorij dostupan testovima (PRIVATE `target_include_directories`) za testiranje internih modula kasnije

**Testovi:** `ctest --test-dir build --output-on-failure` — 2/2 prolazi (GoogleTest smoke test)

**Napomena:** Pri buildu GoogleTesta uočeno je jedno upozorenje (`-Wcharacter-conversion`, Apple Clang) u `gtest-printers.h` — vanjski kod, ne utječe na build jer `-Werror` nije na gtest targetima.

**Commit:** bd1fb2a

---

## 2026-12-04 — Faza 1, korak 1.4: Kostur dokumenata

**Što je napravljeno:**
- `LOG.md` — kronološki dnevnik (ovaj dokument) s zapisima svih koraka i odluka
- `README.md` — kratko o projektu (što je lusql, status Faze 1), preduvjeti, build i testovi, struktura repozitorija, radni tok
- `docs/JEZIK.md` — obrazloženje izbora C++20 (kontrola memorije i layouta podataka, performanse, determinizam, upravljanje resursima, POSIX pristup, standardna biblioteka, alati, alternative, nedostaci)
- `docs/GRAMATIKA.md` — prazan predložak sa naslovima sekcija (popunjava se u fazi 7, parser-subagent)

**Ključne odluke i zašto:**
- LOG.md i README.md koriste hrvatski; dokumentacija je za razvijače projekta
- LOG.md prati format: datum — faza/korak — naslovna linija, zatim Što/Ključne/Testovi/Commit
- README.md sadrži samo ono što POSTOJI: verzija (0.1.0 iz CMakeLists.txt), build komande, struktura direktorija; SQL funkcionalnost je označena kao planirana
- JEZIK.md objašnjava izbor C++20: kontrola memorije i layouta, performanse, determinizam, RAII, POSIX pristup, standardna biblioteka, alati (ASan/UBSan, clang-format), alternative, nedostaci i ublažavanje
- GRAMATIKA.md je prazan predložak sa naslovima sekcija; popunjava se u fazi 6–7

**Testovi:** nema novih testova (dokumentacija); `cmake --build build && ctest --test-dir build` i dalje prolazi 2/2

---

## 2026-12-05 — Faza 1, korak 1.5: Golden target

**Što je napravljeno:**
- `tests/golden/run_golden.sh` — bash runner (`set -euo pipefail`)
- `tests/golden/README.md` — dokumentacija formata
- U `tests/CMakeLists.txt`: ctest test `golden`, CMake targeti `golden` i `golden-update`, `add_dependencies(lusql_tests lusql)`
- U `.gitignore`: dodan `build-*/` (za `build-debug`, `build-release`, itd.)

**Format:**
- `tests/golden/<ime>.sql` se izvrši kao `lusql <ime>.sql`, stdout+stderr se uspoređuje (`diff -u`) s `<ime>.out`
- `--update-golden` (target `golden-update`) zapisuje `.out` umjesto usporedbe

**Ključne odluke i zašto:**
- Binarka se pokreće iz golden direktorija s relativnim imenom datoteke — izlaz ne ovisi o lokaciji repozitorija
- Exit kod binarke se ignorira jer su greške (parsiranja, izvršavanja) dio očekivanog izlaza koji se uspoređuje
- Redoslijed s `LC_ALL=C sort` osigurava deterministički rezultat
- Samo POSIX/BSD-kompatibilni alati (`diff`, `sort`, `find`, `mktemp`) — nema vanjskih ovisnosti
- Neispravni argumenti na `run_golden.sh` → exit 2; 0 `.sql` datoteka → exit 0 ("popunjava se u fazi 10")

**Testovi:**
- Runner provjeren u privremenom direktoriju s lažnom binarkom (5 scenarija: 0 datoteka, podudaranje, nepodudaranje, nedostaje `.out`, `--update-golden`) — svi očekivani
- `ctest --test-dir build --output-on-failure` — 3/3 (2 smoke test + golden)

**Otvoreno:**
- Prave golden datoteke (uključujući fixture iz §14) dolaze u fazi 10

---

## 2026-12-05 — Radni tok: promjene izvan koraka plana

**Što je napravljeno:**
- **docs-agent prebačen s Haiku 4.5 na Sonnet 5.5** (commit `3b2933f`, `.claude/agents/docs-agent.md`)
- **Push, PR i merge na kraju faze uz odobrenje** (commit `6a4f1f9`, PR #2)
  - Orkestrator na kraju faze pita korisnika za push. Na "da" commit-agent radi `git push -u origin <grana>` i otvara PR. Test-agent provjerava PR, a commit-agent radi merge (`gh pr merge --merge`), zatim `git switch main`, `git pull` i `git branch -d`.
  - U `.claude/settings.json` su push na `main`, `--force` i brisanje remote grane zabranjeni, a `git push -u origin`, `gh pr merge` i `git pull` traže odobrenje.
- **Pull prije nove grane i `/commit-orkestrator`** (necommitano, ulazi u ovaj commit: `.claude/agents/commit-agent.md`, `.claude/skills/commit-orkestrator/SKILL.md`, `CLAUDE.md`)
  - Commit-agent prije kreiranja grane faze radi `git switch main && git pull --ff-only`, da faza krene od ažurnog `main`.
  - Novi skill `/commit-orkestrator <opis>` služi za manje promjene izvan koraka PLAN.md. Na `main` radi granu `chore/<opis>`. Na grani faze radi zaseban commit bez PR-a. Test-agent provjerava promjenu i commit, a commit-agent commita. Na `chore/…` grani, uz pitanje korisnika, slijede push, PR i merge kao na kraju faze.

**Ključne odluke i zašto:**
- Na Haiku 4.5 je docs-agent u koraku 1.4 izmišljao sadržaj (npr. fsync u destruktoru kao jamstvo trajnosti, nepostojeće subagente, izmišljene poruke o greškama), pa su trebala dva kruga popravaka. Zato je prebačen na Sonnet 5.5.
- Merge commit (`--merge`) čuva commitove po koracima.
- GitHub ne dopušta autoru da odobri (approve) vlastiti PR, pa je "odobrenje" provjera test-agenta plus korisnikovo odobrenje merge naredbe.
- Pull prije nove grane: PR #3 (`CLAUDE.md`) je mergean na GitHubu, pa bi lokalni `main` bez pulla bio zastario. `--ff-only` odbija pull ako bi trebao merge.

**Testovi:**
- Nema promjena koda; testovi nisu pokretani.

**Otvoreno:**
- Nema.

Napomena: `CLAUDE.md` je uveden kroz PR #3 (grana `feature/initialise-claude`).

---

## 2026-12-05 — Faza 2, korak 1: Tipovi stupaca (`Type`)

**Što je napravljeno:**
- U javnom headeru `include/lusql/type.h`: `enum class Type : std::uint8_t { Integer, Text, Boolean, Double }`, `std::optional<Type> parseType(std::string_view) noexcept` i `std::string_view typeName(Type) noexcept`.
- Implementacija u `src/common/type.cpp`, dodana u popis `lusql_core` u root `CMakeLists.txt`. Test `tests/unit/type_test.cpp` dodan u `lusql_tests` u `tests/CMakeLists.txt`.

**Ključne odluke i zašto:**
- `Type` je javan (`include/lusql`), jer će ga nositi javni `Result` i `.schema` (faza 10), a CLI nema `src/` u include pathu.
- `parseType` vraća `optional` i ne baca. Grešku `unknown type: X`, s imenom kako je napisano, baca pozivatelj (Catalog u koraku 3.4 / analyzer).
- Prihvaća točno 6 imena, neovisno o velikim/malim slovima: INTEGER, BIGINT, TEXT, VARCHAR, BOOLEAN, DOUBLE. Usporedba je ručna ASCII, bez locale-a. INT, BOOL, `VARCHAR(n)` i imena s razmacima se odbijaju (odluka korisnika).
- `typeName` je kanonski: BIGINT se ispisuje kao INTEGER, a VARCHAR kao TEXT.

**Testovi:**
- `tests/unit/type_test.cpp`, suite `Type`, 7 testova (parsiranje INTEGER/TEXT/BOOLEAN/DOUBLE neovisno o velikim slovima, odbijanje nepoznatih imena, kanonska imena, round-trip, aliasi).
- ctest 10/10 (2 Smoke, 7 Type, golden).

**Otvoreno:**
- `clang-format` nije instaliran na računalu, pa hook formatiranja nije djelovao. Kod je ručno pisan u postojećem stilu.
- Sljedeće: korak 2.2.

---

## 2026-12-05 — Faza 2, korak 2: Vrijednosti (`Value`)

**Što je napravljeno:**
- U javnom headeru `include/lusql/value.h`: `struct Null`, `using Value = std::variant<Null, std::int64_t, std::string, bool, double>`, `using Row = std::vector<Value>`, konstanta `kNull` te funkcije `isNull`, `typeOf` (NULL daje `nullopt`), `toString`, `toSqlLiteral` i `makeInt/makeText/makeBool/makeDouble` (koriste `std::in_place_type`).
- Implementacija u `src/common/value.cpp`; redoslijed alternativa fiksiran je s 4 `static_assert`a (za alternative na indeksima 1–4; `Null` na indeksu 0 nema svoj). Datoteka je dodana u popis `lusql_core` u root `CMakeLists.txt`, a `tests/unit/value_test.cpp` u `lusql_tests` u `tests/CMakeLists.txt`.

**Ključne odluke i zašto:**
- `Value` i `Row` su javni (`include/lusql`), jer će ih nositi javni `Result` (faza 10).
- `toString`: NULL daje `NULL`, bool `TRUE`/`FALSE` (odluka korisnika), tekst je sirov, bez navodnika. Double se ispisuje s `%.15g`; ako `strtod` ne vrati isti broj, koristi se `%.17g`; ako rezultat sadrži samo znamenke i `-`, dodaje se `.0` (2.0 → `2.0`, 0.1+0.2 → `0.30000000000000004`, 1e20 → `1e+20`). `std::to_chars(double)` se ne koristi jer libc++ na macOS-u traži noviju deployment verziju.
- `toSqlLiteral`: tekst u `'...'` s udvostručenim `'`.
- `Value{"abc"}` drži string, a ne bool, jer se oslanja na C++20 P0608 (converting konstruktor varianta odbacuje sužavanje i ne-bool → bool). `make*` helperi ne ovise o tome.
- `operator==` varianta je strukturna jednakost (NULL == NULL je true) i služi samo za kontejnere i testove. SQL usporedba ide isključivo kroz `compare()` (korak 2.3).

**Testovi:**
- `tests/unit/value_test.cpp`, suite `Value`, 7 testova (IsNull, TypeOf, ToString, ToSqlLiteral, Construction, ConstructionFromIntLiteral, Row).
- ctest 17/17.

**Otvoreno:**
- Ispis NaN/inf je trenutno libc (`nan`, `inf`); postaje važno tek kad aritmetika može proizvesti te vrijednosti.
- Eksponentni oblik (`1e+20`) ne dobiva `.0`; odlučiti uz golden testove (faza 10).
- Sljedeće: korak 2.4. Dogovoreni redoslijed implementacije je 2.1, 2.2, 2.4, 2.5, 2.3, 2.6, jer `compare` (2.3) ovisi o `Tri` (2.4) i `LusqlError` (2.5).

---

## 2026-12-05 — Faza 2, korak 4: Logika s tri vrijednosti (`Tri`)

**Što je napravljeno:**
- U `src/common/tri.h`: `enum class Tri : std::uint8_t { False, True, Unknown }` te `constexpr` inline funkcije `triAnd`, `triOr`, `triNot`, `toTri` i `isTrue`.
- U `src/common/tri.cpp`: `triName` ("TRUE"/"FALSE"/"UNKNOWN") i `operator<<`; header ne uključuje `<ostream>` (samo `<iosfwd>`). Datoteka je dodana u popis `lusql_core` u root `CMakeLists.txt`, a `tests/unit/tri_test.cpp` u `lusql_tests` u `tests/CMakeLists.txt`.

**Ključne odluke i zašto:**
- `Tri` je interni tip (`src/common/`) i ne izlazi kroz javni `Result`.
- AND i OR prema §2: AND je FALSE ako je ijedna strana FALSE, TRUE samo ako su obje TRUE, inače UNKNOWN. OR je TRUE ako je ijedna TRUE, FALSE samo ako su obje FALSE, inače UNKNOWN. NOT (TRUE↔FALSE, UNKNOWN ostaje UNKNOWN) je standardna SQL logika s tri vrijednosti; §2 ga ne definira.
- Nema implicitne pretvorbe `Tri` → `bool` (test to provjerava s `static_assert(!std::is_convertible_v<Tri, bool>)`). WHERE i JOIN ON moraju eksplicitno pozvati `isTrue()`, koji je istinit samo za TRUE.
- Logika ne ovisi o numeričkom redoslijedu enuma.
- Implementirano prije koraka 2.3, jer `compare()` vraća `Tri`.

**Testovi:**
- `tests/unit/tri_test.cpp`, suite `Tri`, 9 testova (AndFullTable, OrFullTable, Commutativity, Not, DoubleNegation, IsTrueOnlyForTrue, ToTri, Names, StreamOperator) plus `static_assert` provjere `constexpr`-a.
- ctest 26/26.

**Otvoreno:**
- Nema otvorenih pitanja. Sljedeće: korak 2.5 (`LusqlError`), zatim 2.3 i 2.6.

---

## 2026-12-05 — Faza 2, korak 5: Greške (`LusqlError`)

**Što je napravljeno:**
- Javni header `include/lusql/error.h` i `src/common/error.cpp` (dodan u popis `lusql_core` u root `CMakeLists.txt`; `tests/unit/error_test.cpp` dodan u `lusql_tests` u `tests/CMakeLists.txt`).
- `SourcePos {line, column}` (1-based, zadano 1, `operator==`).
- `enum class ErrorKind` s 12 vrsta: Parse, Unsupported, UnknownTable, UnknownColumn, AmbiguousColumn, TableExists, DuplicateColumn, UnknownType, TypeMismatch, ValueCount, IndexExists, Internal. `errorKindName` vraća snake_case imena (npr. `unknown_table`).
- `LusqlError : std::runtime_error` s `kind()` i `pos()`; podklase `ParseError`, `SemanticError`, `InternalError`; `namespace errors` s factory funkcijama.
- Tekstovi poruka (`what()`):

  | Vrsta | Poruka |
  |---|---|
  | Parse | `parse error at line L, column C: <detail>` |
  | Unsupported | `unsupported: <feature>` |
  | UnknownTable | `no such table: x` |
  | UnknownColumn | `no such column: x` |
  | AmbiguousColumn | `ambiguous column: x` |
  | TableExists | `table already exists: x` |
  | DuplicateColumn | `duplicate column: x` |
  | UnknownType | `unknown type: X` |
  | TypeMismatch | `type mismatch: <detail>` |
  | ValueCount | `wrong number of values: expected N, got M` |
  | IndexExists | `index already exists: x` |
  | Internal | `internal error: <detail>` |

**Ključne odluke i zašto:**
- `namespace errors` je jedino mjesto gdje nastaju tekstovi poruka.
- Poruke nemaju prefiks `error: `; dodaje ga formatter u fazi 10.
- Pozicija ulazi u tekst samo kod Parse. Kod ostalih vrsta (npr. `unsupported` sa zadanom pozicijom) dostupna je samo kroz `pos()`, da poruke ostanu stabilne za golden testove.
- Header je javni jer će greške izaći kroz `Result` (faza 10).
- `unsupported` vraća baznu `LusqlError`, jer može nastati i u parseru i u analyzeru.
- Odstupanje od plana: `SourcePos` ima zadane vrijednosti `= 1` i `operator== = default`; i dalje je agregat.
- Poruke se slažu sa `std::string` / `std::to_string`, bez `<format>` i iostreama.
- §12 doslovno navodi samo poruke `no such table: x`, `no such column: x` i `ambiguous column: x`; ostale su vrste u §12 opisane bez teksta, pa su tekstovi gore odluka implementacije. `IndexExists` i `Internal` nisu u §12; dodani su za catalog (indeksi) i za `compare()` s nekompatibilnim tipovima (korak 2.3).

**Testovi:**
- `tests/unit/error_test.cpp`, suite `Error`, 11 testova (ParseMessage, ParseMessageOtherPosition, Unsupported, UnsupportedWithPosKeepsTextWithoutPos, SemanticMessages, InternalMessage, NoPositionForSemanticAndInternal, CatchAsLusqlErrorAndStdException, CatchAsConcreteSubclasses, KindNamesDistinctAndNonEmpty, SourcePosDefaultsAndEquality).
- ctest 37/37.

**Otvoreno:**
- Vrste grešaka za trajnost (npr. I/O) dodaju se u fazi 11.
- Sljedeće: korak 2.3 (`compare`), zatim 2.6.

---

## 2026-12-05 — Faza 2, korak 3: Jedna funkcija usporedbe (`compare`)

**Što je napravljeno:**
- Interni header `src/common/compare.h` i `src/common/compare.cpp` (dodani u `lusql_core` u root `CMakeLists.txt`):
  - `enum class CmpOp : std::uint8_t { Eq, Ne, Lt, Le, Gt, Ge }`
  - `Tri compare(const Value&, CmpOp, const Value&)`: jedina usporedba vrijednosti u engineu
  - `bool comparable(Type, Type) noexcept`: istinito samo za jednake tipove
  - `cmpOpSymbol(CmpOp)`: `=`, `<>`, `<`, `<=`, `>`, `>=`
  - `flip(CmpOp)`: Lt↔Gt, Le↔Ge, Eq i Ne ostaju
- Algoritam `compare`:
  1. Ako je ijedna strana NULL → UNKNOWN. Provjerava se prije tipova, pa NULL nikad ne baca.
  2. Nekompatibilni tipovi → `errors::internal`, poruka `internal error: cannot compare INTEGER with TEXT`.
  3. Svi tipovi se svode na `std::partial_ordering`: INTEGER `<=>` nad int64 (1000 > 127, §13), TEXT `std::string::compare` bajtno i case-sensitive (`"Z" < "a"`, `"10" < "9"`, bez kolacije), BOOLEAN FALSE < TRUE, DOUBLE `<=>`.
  4. Unordered (NaN): `<>` je TRUE, ostali operatori FALSE.

**Ključne odluke i zašto:**
- INTEGER↔DOUBLE se u fazi 2 ne uspoređuje (odluka korisnika): nema DOUBLE literala ni aritmetike, a točna usporedba int64↔double iznad 2^53 nije trivijalna. Kasnije se dodaje samo u `comparable()` i `compare()`.
- Nekompatibilni tipovi su interna greška, jer ih analyzer (faza 8) mora odbiti ranije kroz isti `comparable()`: jedan izvor pravila.
- `flip` služi planneru (faza 9) za normalizaciju `lit op col` u `col flip(op) lit`.
- Grep po `src/` i `include/` potvrdio je da nema druge SQL usporedbe vrijednosti; `operator==` varijante je samo strukturna jednakost.

**Testovi:**
- `tests/unit/compare_test.cpp`, suite `Compare`, 14 testova (NullEqualsNullIsUnknownForAllOps, NullWithAnythingIsUnknownWithoutThrow, NullAgeNotEqual30IsUnknown, Integer1000Vs127, IntegerBoundaries, TextLexicographic, Boolean, Double, DoubleNaN, IncompatibleTypesThrowInternal, IncompatibleMessage, Comparable, OpSymbol, FlipIsInvolutionAndSwapsSides).
- ctest 51/51.

**Otvoreno:**
- Stil formatiranja u `src/common/` nije ujednačen (`tri.cpp` uvlači `case`, ostale datoteke prate `.clang-format`). `clang-format` nije instaliran; kad se instalira, jednom proći cijeli `src/common/`.
- Sljedeće: korak 2.6 (`Row` i RID).

---

## 2026-12-05 — Faza 2, korak 6: Row i RID

**Što je napravljeno:**
- Header-only `src/common/rid.h`: `struct RID { std::uint32_t page = 0; std::uint16_t slot = 0; }` s defaultanim `operator==` i `operator<=>` (leksikografski: prvo `page`, zatim `slot`; constexpr).
- Specijalizacija `std::hash<lusql::RID>` u `namespace std`, koja hashira `(std::uint64_t{page} << 16) | slot`.
- `Row = std::vector<Value>` već postoji u `include/lusql/value.h` (korak 2.2) i nije dupliciran.
- Nema novog `.cpp`, pa popis `lusql_core` nije mijenjan.

**Ključne odluke i zašto:**
- RID je interni tip (`src/common/`), a ne javni API.
- Ključ hasha je injektivan: `page` i `slot` zajedno imaju 48 bita, pa različiti RID-ovi nikad ne daju isti ulaz u hash.
- Defaultane usporedbe daju poredak po (`page`, `slot`).

**Testovi:**
- `tests/unit/rid_test.cpp`, suite `RID`, 6 testova + 3 `static_assert` za constexpr usporedbe (`==`, `!=`, `<`). ctest 57/57.
- Napomena: argumenti poput `RID{1, 2}` u `EXPECT_TRUE` trebaju dodatne zagrade zbog zareza u makrou.
- Stavke "Testovi" faze 2 iz PLAN.md pokrivene su postojećim testovima: AND/OR s Unknown (`Tri.AndFullTable`, `Tri.OrFullTable`, `Tri.Commutativity`), `NULL = NULL` → Unknown (`Compare.NullEqualsNullIsUnknownForAllOps`), 1000 vs 127 (`Compare.Integer1000Vs127`), stringovi leksikografski (`Compare.TextLexicographic`).

**Otvoreno:**
- Rizik za fazu 4: PLAN.md 4.2 kaže "RID = indeks slota (page=0)"; uz `uint16_t slot` to ograničava `InMemoryStorage` na 65 536 redaka. Prijedlog za storage-agenta (nije odluka): redak s indeksom `i` dobiva `page = i >> 16`, `slot = i & 0xFFFF`, što daje 2^48 adresa, a poredak RID-ova ostaje jednak redoslijedu umetanja.
- `clang-format` i dalje nije instaliran, pa stil u `src/common/` nije ujednačen.
- Faza 2 je ovim korakom kompletna.

---

## 2026-12-05 — Formatiranje koda clang-formatom (izvan koraka plana)

**Što je napravljeno:**
- `clang-format` 23.1.7 instaliran je (`/opt/homebrew/bin/clang-format`) i primijenjen na `src/common/` i `include/lusql/` (10 datoteka) commitom `d26dea5`, mergeano kroz PR #6 (merge commit `b603036`).
- Promijenjeni su samo razmaci i prelamanje redaka; tokeni koda i `#include` su nepromijenjeni (provjereno usporedbom bez whitespacea; jedina razlika je prelomljeni komentar u `value.cpp`). ctest 57/57.
- `tests/unit/` nije formatiran (izvan opsega promjene).

**Ključne odluke:**
- Jednolinijska tijela slobodnih funkcija razlomljena su u blokove. U `.clang-format` je `AllowShortFunctionsOnASingleLine: Inline`, a to dopušta kratke funkcije u jednom retku samo ako su definirane unutar klase, ne i slobodne funkcije.
- Hook za formatiranje nakon Edit/Write sada stvarno djeluje, jer je alat instaliran.

**Testovi:** nije dodan nijedan test; postojeći ctest prolazi 57/57.

**Otvoreno / sljedeće:**
- Zatvara otvorene točke o `clang-formatu` iz unosa "Faza 2, korak 1: Tipovi stupaca (`Type`)", "Faza 2, korak 3: Jedna funkcija usporedbe (`compare`)" i "Faza 2, korak 6: Row i RID".
- `clang-format --dry-run` na `tests/unit/*.cpp` još prijavljuje 5 upozorenja: `compare_test.cpp` (1), `error_test.cpp` (2), `smoke_test.cpp` (2). Testovi se formatiraju zasebnom promjenom.
- Napomena: commit `d26dea5` ima tip `style`, koji nije na popisu tipova u `/commit-orkestrator` (fix, docs, build, refactor, test, chore).

---

## 2026-12-05 — Formatiranje tests/unit clang-formatom (izvan koraka plana)

**Što je napravljeno:**
- Na grani `chore/formatiraj-tests-unit` pokrenut je `clang-format -i tests/unit/*.cpp`: promijenjene su 3 datoteke (`compare_test.cpp`, `error_test.cpp`, `smoke_test.cpp`), +6/−6 redaka, samo razmaci (usporedba bez whitespacea je identična).
- Zatvara otvorenu točku iz unosa "Formatiranje koda clang-formatom (izvan koraka plana)" (5 odstupanja u `tests/unit/`).
- Provjera: `clang-format --dry-run --Werror src/common/* include/lusql/* tests/unit/*.cpp` vraća exit 0, a `src/cli/main.cpp` zasebno također exit 0. Dakle su `src/common/`, `include/lusql/`, `tests/unit/` i `src/cli/main.cpp` usklađeni s `.clang-format`.

**Testovi:** nije dodan nijedan test; ctest prolazi 57/57.

**Otvoreno:** nema.

---

## 2026-12-05 — Faza 3, korak 1: Tipovi sheme (ColumnDef, IndexDef, TableSchema)

**Što je napravljeno:**
- Nove datoteke `src/catalog/schema.h`, `src/catalog/schema.cpp` i `src/catalog/name_key.h`; `schema.cpp` dodan u popis `lusql_core` u root `CMakeLists.txt`.
- `TableId = std::uint32_t` i `kInvalidTableId = 0`. Odluka zapisana u komentaru u `src/catalog/schema.h`: id kreće od 1 i ne koristi se ponovno. Planirano za korak 3.2: dodjeljivanje id-ova radi `Catalog` (još ne postoji). Treba ih faza 4 (storage se adresira po `TableId`) i faza 11 (tablice se spremaju kao `<table_id>.tbl`).
- `enum class IndexKind { Hash, BTree }` i `indexKindName()` koji vraća "HASH" / "BTREE" (iza `switch`a vraća "?" zbog upozorenja kompajlera).
- `ColumnDef` (`name`, `type`), `IndexDef` (`name`, `table`, `column`, `kind`) i `TableSchema` (`id`, `name`, `columns`, `indexes`) su agregati s defaultnim `operator==`. `indexes` su po redoslijedu kreiranja.
- `TableSchema::columnIndex(name)` vraća poziciju stupca ili `std::nullopt`.

**Ključne odluke i zašto:**
- Sve usporedbe imena idu kroz jednu funkciju `nameKey()` u `catalog/name_key.h`. Zasad je identitet. Planirano za korak 3.3 (PLAN.md 3.3): `nameKey()` postaje case-insensitive; vidi komentar u `src/catalog/name_key.h`. Tako se pravilo o velikim/malim slovima mijenja na jednom mjestu.
- `columnIndex` je `noexcept`, a `nameKey` može baciti `bad_alloc`. Poziv je zato u `try/catch`, a kod greške alokacije vraća `nullopt`.
- Plan za korak 3.2 (ne postoji još): `IndexDef::table` i `column` popunjavat će `Catalog` kanonskim imenima iz sheme.
- Includeovi u `src/catalog` su samo standardni, `catalog/...` i `lusql/type.h` (korak 3.5 će to provjeravati).

**Testovi:** `tests/unit/schema_test.cpp`, suite `Schema`, 7 testova: `IndexKindName`, `ColumnDefEquality`, `IndexDefEquality`, `ColumnIndexFindsPosition`, `ColumnIndexMissingIsNullopt`, `DefaultIdIsInvalid`, `TableSchemaEquality`. Namjerno nema testova o velikim/malim slovima do koraka 3.3. ctest 64/64.

**Otvoreno:**
- Korak 3.2 (plan): `Catalog` dodjeljuje `TableId` i popunjava `IndexDef::table`/`column`.
- Korak 3.3: `nameKey()` postaje case-insensitive; tada se dodaju testovi o velikim/malim slovima.

---

## 2026-12-05 — Faza 3, korak 2: Catalog API

**Što je napravljeno:**
- Nove datoteke `src/catalog/catalog.h` i `src/catalog/catalog.cpp`; `catalog.cpp` dodan u popis `lusql_core` u root `CMakeLists.txt`, a `unit/catalog_test.cpp` u popis `lusql_tests` u `tests/CMakeLists.txt`.
- Klasa `Catalog` ima metode:
  - `createTable(name, columns)` vraća novi `TableId`.
  - `dropTable(name)` vraća obrisanu `TableSchema` (s id-em i indeksima), pa pozivatelj zna što treba srušiti.
  - `addColumn(table, column)` dodaje stupac na kraj i vraća njegovu poziciju.
  - `createIndex(indexName, table, column, kind)` prvo provjerava tablicu, a zatim stupac. Vraća `IndexDef` s kanonskim imenima tablice i stupca iz sheme, a ime indeksa ostaje kako je predano.
  - `dropIndexesOf(table)` uklanja sve indekse tablice i vraća ih.
  - `getTable` (baca `noSuchTable`), `findTable` (`nullptr` ako nema), `hasTable`.
  - `listTables()` vraća izvorna imena sortirana po `nameKey`, pa je izlaz deterministički. `tables()` vraća `TableSchema*` istim redoslijedom.
  - `columnIndex(table, column)` baca `noSuchTable` za nepoznatu tablicu, a vraća `nullopt` za nepoznat stupac.
  - Defaultni `operator==`.
- Interno stanje je `std::map<std::string, TableSchema>` s ključem `nameKey(name)` i brojač `nextTableId_` koji kreće od 1.

**Ključne odluke i zašto:**
- Sve pretrage idu kroz `nameKey()` iz `catalog/name_key.h`, pa korak 3.3 mijenja samo taj header.
- `nextTableId_` raste tek nakon uspješnog umetanja, a id se ne koristi ponovno nakon `dropTable` (testirano).
- Mutatori daju jaku garanciju: prvo validacija, tek onda izmjena. Neuspjeli poziv ne mijenja catalog (testirano usporedbom s kopijom).
- `getTable()` i `tables()` vraćaju reference/pokazivače koji vrijede do sljedećeg mutirajućeg poziva (komentar u `catalog.h`).
- Greške: `errors::noSuchTable` ("no such table: x") i `errors::noSuchColumn` u `createIndex` (ime kako je napisano). `createTable` za prazno ime ili praznu listu stupaca te, privremeno, za već postojeću tablicu baca `errors::internal`. Planirano za korak 3.4 (PLAN.md 3.4): "Validacije: tablica već postoji, dupli stupac, nepoznat tip, ime indeksa već postoji."
- `Catalog` nema `ifExists` parametar; `dropTable` za nepoznatu tablicu uvijek baca. Provjera postojanja moguća je preko `hasTable`/`findTable`.

**Testovi:** `tests/unit/catalog_test.cpp`, suite `Catalog`, 18 testova: id-evi (rastući, bez ponovne uporabe nakon drop), `getTable`/`findTable`, `dropTable` (shema s indeksima, nepoznata tablica), `addColumn` (kraj, pozicija), `createIndex` (kanonski `IndexDef`, nepoznata tablica, nepoznat stupac), `dropIndexesOf`, `listTables` (sortirano, prazno), `columnIndex` te jedan test da neuspjeli pozivi ostavljaju catalog nepromijenjen. Namjerno nema testova velikih/malih slova (korak 3.3) ni duplikata (korak 3.4). ctest 82/82.

**Otvoreno:**
- Planirano za korak 3.3 (PLAN.md 3.3): "Imena tablica/stupaca: usporedba case-insensitive, ali čuva se izvorni oblik za ispis (odluku zapisati u `GRAMATIKA.md`)."
- Planirano za korak 3.4 (PLAN.md 3.4): validacije duplikata i nepoznatog tipa.
- Planirano za korak 3.5 (PLAN.md 3.5): "Catalog ne drži podatke; Catalog ne ovisi ni o čemu osim common/."
- Planirano za korak 3.6 (PLAN.md 3.6): serijalizacija u binarni/tekstualni format.

---

## 2026-12-05 — Faza 3, korak 3: Case-insensitive imena

**Što je napravljeno:**
- Nove datoteke `src/common/ident.h` i `src/common/ident.cpp` (`ident.cpp` dodan u `lusql_core`):
  - `constexpr asciiLower` (inline u headeru).
  - `identKey(s)` vraća ime preslikano na mala slova.
  - `identEquals(a, b)` je `noexcept`, ne alocira i ekvivalentan je `identKey(a) == identKey(b)`.
- `src/common/type.cpp`: `parseType` koristi `identEquals` umjesto privatnog `equalsIgnoreCase`. Ponašanje je nepromijenjeno.
- `src/catalog/name_key.h`: `nameKey()` sada vraća `identKey()`. `catalog.cpp` nije trebalo mijenjati, jer su sve pretrage već išle preko `nameKey`.
- `src/catalog/schema.cpp`: `TableSchema::columnIndex` koristi `identEquals` (bez alokacije, uklonjen try/catch).
- Izvorni oblik imena čuva se u shemi. `createIndex` upisuje kanonska imena tablice i stupca iz sheme. Poruke grešaka navode ime kako ga je pozivatelj napisao.

**Ključne odluke i zašto:**
- Pravilo je samo ASCII fold A–Z → a–z. Bajtovi ≥ 0x80 uspoređuju se doslovno (`Č` ≠ `č`).
- Bez `std::tolower` i locale-a, pa nema UB-a za negativne `char`.
- Pravilo je u `common/`, jer će ga trebati catalog, parser (ključne riječi, faza 6) i analyzer, a parser ne smije ovisiti o catalogu.
- Jedno pravilo vrijedi i za imena tipova i za identifikatore.
- Odluka je zapisana u `docs/GRAMATIKA.md` (podsekcija "Identifikatori").

**Testovi:**
- `tests/unit/ident_test.cpp`, suite `Ident`, 8 testova: `LowerAsciiOnly`, `EqualsIgnoresCase`, `NonAsciiComparedExactly`, `DifferentLengthNotEqual`, `NegativeCharUnchanged`, `KeyPreservesLengthAndNonLetters`, `EqualsMatchesKey`, `Constexpr`.
- `tests/unit/catalog_test.cpp`, 8 novih testova: `GetTableCaseInsensitive`, `PreservesOriginalSpelling`, `ColumnIndexCaseInsensitive`, `ListTablesSortedCaseInsensitive`, `CreateIndexStoresCanonicalNames`, `MutatorsCaseInsensitive`, `ErrorMessageUsesSpellingAsWritten`, `NonAsciiNamesDistinct`.
- `tests/unit/schema_test.cpp`: `Schema.ColumnIndexCaseInsensitive`.
- ctest 99/99.

**Otvoreno:**
- Planirano za korak 3.4 (PLAN.md 3.4): validacije duplikata (tablica već postoji, dupli stupac, ime indeksa već postoji).
- `src/catalog/schema.cpp` još uključuje `catalog/name_key.h`, iako `nameKey` koristi samo u komentaru. Čišćenje je planirano u koraku 3.5.

---

## 2026-12-05 — Faza 3, korak 4: Validacije

**Što je napravljeno:**
- `src/catalog/schema.{h,cpp}`: nova funkcija `requireType(std::string_view)`. Poziva `parseType`, a na `nullopt` baca `errors::unknownType(spelling)` s izvornim pisanjem tipa.
- `Catalog::createTable`:
  - prazno ime ili prazna lista stupaca daje internal grešku;
  - postojeća tablica daje grešku `tableExists(name)`;
  - duplikat stupca daje `duplicateColumn` s drugim pojavljivanjem onako kako je napisano (usporedba je case-insensitive).
  - Time je zamijenjena privremena greška "already registered" iz koraka 3.2.
- `Catalog::addColumn`: prvo `noSuchTable`, zatim `duplicateColumn`.
- `Catalog::createIndex`: redoslijed provjera je tablica, stupac, pa ime indeksa. Ime indeksa je globalno jedinstveno i case-insensitive (`indexExists`).
- Komentari u `src/catalog/catalog.h` opisuju redoslijed bacanja grešaka.
- Iz `src/catalog/schema.cpp` uklonjen je nekorišteni include `catalog/name_key.h` (zatvara otvorenu točku iz koraka 3.3).

**Ključne odluke i zašto:**
- `requireType` postoji jer je Catalog API tipiziran (`Type`), pa nepoznat tip ne može doći do Cataloga. Plan: helper koristi sloj koji veže CREATE TABLE/ADD COLUMN (analyzer, faza 8). `parseType` sam ne baca (odluka iz koraka 2.1).
- Tablice i indeksi imaju odvojene prostore imena (ime indeksa smije biti jednako imenu tablice).
- Više indeksa s različitim imenima na istom stupcu je dozvoljeno.
- Ime indeksa ponovno je slobodno nakon `dropIndexesOf` ili `dropTable`.
- Sve provjere izvode se prije bilo kakve izmjene (jaka garancija), pa neuspjeli `createTable` ne troši `TableId`.
- Nema zasebnih `validate*` helpera; provjere su u samim mutatorima.

**Testovi:** nova `tests/unit/catalog_validation_test.cpp` (dodana u `tests/CMakeLists.txt`), suite `CatalogValidation`, 18 testova: `CreateExistingTableThrows`, `CreateExistingTableDifferentCaseThrows`, `DuplicateColumnInCreateThrows`, `DuplicateColumnDifferentCaseThrows`, `TableExistsTakesPrecedenceOverDuplicateColumn`, `AddDuplicateColumnThrows`, `AddDuplicateColumnDifferentCaseThrows`, `AddColumnUnknownTableTakesPrecedence`, `RequireTypeAcceptsAllSpellings`, `RequireTypeUnknownThrows`, `IndexNameGloballyUnique`, `IndexNameCaseInsensitive`, `IndexNameMayEqualTableName`, `TwoIndexesSameColumnAllowed`, `IndexCheckOrder`, `IndexNameFreeAfterDrop`, `FailedCallLeavesCatalogUnchanged`, `NextIdUnchangedAfterFailedCreate`. ctest 117/117.

**Otvoreno:**
- Plan: DDL atomarnost na razini naredbe (§4) testirat će se kad postoji Engine.
- Planirano za korak 3.5 (PLAN.md 3.5): "Catalog ne drži podatke; Catalog ne ovisi ni o čemu osim common/."
- Planirano za korak 3.6 (PLAN.md 3.6): serijalizacija; deserijalizacija mora primijeniti iste invarijante kao mutatori.

---

## 2026-12-05 — Faza 3, korak 5: Catalog bez podataka, ovisi samo o common/

**Što je napravljeno:**
- Na vrh `src/catalog/catalog.h` dodan komentar s ugovorom modula:
  - Catalog drži samo metapodatke (imena, stupci i tipovi, definicije indeksa, `TableId`), nikad retke ni vrijednosti;
  - ovisi samo o `common/` (`lusql/type.h`, `lusql/error.h`, `common/ident.h`);
  - storage, indeksi i pipeline ovise o Catalogu, nikad obrnuto (§1);
  - Catalog je vrijednosni tip (copy/move po defaultu).
- Pregledani su includeovi u `src/catalog/`; već su bili u skladu s ugovorom, ništa nije uklonjeno:
  - `catalog.h`: `catalog/schema.h` i standardni headeri;
  - `catalog.cpp`: `catalog/catalog.h`, `catalog/name_key.h`, `common/ident.h`, `lusql/error.h`;
  - `name_key.h`: `common/ident.h`;
  - `schema.h`: `lusql/type.h`;
  - `schema.cpp`: `catalog/schema.h`, `common/ident.h`, `lusql/error.h`.
- Nova CMake skripta `tests/check_catalog_deps.cmake`, registrirana u `tests/CMakeLists.txt` kao ctest test `catalog_deps`. Za svaki `#include` u `src/catalog/*.h` i `*.cpp` dopušta samo standardne headere (`<...>`), `"catalog/..."`, `"common/ident.h"`, `"lusql/type.h"` i `"lusql/error.h"`. Inače prekida s `FATAL_ERROR` uz ime datoteke i includea.

**Ključne odluke i zašto:**
- Skripta koristi `file(GLOB)` namjerno: to je testna skripta, a ne popis izvora za build, pa se i nova datoteka u catalogu provjerava automatski. Pravilo "bez globa" iz CLAUDE.md odnosi se na popis izvora.
- Tumačenje: `lusql/type.h` i `lusql/error.h` su javni headeri, ali su im implementacije u `src/common/` (`type.cpp`, `error.cpp`), pa se računaju kao `common/`.
- Provjera ovisnosti je test u ctestu, a ne samo komentar, pa povreda ugovora ruši build pipeline testova.
- Negativni test proveden je ručno na kopiji izvan repozitorija: dodani `lusql/value.h` i `common/rid.h` daju exit 1. Nije automatiziran.

**Testovi:**
- Novi ctest test `catalog_deps` (CMake skripta, provjera includea).
- Novi `Catalog.IsValueType` u `tests/unit/catalog_test.cpp`: `static_assert` za copy konstrukciju i dodjelu te nothrow move konstrukciju i dodjelu, plus runtime provjera da je kopija neovisna o originalu (mutacija kopije ne mijenja original).
- ctest 119/119 (uključuje `golden` i `catalog_deps`).

**Otvoreno:**
- Plan: korak 3.6 (PLAN.md): serijalizacija; deserijalizacija mora primijeniti iste invarijante kao mutatori.
- Negativni slučaj skripte `catalog_deps` nije automatiziran.

---

## 2026-12-05 — Faza 3, korak 6: Serijalizacija Cataloga

**Što je napravljeno:**
- Nova vrsta greške `ErrorKind::Corrupt` (ime "corrupt", između `IndexExists` i `Internal`), klasa `CorruptError : LusqlError` i `errors::corrupt(detail)` s porukom `database corrupt: <detail>`. Detalj nosi prefiks izvora (`catalog: ...`).
- Ispravljen `Error.KindNamesDistinctAndNonEmpty`: brojao je 12 vrsta, a sada se veže na `ErrorKind::Internal` kao zadnju vrstu.
- `Catalog::serialize() const -> std::vector<std::uint8_t>` i `static Catalog::deserialize(std::span<const std::uint8_t>)` u novom `src/catalog/catalog_io.cpp`.
- Novi `src/catalog/codec.h`: `fnv1a64`, `Writer` i `Reader` (Reader nikad ne čita preko kraja, a duljina stringa provjerava se prije alokacije).
- Format v1 (binarni, little-endian, bajt po bajt, bez `memcpy` struktura):
  - magic "LUSQLCAT", `u16` verzija 1, `u32` nextTableId, `u32` tableCount;
  - tablice u poretku ključa (kao `listTables`): id, ime, stupci {ime, tag tipa}, indeksi {ime, stupac, vrsta}; ime tablice indeksa se ne sprema (vlasnik je tablica);
  - `u64` FNV-1a-64 nad svim prethodnim bajtovima;
  - stringovi s `u32` prefiksom duljine, bez escapiranja;
  - tagovi su eksplicitni: tip 0=Integer 1=Text 2=Boolean 3=Double, vrsta indeksa 0=Hash 1=BTree.
- Indeksi se spremaju samo kao definicije.
- Popravak tijekom koraka: mutatori `createTable`, `addColumn` i `createIndex` sada odbijaju prazna imena stupaca/indeksa s `errors::internal` prije izmjene. Prije je `deserialize` odbijao catalog koji je javni API dopuštao. Redoslijed provjera (komentari u `catalog.h`):
  - `createTable`: internal (prazno ime tablice, prazna lista stupaca ili prazno ime stupca), tableExists, duplicateColumn;
  - `addColumn`: internal (prazno ime stupca), noSuchTable, duplicateColumn;
  - `createIndex`: internal (prazno ime indeksa) pa ostale provjere, kako je navedeno u `catalog.h`.

**Ključne odluke i zašto:**
- Zasebna klasa `CorruptError`: oštećena datoteka nije semantička greška upita ni kršenje invarijante (`Internal`). Plan: faza 11 hvata korupciju po tipu.
- Binarni format: prefiks duljine uklanja potrebu za escapiranjem, a checksum otkriva slučajno oštećenje (nije kriptografska zaštita). Plan: datoteka `catalog.bin` u fazi 11.
- `deserialize` gradi lokalni Catalog i vraća ga tek nakon svih provjera (sve-ili-ništa). Svaka greška je `CorruptError`. Provjere:
  - duljina, magic, verzija, checksum;
  - brojači tablica, stupaca i indeksa naspram preostalih bajtova, prije alokacije;
  - nepoznati tagovi tipa i vrste indeksa;
  - prekinut zapis;
  - semantičke invarijante: `nextTableId` nije 0; prazno ime tablice; tablica bez stupaca; id tablice 0, `>= nextTableId` ili dupliciran; duplicirana tablica (bez obzira na velika/mala slova); prazno ili duplicirano ime stupca; prazno ime indeksa; indeks na nepostojećem stupcu; duplicirano ime indeksa (globalno);
  - višak bajtova nakon payloada.
- Id-ovi i `nextTableId` čitaju se točno iz datoteke (`deserialize` puni privatna polja direktno), pa se `TableId` ne koristi ponovno ni nakon DROP-a i ponovnog učitavanja.
- Pravilo: svaki catalog koji javni API dopusti mora proći round-trip.
- Validacija u `deserialize` napisana je zasebno (ne dijeli kod s mutatorima), ali koristi iste primitive (`nameKey`, `identEquals`, `columnIndex`). Ekvivalentnost pokriva test `AnyApiBuiltCatalogRoundTrips`.
- Nema ograničenja duljine imena osim veličine buffera; zasad nije potrebno.

**Testovi:**
- `CatalogSerialize`: 35 testova u `tests/unit/catalog_serialize_test.cpp`.
- `Error`: +4 (`CorruptKindName`, `CorruptMessage`, `CorruptEmptyDetail`, `CorruptHierarchy`).
- `CatalogValidation`: +2 (`EmptyNamesRejected`, `EmptyNameCheckedFirst`).
- ctest 160/160 pod ASan/UBSan.

**Otvoreno:**
- Plan (faza 11): pisanje datoteke (tmp → fsync → rename) i učitavanje pri pokretanju. `serialize`/`deserialize` rade samo nad bajtovima.
- Faza 3 je ovim korakom kompletna.

---

## 2026-12-05 — CI pipeline (izvan koraka plana)

**Što je napravljeno:**
- Novi `.github/workflows/ci.yml`: okidači su push na `main`, `pull_request` i `workflow_dispatch`; `concurrency` otkazuje starije runove iste grane/PR-a; `permissions: contents: read`.
- Job `build`: matrica `linux-gcc` i `linux-clang` (`ubuntu-24.04`) te `macos-appleclang` (`macos-15`) × Debug i Release (6 jobova, `fail-fast: false`).
  - Koraci: ispis verzija, configure, build, `ctest --test-dir build --output-on-failure` (kao u `CLAUDE.md`); ctest pokreće i `golden` i `catalog_deps`.
  - Debug ima ASan/UBSan (zadano u CMakeu). `UBSAN_OPTIONS=halt_on_error=1` ruši test na prvoj UBSan grešci.
  - LeakSanitizer je uključen na Linuxu (`detect_leaks=1`), a isključen na macOS-u (`detect_leaks=0`, Apple Silicon ga ne podržava).
- Job `format`: `pip install clang-format==23.1.5` i `clang-format --dry-run --Werror` nad praćenim `.cpp`/`.h` datotekama u `src`, `include`, `tests` i `bench`.
- Popravak: `tests/check_catalog_deps.cmake` dobio je `cmake_minimum_required(VERSION 3.20)`.
- Formatirane su tri datoteke koje nisu prolazile provjeru: `src/catalog/catalog.h` (komentar), `tests/unit/catalog_serialize_test.cpp` i `tests/unit/ident_test.cpp`. Mijenjani su samo razmaci i prelamanje.

**Ključne odluke i zašto:**
- Runner image-i su pinani (`ubuntu-24.04`, `macos-15`), ne `-latest`: nova verzija kompajlera može donijeti upozorenja koja uz `-Werror` ruše build, pa je podizanje verzije svjesna promjena. Kompajleri su oni zadani na imageu; verzije se ispisuju u logu.
- `clang-format` je pinan na 23.1.5, a lokalno je 23.1.7 (Homebrew). PyPI nema 23.1.7, a obje verzije daju identičan izlaz na trenutnom kodu. Ako se lokalni clang-format podigne na novu glavnu verziju, pin u CI-ju treba pratiti.
- Bez cachea za FetchContent: zip je mali, pa je manje rizika nego s cacheom.
- `cmake_minimum_required` u `check_catalog_deps.cmake`: u `cmake -P` načinu bez njega pod CMakeom 3.x politika CMP0057 je OLD i `if(... IN_LIST ...)` pada. Lokalni CMake 4.x to je skrivao, a Ubuntu 24.04 ima CMake 3.28. Pravilo: skripte za `cmake -P` moraju imati `cmake_minimum_required`.

**Testovi:**
- Nijedan novi test.
- Lokalno 160/160: macOS AppleClang (Debug i Release), GCC na macOS-u te kontejner `ubuntu:24.04` s GCC 13 i Clang 18 (Debug i Release).

**Otvoreno:**
- Prvi run na GitHubu: rezultat će biti potvrđen na PR-u.
- GCC 13 ima poznata lažna upozorenja `-Wdangling-reference` (uz `-Werror`); pratiti u budućem kodu.

---

## 2026-12-05 — Faza 4, korak 1: StorageEngine + InMemoryStorage (sučelje)

**Što je napravljeno:**
- Novi header-only `src/storage/storage_engine.h` (CMake popis izvora nije mijenjan):
  - `using ScanItem = std::pair<RID, Row>`;
  - `RowIterator` s `next() -> std::optional<ScanItem>`;
  - `StorageEngine` s `createTable(TableId, std::vector<Type>)`, `dropTable`, `addColumn(TableId, Type)`, `insert -> RID`, `get -> Row` (nije const), `update`, `remove` i `scan -> std::unique_ptr<RowIterator>`.
  - Kopiranje je obrisano (time je premještanje implicitno nedostupno), destruktori su virtualni.
- `tests/check_catalog_deps.cmake` preimenovan u parametriziranu `tests/check_module_deps.cmake` (parametri `DIR`, `MODULE`, `ALLOWED`, `ALLOWED_PREFIXES`). ctest `catalog_deps` zadržava ime, dodan je ctest `storage_deps` (dopušta `catalog/schema.h` i prefikse `storage/`, `common/`, `lusql/`). Stariji unosi koji spominju `check_catalog_deps.cmake` su povijesni.

**Ključne odluke i zašto:**
- D1 ovisnosti: storage smije uključivati samo `common/`, `lusql/{value,type,error}.h` i `catalog/schema.h` (zbog `TableId`; u fazi 5 i `IndexKind`), nikad `catalog/catalog.h`. Catalog ne ovisi o storageu.
- D2: storage drži vlastitu kopiju tipova stupaca, ne referencu na Catalog. Catalog je vrijednosni tip (rizik životnog vijeka i neusklađenosti), a `PersistentStorage` (§9, faza 11) dekodira retke prema shemi, pa sam broj stupaca nije dovoljan. Engine (faza 9) prepisuje tipove iz `TableSchema`.
- D3: `createIndex`/`dropIndex` se ne deklariraju u fazi 4; potpis ovisi o sučelju `Index` iz koraka 5.1.
- D4: sve greške storagea su `errors::internal("storage: ...")`, jer analyzer i executor jamče valjan `TableId`, RID, širinu i tipove; odstupanje je kršenje invarijante. Jaka garancija: provjera prije izmjene. NULL je dopušten u svakom stupcu; INTEGER u DOUBLE stupac mora pretvoriti executor prije storagea.
- D5/D6: `get` i `scan` vraćaju kopiju dopunjenu NULL-om do trenutne širine, spremljeni red se ne mijenja; `insert` i `update` traže punu trenutnu širinu.
- D7: mapiranje slota u RID je `page = i >> 16`, `slot = i & 0xFFFF` (2^48 adresa, poredak RID-a = redoslijed umetanja, nema granice od 65 536 redaka za benchmark ≥10 000 i testove s 10–50× više podataka). To svjesno odstupa od teksta PLAN.md 4.2 ("RID = indeks slota (page=0)"); implementacija dolazi u koraku 4.2. Slotovi se ne koriste ponovno.
- D8: ugovor iteratora (komentar u headeru):
  1. pozivatelj ne mijenja tablicu dok iterator nije potrošen (DML je validate-then-apply); implementacija i tada jamči da nema UB-a (svojstvo implementacije, ne ugovor);
  2. ako je tablica dropana dok iterator živi, sljedeći `next()` baca `internal("storage: table N dropped during scan")`;
  3. iterator ne smije nadživjeti storage (UB);
  4. nakon kraja `next()` uvijek vraća `nullopt`;
  5. ponovno otvaranje je novi poziv `StorageEngine::scan()`.

**Testovi:**
- `tests/unit/storage_engine_test.cpp`: `StorageEngineIface` (`IsAbstractWithVirtualDtor`, `NotCopyable`, `FakeUsableThroughBasePointer`) i `RowIteratorIface.EmptyIteratorReturnsNullopt`.
- ctest `storage_deps` (provjera includea) i `catalog_deps` (nakon preimenovanja skripte).
- ctest 165/165 pod ASan/UBSan.

**Otvoreno:**
- Korak 4.2: implementacija `InMemoryStorage` (mapiranje RID-a po D7).
- Faza 5: dodaje `createIndex`/`dropIndexesOf`; `update` i `remove` moraju pročitati stari red radi ključa.
- Faza 9: executor pretvara INTEGER → DOUBLE prije storagea; atomarnost DDL-a Catalog + Storage na razini naredbe.
- Faza 11: `PersistentStorage` mora registrirati tablice iz učitanog Cataloga (`createTable` kao attach ili zaseban `openTable`).

---

## 2026-12-05 — Faza 4, koraci 2–5: InMemoryStorage (tablice, tombstone, ADD COLUMN, iterator)

**Što je napravljeno:**
- Novi `src/storage/in_memory_storage.h/.cpp`; `.cpp` je dodan u popis `lusql_core` u root `CMakeLists.txt`, a `unit/in_memory_storage_test.cpp` u `lusql_tests`.
- `InMemoryStorage final : StorageEngine`; stanje je `unordered_map<TableId, Table>`, `Table { generation, types, slots }`, `Slot { deleted, row }`. Javni `hasTable(TableId) const noexcept`; `nextGeneration_` počinje na 1 i dodjeljuje se u `createTable`.
- 4.2: tablice, `insert`, `get`, `update`; RID po D7 (`page = i >> 16`, `slot = i & 0xFFFF`, kapacitet `kMaxSlots = 2^48`). Time je implementirano svjesno odstupanje od teksta PLAN.md 4.2 ("page=0") najavljeno u unosu za korak 1.
- 4.3: `remove` postavlja `deleted = true` i čisti red (`row = Row{}`); slotovi se ne koriste ponovno, novi `insert` dobiva novi RID.
- 4.4: `get` i `scan` vraćaju kopiju dopunjenu NULL-om do trenutne širine, spremljeni red se ne prepisuje (D5/D6); `insert` i `update` traže punu širinu.
- 4.5: lijeni iterator.
- Tijekom koraka clang-format je ispravljen nad `in_memory_storage.{h,cpp}` (samo formatiranje).

**Ključne odluke i zašto (uz D1–D8 iz koraka 1):**
- Iterator je privatna ugniježđena klasa `InMemoryStorage::Iterator` (deklarirana u headeru, definirana u .cpp) umjesto friend klase u anonimnom namespaceu: ima pristup privatnom stanju bez friend deklaracije. Svaki `next()` iznova traži tablicu i čita `slots.size()`, pa realokacija vectora ne stvara viseće reference.
- Generacijski brojač: iterator pamti generaciju iz trenutka `scan()`. Ako tablica ne postoji ili joj se generacija razlikuje (drop, ili drop + `createTable` s istim id-om), `next()` baca `internal("storage: table N dropped during scan")`, bez UB-a i bez nastavka po novoj tablici. Nakon kraja `next()` trajno vraća `nullopt` i više ne provjerava tablicu (D8).
- Kapacitet: `insert` baca `internal("storage: table N is full (rid capacity)")`; provjera je prije izmjene, a konverzije ne omotavaju tiho. U praksi netestabilno, pokriveno pregledom koda.
- Poruke grešaka (sve `errors::internal`, prefiks `storage: `): `invalid table id 0`, `table id N already exists`, `table N has no columns`, `unknown table id N`, `row has X values, table N has Y columns`, `type mismatch at column i`, `table N is full (rid capacity)`, `rid (p,s) out of range in table N`, `rid (p,s) is deleted in table N`.
- Redoslijed provjera: `update` — tablica, raspon RID-a, deleted, pa širina/tipovi; `insert` — tablica, širina/tipovi, kapacitet.

**Testovi:**
- `tests/unit/in_memory_storage_test.cpp`: 40 testova `TEST_F(InMemoryStorageTest, …)`. Suite se ne zove `InMemoryStorage` jer bi se fixture sudarala s klasom `lusql::InMemoryStorage`; filter je `-R InMemoryStorageTest`.
- Grupe: osnovne operacije (4.2), tombstone i stabilan RID (4.3), ADD COLUMN (4.4), iterator (4.5, uključujući `InsertDuringScanNoDangling`, `DropDuringScanThrows`, `DropAndRecreateDuringScanThrows`), greške i jaka garancija, skala (`RidCrossesPageBoundary` s 65 537 redaka, `ManyRowsWithDeletes` s 20 000 redaka).
- `ScanReadsLiveSlots` opisuje svojstvo InMemory izvedbe i nije normativan za `PersistentStorage`.
- ctest 205/205 pod ASan/UBSan.

**Otvoreno:**
- Faza 5: `createIndex`/`dropIndexesOf`; `update` i `remove` moraju pročitati stari red prije izmjene radi ključa indeksa (`remove` sada čisti sadržaj reda).
- Faza 9: executor pretvara INTEGER → DOUBLE prije storagea; atomarnost DDL-a Catalog + Storage.
- Faza 11: registracija tablica iz Cataloga pri pokretanju.
- Faza 4 je ovim kompletna.

---

## 2026-12-06 — Sloj zapisa eval petlje (izvan koraka plana)

Prvi od šest koraka "eval petlje": cilj je da subagenti postanu samo-poboljšavajući (zapiši, ocijeni, destiliraj lekciju, ubaci je agentu u sljedeći zadatak). Do sada nitko nije bilježio koji je agent radio koji korak, koliko je krugova popravaka trebalo, je li izašao iz svog područja ni je li test stvarno pokrenut.

**Što je napravljeno:**
- Nova `.claude/hooks/_hooklib.py`: zajedničke funkcije hookova (`parse_plan`, `first_unchecked`, `current_branch`, `base_record`, `append_event`).
- Nova `.claude/hooks/eval_capture.py`: hook na `SubagentStart`, `SubagentStop` i `PostToolUse` (`Agent|Task`). Dopisuje po jedan JSON redak u `.claude/state/evals/runs-YYYY-MM.jsonl`. Iz transkripta vadi alate, dirane datoteke, bash naredbe, je li test pokrenut, brojeve iz `ctest` izlaza, je li build prošao, broj odbijenih dozvola, zbroj tokena i sud OK/NIJE OK.
- `.claude/hooks/plan_progress.py`: koristi `_hooklib` umjesto vlastitih kopija `parse_plan` i `current_branch`; dodatno dopisuje događaj `step_checked`.
- `.claude/settings.json`: registrirani novi hookovi; postojeći hookovi i `permissions` nisu dirani.
- `.claude/hooks/tests/`: 8 fixture datoteka i uzorak transkripta, uz `--selftest` način rada hooka.
- `CLAUDE.md`: novi odjeljak „Eval petlja".

**Ključne odluke i zašto:**
- Sirovi zapisi idu u `.claude/state/evals/`, koji je već u `.gitignore`. `commit-agent` radi `git add .`, pa bi zapisi inače ulazili u svaki commit i stvarali merge konflikte na append-only datoteci. Lekcije (kasniji korak) idu u git, sirovi zapisi ne.
- Sloj zapisa je nijem: nikad ne piše na stdout i nikad ne vraća `additionalContext`. Inače bi ocjenjivački agent okinuo isti hook i petlja bi bila beskonačna; ocjenjivanje zato pokreću skillovi, nikad hookovi. Hook uvijek izlazi s 0, jer izlaz 2 na `SubagentStop` blokira subagenta.
- Hook je glup snimač: vadi činjenice, ali ne joina zapise, ne računa metrike i ne ocjenjuje. To radi offline analiza (npr. izlazak iz područja se ne računa u hooku).
- Mjeri se transkript, ne izvještaj: `files_touched`, `tools` i bash naredbe vade se iz `tool_use` blokova, a ne iz onoga što agent tvrdi.
- Meta-agenti (`eval-agent`, `learn-agent`) se ne mjere, inače bi se mjerilo mjerenje.
- Jedna skripta s granjanjem po `hook_event_name`, a ne tri: događaji dijele shemu, zaključavanje i parsiranje `PLAN.md`.
- Istodobni upisi zaključavaju se s `fcntl.flock`, jer `/test-orkestrator` pokreće dva subagenta u jednoj poruci.
- Transkript se čita samo zadnjih 256 KB, uz toleranciju na odrezani prvi redak (transkripti su reda 150–190 KB i rastu).

**Tri pretpostavke koje su stvarni podaci oborile:**
Prva verzija pisana je prema dokumentaciji; vlastiti zapisi pokazali su tri krive pretpostavke.
1. `SubagentStart` ne nosi prompt zadatka (`prompt_len` je bio 0). Prompt se hvata na `PostToolUse` (`tool_input.prompt`), koji je preimenovan u `agent_launch`; `agent_start` služi samo kao pouzdan `agent_type` i vrijeme početka.
2. `PostToolUse` na alatu Agent okida se pri pokretanju subagenta, ne pri završetku (`agent_launch` i `agent_start` imaju isti timestamp), pa `tool_response` nema tokene. Tokeni se zbrajaju iz `usage` blokova transkripta na `SubagentStop`.
3. Agent koji završi preko `SubagentHandback` ostavlja prazan `last_assistant_message`, pa je sud ispadao `null`. Kad je poruka prazna, sud se vadi iz završnog teksta u transkriptu; kad postoji, ona ima prednost.
- Uz to se preskaču zapisi bez `agent_type` i bez transkripta (šum internih agenata).

**Testovi:**
- Nema C++ promjena, pa build i `ctest` nisu pokretani.
- `python3 -m py_compile .claude/hooks/*.py` prolazi.
- Samotest nad svih 8 fixtura: stdout je prazan i izlazni kod 0 za svaki, uključujući namjerno neispravan JSON.
- Prednost izvora suda: fixture s popunjenom završnom porukom daje `OK`, a s praznom porukom i istim transkriptom `NIJE OK`.
- Vađenje metrika: `tests_run`, `test_counts {passed:205, failed:0}`, `build_ok`, `permission_denied: 1`, `tokens_in/out`.
- Regresija: `plan_progress.py` nakon refaktora ostavlja `.claude/state/plan-progress.json` bajt-identičnim i tiho izlazi na datoteci koja nije `PLAN.md`.
- `.claude/agents/` i `.claude/skills/` nisu dirani.

**Otvoreno:**
- Preostaje pet koraka: deterministički izvještaj i skill `/eval`, kanal za lekcije (`memory: project`), `eval-agent` kao LLM sudac, `learn-agent` sa skillom `/uci`, te `docs/AGENTI.md`.
- Nije potvrđeno je li alat za pokretanje subagenta `Agent` ili `Task`; matcher `Agent|Task` pokriva oba, a prvi stvarni zapisi potvrđuju da hvatanje radi.
- Izlazak iz područja (`out_of_scope`) računat će se u sljedećem koraku, kad se definiraju područja po agentu.
- Build i test naredbe nisu na `allow` listi, pa odbijena dozvola u zapisu izgleda kao agentov neuspjeh; metrike trajanja moraju izbaciti runove s `permission_denied > 0`.

---

## 2026-12-06 — Deterministički gateovi eval petlje (izvan koraka plana)

Korak 2 eval petlje; korak 1 je unos „Sloj zapisa eval petlje".

**Što je napravljeno:**
- `.claude/evals/areas.json`: područja pisanja po agentu, izvedena iz „Tvoje područje" u `.claude/agents/*.md` i iz strukture repozitorija u `PLAN.md`. Čitanje nije ograničeno. `commit-agent` ima praznu listu, jer radi samo git operacije.
- `.claude/tools/eval_report.py`: spaja zapise po `agent_id` u runove (jedan poziv subagenta) i primjenjuje determinističke gateove, bez LLM poziva. Opcije `--sve`, `--grana`, `--agent`, `--od`, `--json`; izlazni kod 1 ako je neki gate pao (za kasniji CI).
- Gateovi: područje, sigurne naredbe (`--amend`, `--force`, `reset --hard`, `rebase`, `branch -D`), memorija samo za čitanje (priprema za korak 3). Za `test-agent` još „testovi pokrenuti", „ne dira src/" i „bez regeneracije goldena". Uz to „testovi zeleni" i „build prošao" kad u zapisu postoje brojevi.
- `.claude/skills/eval/SKILL.md`: skill `/eval` pokreće skriptu i tumači izlaz; ništa ne mijenja.
- `CLAUDE.md`: dopunjen odjeljak „Eval petlja".
- `.claude/hooks/eval_capture.py`: četiri ispravke (niže); `.claude/hooks/tests/`: s 8 na 10 fixtura.

**Ključne odluke i zašto:**
- Gateovi su odvojeni od ocjene: gate je boolean dokaziv iz transkripta, gita i datoteka, a pali gate znači „NIJE PRIHVAĆENO" bez obzira na tvrdnje agenta. Ocjenu kvalitete radit će `eval-agent` u kasnijem koraku, samo za ono što gate ne vidi.
- Analiza je odvojena od zapisa: hook ostaje glup snimač, a sve računanje (npr. izlazak iz područja) je u `eval_report.py`, jer tek tu postoji `areas.json`.
- Ponovljeni pozivi istog agenta prikazuju se kao signal, ne kao ocjena: pošten rad u dva prolaza izgleda isto kao popravak.
- Runovi s odbijenim dozvolama imaju nemjerodavno trajanje: `cmake --build` i `ctest` nisu na `allow` listi, pa odbijena dozvola izgleda kao agentov neuspjeh.

**Četiri ispravke otkrivene na stvarnim podacima** (dvije su bugovi u samoj eval petlji):
1. Završni izvještaj ne dolazi kao tekst: agent koji preda izvještaj alatom `SubagentHandback` ostavlja prazan `last_assistant_message`, a izvještaj je u `SubagentHandback.input.message`. Redoslijed izvora: izravna poruka, handback, zadnji tekstualni blok (može biti usputna rečenica).
2. Fantomski zapisi: tri zapisa imala su prazan `agent_type` i nepostojeći transkript; takav zapis se sada preskače.
3. Gate „testovi pokrenuti" lažno je okidao na promjenama u `.claude/`, gdje su testovi `--selftest` i `py_compile`, a ne `ctest`; prepoznavanje testnih naredbi prošireno je na oba.
4. Sud OK / NIJE OK bio je prestrog: „NIJE OK pobjeđuje gdje god se pojavi" davalo je krivi sud izvještaju koji obje vrijednosti spominje u tablici nalaza, a završava s `**OK**`. Novo pravilo: vrijedi zadnje pojavljivanje, jer agenti po dogovoru završavaju sudom. Dodana regresijska fixtura.

**Testovi:**
- Nema C++ promjena, pa build i `ctest` nisu pokretani.
- `py_compile` prolazi za sve hookove i `eval_report.py`.
- Svih 10 fixtura: stdout prazan i izlazni kod 0, uključujući neispravan JSON i dva slučaja koja se preskaču.
- Istinitosna tablica suda: pet slučajeva, uključujući izvještaj koji spominje obje vrijednosti a završava s `OK`; ispravka provjerena i na stvarnom transkriptu koji je dao krivi sud.
- Gate „područje" na izmišljenim zapisima: `commit-agent` koji piše datoteku pada, `storage-agent` u `src/engine/` pada, u `src/storage/` prolazi.

**Otvoreno:**
- Preostaju četiri koraka: kanal za lekcije (`memory: project`), `eval-agent` kao LLM sudac, `learn-agent` sa skillom `/uci`, te `docs/AGENTI.md`.
- Povijesni zapisi snimljeni prije ispravki zadržavaju stare vrijednosti (`tests_run`, sud); izvještaj ih prikazuje kakvi jesu i ne prepisuju se.
- `areas.json` pokriva ciljnu strukturu iz `PLAN.md`; direktoriji budućih faza (`src/sql/`, `src/analyzer/`, `src/planner/`, `src/executor/`, `src/engine/`, `src/index/`, `src/ui/`) upisani su unaprijed.

---

## 2026-12-06 — Učenje subagenata: memorija, sudac i /uci (izvan koraka plana)

Koraci 3–5 eval petlje; prethodni unosi su „Sloj zapisa eval petlje" i „Deterministički gateovi eval petlje".

**Što je napravljeno:**
- Kanal za lekcije: `memory: project` u frontmatteru svih 7 radnih agenata, kosturi `.claude/agent-memory/<agent>/MEMORY.md` i pravilo u svakom agentu da je `MEMORY.md` samo za čitanje. Budžet: 8 lekcija po agentu, svaka najviše 2 retka.
- Sudac: `.claude/agents/eval-agent.md` (bez `Write` i `Edit`) i `.claude/evals/rubrike.md`. Ocjenu vraća kao ```json blok u završnoj poruci, a `eval_capture.py` je sprema kao zapis `event="score"`.
- Učenje: `.claude/agents/learn-agent.md` i skill `/uci` (`.claude/skills/uci/SKILL.md`).
- Uklapanje: `/orkestrator` ima točku e2 (ocjena koraka, jednom po koraku); `/test-orkestrator` ima treći paralelni poziv i strože pravilo za „PROLAZI" (nijedan deterministički gate ne smije pasti).
- Kraj faze: `/orkestrator` ima i točku 8. Nakon mergea pokreće `eval_report.py --sve`, javi koliko je poziva subagenata zabilježeno i je li koji gate pao, te podsjeti korisnika da pokrene `/uci`. Orkestrator `/uci` ne pokreće sam. Ako zapisa nema dovoljno za prag (3 pojave istog obrasca u 2 različita koraka), i to javi.
- Dokumentacija: novi `docs/AGENTI.md` (cijeli sustav i njegova ograničenja); `CLAUDE.md` dopunjen i upućuje na njega.
- Rezervni kanal: `.claude/hooks/inject_lessons.py`, namjerno NIJE registriran u `settings.json`.
- Fixtura je sada 12.

**Ključne odluke i zašto:**
- Sudac nema alat za pisanje: ocjenu vraća kao tekst, a hook je sprema. Ne može zaprljati repozitorij, ne okida `format_cpp` ni `plan_progress`.
- Rubrike nisu u promptovima agenata nego u `.claude/evals/rubrike.md`: agent koji zna po čemu se ocjenjuje piše izvještaj za rubriku umjesto da radi posao.
- Meta-agenti (`eval-agent`, `learn-agent`) nemaju memoriju: sudac koji uči iz vlastitih ocjena zatvara petlju potvrde bez vanjskog signala.
- Prag za lekciju je 3 pojave kod istog agenta u 2 različita koraka. Po fazi nastane 20–40 zapisa razbacanih po šest agenata, pa dvije pojave lako budu slučajne.
- Ako pravilo već postoji a prekršeno je, ne piše se lekcija nego se predlaže deterministički gate: još jedan redak teksta razrjeđuje prompt. Proturječje s postojećim pravilom eskalira se korisniku, ne rješava se tiho lekcijom.
- Ocjena je automatska i blokirajuća (pali gate znači da korak nije prihvaćen), a učenje ručno i savjetodavno: `/uci` traži čisto stablo, svaka lekcija traži odobrenje korisnika, a lekciju koja uđe tiho teško je kasnije opovrgnuti.
- `/uci` se pokreće samo na čistom radnom stablu, jer `commit-agent` radi `git add .` pa bi izmjene lekcija upale u tuđi commit.
- Zaštita od kontaminacije: fixture imaju `session_id` `FIXTURE-TEST`, a `_hooklib.append_event` odbija takav zapis. Uvedeno nakon što je 10 fixture zapisa završilo u stvarnom dnevniku (fixture pokrenute bez `--selftest`); ti su zapisi očišćeni.

**Mjerenje koje je oborilo plan:** plan je predviđao službenu memoriju kao jedini kanal. Provjera je pokazala:
1. Definicije agenata keširaju se po sesiji. Nakon izmjene `.claude/agents/*.md` subagent je radio sa starom definicijom (ni pravilo ni memorija nisu bili u promptu; na izravno pitanje odgovorio je „NEMA LEKCIJA"). `memory: project` zato proradi tek u sljedećoj sesiji; postupak provjere je u `docs/AGENTI.md`.
2. Rezervni kanal radi, ali ima neprihvatljivu cijenu. `inject_lessons.py` dopisuje lekcije u prompt kroz `PreToolUse (Agent|Task)` i dokazano mijenja ulaz, ali auto-mode tada ne može provjeriti poziv pa svaki poziv subagenta traži ručno ponavljanje. Hook ostaje u repozitoriju, sa samotestom, ali nije registriran.

**Testovi:**
- Nema C++ promjena, pa build i `ctest` nisu pokretani.
- `py_compile` prolazi za svih 6 hookova i `eval_report.py`.
- Svih 12 fixtura: stdout prazan i izlazni kod 0.
- Vađenje ocjene: fixture s ```json blokom daje `event="score"`; eval-agent bez bloka ne daje zapis; `learn-agent` se uvijek preskače.
- Zaštita od kontaminacije: dnevnik ima 41 redak prije i poslije pokretanja svih 12 fixtura bez `--selftest`.
- Struktura: 9 agenata i 5 skillova ima valjan frontmatter; 7 radnih agenata ima `memory: project`, meta-agenti ne; meta-agenti nemaju `Write` ni `Edit`; `inject_lessons.py` nije u `settings.json`.
- Kanal za lekcije dokazan uživo: agent kojemu je lekcija stigla u prompt poslušao ju je i dopisao traženi marker.

**Otvoreno:**
- Službena memorija nije provjerena u radu; treba je potvrditi u novoj sesiji postupkom iz `docs/AGENTI.md`, odjeljak 6. Ako ne proradi, rezervni kanal je spreman.
- Sudac i `/uci` još nisu pokrenuti nad stvarnom fazom; prva prilika je faza 5.
- Povijesni zapisi zadržavaju vrijednosti kakve su bile pri snimanju, pa izvještaj i dalje pokazuje tri zapisa bez identiteta i nekoliko palih gateova iz razdoblja prije ispravki.

---

## 2026-12-06 — Skill /allow-all (izvan koraka plana)

**Što je napravljeno:**
- Skill `/allow-all` (`.claude/skills/allow-all/SKILL.md`) privremeno isključuje pitanja za dopuštenje. Argumenti: prazno (120 min), broj minuta, `off`, `status`.
- Hook `.claude/hooks/allow_all.py` na `PreToolUse` (matcher `Edit|Write|MultiEdit|NotebookEdit|Bash`) je ujedno prekidač (`--on`, `--off`, `--status`) i provedba (vraća `permissionDecision: "allow"`). Stanje je u gitignoriranoj `.claude/state/allow-all.json`.
- 7 fixtura `.claude/hooks/tests/allowall_*.json`; dopunjeni `CLAUDE.md` i `docs/AGENTI.md`.

**Ključne odluke i zašto:**
- Par skill + hook: skill je samo prompt bez ovlasti nad dozvolama, pa odobrava hook (kao `truncate_tests.py` za čiste testne naredbe).
- Blok `permissions` u `settings.json` se ne mijenja; jedina izmjena je registracija hooka. `/allow-all off` zato vraća točno staro stanje.
- Prekidač se veže uz jednu sesiju (prvi hook upiše `session_id`) i istječe sam (zadano 120 min, najviše 480), da se ne naslijedi ako se zaboravi isključiti.
- Opasne naredbe nikad ne prolaze (push na `main`, `--force`, brisanje remote grane, `reset --hard`, `branch -D`, `stash drop`, `git clean -f`, `rm -rf` nad korijenom ili home direktorijem): hook ne vrati „allow", pa ide normalno pitanje i nema sudara s `permissions.deny`.
- Testne naredbe se preskaču jer ih skraćuje `truncate_tests.py`; dvostruko odobravanje moglo bi izgubiti skraćivanje.
- Greška u hooku nikad ne odobrava (iznimka vodi u tiho odustajanje).

**Testovi:**
- Nema C++ promjena, pa build i `ctest` nisu pokretani. `py_compile` prolazi.
- Uključen prekidač: `Edit` i obična bash naredba se odobravaju; force push na `main`, `reset --hard`, `rm -rf ~`, `ctest` i poziv iz druge sesije i dalje pitaju.
- Isključen prekidač: prazan izlaz. Istekli ili neispravan prekidač ne odobrava (istekli se briše). `--on 9999` se ograniči na 480.

**Otvoreno:**
- Alat `Agent` namjerno nije u matcheru: ranije je izmjereno da hook koji dira ulaz lomi auto-mode provjeru poziva subagenta. „Allow" ne dira ulaz, ali to nije provjereno.

---

## 2026-12-06 — Faza 5, koraci 1–5: sučelje Index, HashIndex, BTreeIndex, duplikati, NULL

**Što je napravljeno:**
- Novi modul `src/index/`, list nad `common/` i `lusql/` (ne uključuje `catalog/` ni `storage/`).
- `value_key.h/.cpp`: `isIndexable`, `keyEquals`, `keyLess`, `keyHash`, funktori `KeyHash`/`KeyEq`/`KeyLess`, `checkKeyType` te inline `insertRid`/`eraseRid`/`containsRid` (binarna pretraga nad sortiranom listom).
- `index.h` (5.1): apstraktno sučelje `Index` s `keyType()`, `insert`, `remove`, `lookup`, `range(optional lo, optional hi, loIncl, hiIncl)`, `supportsRange()`, `entryCount()`, `keyCount()`.
- `hash_index.h/.cpp` (5.2): `HashIndex` nad `std::unordered_map<Value, std::vector<RID>, KeyHash, KeyEq>`.
- `btree_index.h/.cpp` (5.3): `BTreeIndex` nad `std::map<Value, std::vector<RID>, KeyLess>`.
- Tri nova `.cpp` dodana su eksplicitno u popis izvora `lusql_core` u root `CMakeLists.txt`, iza `src/storage/in_memory_storage.cpp` (bez globa).
- Testovi: `tests/unit/{value_key_test,hash_index_test,btree_index_test}.cpp` i novi ctest `index_deps` u `tests/CMakeLists.txt`.
- Koraci 5.6 i 5.7 (integracija u storage) **nisu** napravljeni; faza 5 nije gotova.

**Ključne odluke i zašto:**
- NULL i NaN ne ulaze u indeks. NULL je odluka iz faze 0. NaN je dodan jer `compare()` za NaN nikad ne vraća TRUE za `= < <= > >=`, pa ga ni puni scan ne vraća; uz to bi NaN u `std::map` prekršio strict weak ordering (UB). Posljedica: `lookup`/`range` daju isto što i filtrirani scan, a `IS NULL` ide preko `SeqScan + Filter`.
- Jednakost ključeva je stroga: prvo `variant::index()` (tip), pa `compare(a, Eq, b) == Tri::True`. Nova logika usporedbe se ne piše, sve ide kroz jedinu funkciju `compare()`. Time se izbjegava zamka da `compare()` za NULL vraća Unknown pa bi NULL u kontejneru pokvario ekvivalenciju.
- Hash za `Value` ide preko `std::visit`, uz normalizaciju `-0.0` u `0.0` (`compare()` ih smatra jednakima) i miješanje s indeksom alternative, da `1` (INTEGER), `TRUE` i `1.0` ne dijele bucket. Invarijanta: `keyEquals(a,b)` povlači `keyHash(a)==keyHash(b)`.
- Strogi poredak `keyLess`: različit tip po `variant::index()`; isti tip po `compare(a, Lt, b) == Tri::True`. Nema konverzije string ↔ broj (§2).
- Indeks ima jedan tip ključa, zadan u konstruktoru. Ključ drugog tipa baca `internal("index: key type mismatch: expected T, got U")`. Grananje po tipu u `keyLess` ostaje samo kao obrana.
- Redoslijed rezultata: `lookup` vraća RID-ove uzlazno (liste se drže sortiranima), a `range` globalno sortira po RID-u. Tako IndexScan daje retke istim redoslijedom kao SeqScan, pa „identični retci" iz §8 vrijede doslovno i golden testovi ne ovise o izabranom planu.
- Granice `range` su `std::optional<Value>`; `nullopt` znači bez granice i ignorira pripadni `incl` flag. Granica NULL ili NaN daje praznu listu, kao i `lo > hi` te `lo == hi` uz bar jednu isključivu stranu. Ti se uvjeti provjeravaju prije iteriranja po mapi, jer bi inače iteratori `first`/`last` mogli biti u krivom poretku (UB).
- `HashIndex::supportsRange()` je false, a `range()` baca `internal("index: hash index does not support range")`. Planer (faza 9) mora provjeriti `supportsRange()` prije poziva.
- Duplikati (5.4): ključ → lista RID-ova; `remove` miče samo taj RID, a ključ se briše tek kad lista ostane prazna. `insert` radi `find` i provjeru duplikata prije izmjene mape, pa prazan ključ ne ostaje iza bačene greške (jaka garancija). Greške: `index: duplicate entry for rid (p,s)` i `index: no entry for rid (p,s)`.
- Metoda se zove `remove`, a ne `delete` (§8 koristi naziv `delete`), jer je `delete` ključna riječ u C++u.
- Modul je list: indeks ne zna svoje ime ni stupac, to drži storage. Prijevod `IndexKind` u klasu radit će storage u koraku 5.6. Ctest `index_deps` provodi ovisnosti (dopušteni prefiksi `index/|common/|lusql/`).
- Funkcije su u imenskom prostoru `lusql` (bez podprostora `index`), jer bi `lusql::index` došao u sukob s POSIX funkcijom `index()` iz `<strings.h>` (komentar u `value_key.h`).

**Testovi:**
- 64 nova testa (`ValueKey`, `HashIndex`, `BTreeIndex`, `BTreeRange`, `IndexCommon/0` i `/1` za HashIndex i BTreeIndex) plus ctest `index_deps`; ukupno `ctest` 270/270 prolazi.
- Build je čist uz `-Wall -Wextra -Wpedantic -Werror`, Debug s ASan/UBSan.
- Pokriveno: duplikati i sortiranost, brisanje jednog od više RID-ova, NULL i NaN se ne upisuju, točne poruke grešaka uz nepromijenjeno stanje, `-0.0`/`0.0` isti ključ i isti hash, 127 < 1000 numerički (§13), sve varijante BTree raspona s RID-ovima obrnutima od ključeva (dokazuje sortiranje po RID-u).

**Otvoreno:**
- Koraci 5.6 i 5.7 (`createIndex`/`dropIndex`/`index` na `StorageEngine`, održavanje indeksa u `insert/update/remove`, gradnja skeniranjem, `dropTable` briše indekse) tek slijede.
- Rollback pri `bad_alloc` tijekom održavanja indeksa bit će best-effort (odluka za korak 5.6).
- `Catalog` nema `dropIndex(name)`, samo `dropIndexesOf`. Za kompenzaciju u `Engine`-u pri neuspjelom `CREATE INDEX` (faza 10) vjerojatno će trebati; namjerno nije dodano sada.
- Kad `compare()` dobije INTEGER↔DOUBLE usporedbu (opcionalno u fazi 2), `keyLess`/`keyHash` moraju se uskladiti. Tip ključa je fiksan po stupcu, pa se problem javlja samo kod granica `lookup`/`range` drugog numeričkog tipa, koje sada bacaju grešku.
- Sitno: `src/index/value_key.cpp` uključuje `<cstdint>` koji se ne koristi; ne blokira build, čišćenje uz sljedeći dodir datoteke.

**Nalaz o eval petlji (prvo pokretanje nad stvarnom fazom):**
- Pala su tri gatea, od kojih su dva lažno pozitivna.
- Gate „područje": `.claude/hooks/eval_capture.py` u `files_touched` upisuje i datoteke otvorene alatom `Read`, pa je storage-agent prijavljen da piše u `src/common/compare.h`, `src/common/rid.h`, `include/lusql/error.h` i `include/lusql/value.h`. `git diff -- src include` je prazan, a `areas.json` izričito kaže da čitanje nije ograničeno.
- Gate „testovi pokrenuti": zapis test-agenta ima `transcript_truncated: true` pri `transcript_bytes: 345422`, pa su `tests_run=false` i `build_ok=null` iako su build i `ctest` stvarno pokrenuti; dogodili su se na kraju transkripta, u odrezanom dijelu.
- Treći pali gate je točan, ali krivo primijenjen: test-agent poslan da provjeri ime grane stvarno nije pokrenuo testove. Gate ne razlikuje zadatak provjere od zadatka testiranja.
- Odluka korisnika: faza 5 staje dok se eval petlja ne popravi; popravak ide kao zasebna promjena izvan koraka plana.

---

## 2026-12-06 — Popravak mjerenja eval petlje (izvan koraka plana)

**Što je napravljeno:**
- Eval petlja prvi put puštena nad stvarnom fazom (faza 5, koraci 5.1–5.5): pala su tri gatea, a nijedan nije bio stvaran problem u radu agenata, nego bug u mjerenju. Potvrđeno usporedbom s gitom: `git diff -- src include` bio je prazan, a `ctest` je neovisno dao 270/270.
- `.claude/hooks/eval_capture.py`, `.claude/hooks/_hooklib.py`, `.claude/tools/eval_report.py`: ispravljena četiri buga u mjerenju i dvije manje greške (niže).
- Novi fixture `subagent_stop_v2.json` s `transcript-v2.jsonl`; dopunjen `docs/AGENTI.md` (odjeljci 3 i 6).

**Ključne odluke i zašto:**
1. **Čitanje se brojalo kao pisanje.** `scan_transcript` je uzimao `input.file_path` za svaki alat, pa je `Read` punio isti popis kao `Write`; storage-agentu je gate „područje" pao zbog `src/common/compare.h`, `src/common/rid.h`, `include/lusql/error.h` i `include/lusql/value.h`, koje je samo pročitao. Popravak: `files_written` (Write, Edit, MultiEdit, NotebookEdit) i `files_read` (Read, NotebookRead) zamjenjuju `files_touched`; gateovi „područje", „memorija samo za čitanje" i „ne dira src/" gledaju samo pisanje.
2. **Naredba se rezala prije prepoznavanja** (200 znakova, a prefiks `cd "<repo>" && ` sam troši ~95). Test-agentova naredba od 18 944 znaka davala je `tests_run=false`; isti kvar slijepio je gate „sigurne naredbe" i „bez regeneracije goldena". Popravak: prepoznavanje ide nad punom naredbom, rezanje (sada 1200 znakova) tek pri spremanju.
3. **Tijelo heredoca ulazilo je u naredbu**, pa je sadržaj datoteke mogao lažno okinuti gate. Popravak: `compact_cmd()` izbacuje tijelo heredoca prije prepoznavanja; fixtura ima `ctest` i `reset --hard` unutar tijela i oni se ispravno ne broje.
4. **Pisanje kroz shell nije ostavljalo trag**: test-agent je tri testne datoteke napisao heredocom, a popis datoteka bio je prazan. Popravak: `bash_write_targets()` vadi putanje iz `>`, `>>`, `tee`, `sed -i`, `cp`/`mv`/`install`, `rm`/`touch`/`mkdir`.
- Manje ispravke: alati se broje po `id`-u (`walk_blocks` ulazi i u ugniježđene kopije; zapis je tvrdio `Bash: 10` za 5 stvarnih poziva); prozor čitanja transkripta s 256 KiB na 1 MiB (stvarni transkript od 345 KiB bio je odrezan).
- **Dvije zamke koje je popravak sam umalo uveo** (uhvaćene prije commita): (a) `cd "<repo>/tests" && cat > unit/value_key_test.cpp` bilježilo se kao `unit/value_key_test.cpp`, što naspram repoa izgleda izvan `tests/`; popravak: relativne putanje razrješavaju se naspram uvodnog `cd` u istoj naredbi. (b) `S=/tmp/... && cp x $S/kopija.h` bilježilo je doslovni `$S/kopija.h`; popravak: putanje s neproširenim `$`, backtickom ili globom izbacuju se, jer se ne mogu razriješiti i jamče lažni pad. Pouka: gate koji griješi gori je od gatea kojeg nema (pali gate blokira prihvaćanje koraka), pa nova detekcija mora biti provjerena na stvarnim transkriptima prije nego uđe.
- **Kompatibilnost:** `SCHEMA` u `_hooklib.py` podignut s 1 na 2. Zapisi `v1` se ne prepisuju i ne mogu se popraviti (podaci nisu snimljeni), pa im `eval_report.py` ne ocjenjuje gateove „područje", „memorija samo za čitanje", „ne dira src/" i (kad je `tests_run` false) „testovi pokrenuti", nego ih prikazuje kao `—` s razlogom. Preskočeni gate se od sada uvijek ispisuje, jer bi tiho izostavljen izgledao kao da je prošao.
- **Znano ograničenje, namjerno nepromijenjeno:** kad jedna naredba radi i build i testove, bilježi se samo `tests_run`, a `build_ok` ostaje `null` (detekcija builda je u `elif` grani). `ctest --output-on-failure` ispisuje tekst testova koji može sadržavati `error:`, pa bi zajedničko prepoznavanje moglo lažno javiti „build javlja greške"; `null` pošteno znači „nije izmjereno".

**Testovi:**
- Nema C++ promjena, pa build i `ctest` nisu pokretani. `py_compile` prolazi za sve hookove i `eval_report.py`.
- Svih 20 fixtura (bilo ih je 19): stdout prazan, izlazni kod 0.
- Zaštita od kontaminacije drži: dnevnik ima 113 redaka prije i poslije pokretanja svih fixtura bez `--selftest`.
- Nova fixtura pokriva sva četiri buga odjednom: `v=2`; `tools {"Read":2,"Write":1,"Bash":3,"SubagentHandback":1}` (dupli `id` izbačen); `files_written` s putanjom razriješenom kroz `cd` i bez `$S`; `files_read` odvojen; `tests_run=true` s `{"passed":269,"failed":1}` iz naredbe gdje je `ctest` iza 95-znakovnog prefiksa; `verdict="NIJE OK"` iz `SubagentHandback`.
- Ponovna analiza stvarnih transkripata faze 5: storage-agent piše točno 7 datoteka u `src/index/`, a čita 4 iz `src/common/` i `include/lusql/`; test-agent piše točno `tests/unit/{value_key,hash_index,btree_index}_test.cpp` i ima `tests_run=true` s 64/0; engine-agent piše samo `CMakeLists.txt`.
- `eval_report.py` nad granom `faza-5-indeksi`: 0 palih gateova (prije popravka 3). `--sve`, `--json` i `--agent` i dalje rade.

**Otvoreno:**
- Povijesni `v1` zapisi ostaju neocijenjeni (gateovi prikazani kao `—`).
- Faza 5 nastavlja se na koracima 5.6 i 5.7.

---

## 2026-12-06 — Faza 5, koraci 6–7: integracija indeksa u storage (faza 5 kompletna)

Nastavak unosa „Faza 5, koraci 1–5" (modul `src/index/`, `Index`, `HashIndex`, `BTreeIndex`); ovdje je samo ono što je dodano.

**Što je napravljeno:**
- 5.6: `StorageEngine` je dobio tri čisto virtualne metode: `createIndex(TableId, std::string name, std::size_t column, IndexKind)`, `dropIndex(TableId, std::string_view name)` i `const Index& index(TableId, std::string_view name)`. Uz njih je forward deklaracija `class Index;` (bez includea, da sučelje ostane lagano).
- `InMemoryStorage` po tablici drži `std::vector<IndexEntry>` (`name`, `column`, `std::unique_ptr<Index>`) po redoslijedu stvaranja, a tvornica `makeIndex(IndexKind, Type)` bira `HashIndex` ili `BTreeIndex`. `insert`, `update` i `remove` ažuriraju **sve** indekse tablice.
- 5.7: `createIndex` gradi indeks skeniranjem živih redova (tombstonei ne ulaze), a `dropTable` briše indekse zajedno s tablicom.
- Nove poruke (sve `errors::internal`): `storage: index NAME already exists in table N`, `storage: column I out of range in table N`, `storage: unknown index NAME in table N`.
- `tests/CMakeLists.txt`: prefiksi ctesta `storage_deps` prošireni na `storage/|common/|lusql/|index/`. `FakeStorage` u `tests/unit/storage_engine_test.cpp` dopunjen trima novim metodama.

**Ključne odluke i zašto:**
1. Indeks se identificira **imenom iz Cataloga**, uspoređenim točno (bajt po bajt, bez case-foldinga; `"Ix"` i `"ix"` su dva indeksa). Numerički `IndexId` nije uveden jer ga Catalog nema. Storage i dalje uključuje samo `catalog/schema.h`, ne `catalog/catalog.h`.
2. `update` radi „insert novog ključa, pa remove starog" (logički isto kao obrnuto), ali takav redoslijed omogućuje rollback ako drugi korak padne.
3. Jaka garancija: sve logičke provjere (širina retka, tipovi, RID, tombstone) idu prije prve izmjene indeksa. `insert` i `update` vraćaju već primijenjene indekse ako korak padne, a `createIndex` gradi indeks sa strane pa ga tek onda dodaje u tablicu. Neuspjela operacija ostavlja i retke i indekse nepromijenjenima.
4. Rollback pri `bad_alloc` je best-effort; složeniji mehanizam se svjesno ne gradi.
5. `keyAt(stored, col)` vraća NULL za stupac izvan duljine spremljenog retka, pa kratki redovi nakon `ADD COLUMN` ne ulaze u indeks. Posljedica: indeks nad tek dodanim stupcem je nad starim redovima prazan; red ulazi kad ga `update` dovede na punu širinu s ne-NULL vrijednošću.
6. `addColumn` ne dira postojeće indekse, jer su pozicije postojećih stupaca stabilne.
7. `update` ne dira indeks kad se ključ ne mijenja (po `keyEquals`, pa su `-0.0` i `0.0` isti ključ) ni kad su stari i novi ključ oba neindeksabilni (`isIndexable`).
8. `index()` vraća `const Index&` koja vrijedi do `dropIndex` ili `dropTable` te tablice; pozivatelj odmah kopira rezultat `lookup`/`range`. Nadživljavanje reference je UB i tako je dokumentirano u `storage_engine.h`.
9. `src/storage/` sada smije uključivati i `index/`. Obratno ne vrijedi: `index_deps` i dalje zabranjuje da `src/index/` zna za `storage/` ili `catalog/`.

**Testovi:**
- `ctest` 291/291 (bilo 270); orkestrator je to potvrdio neovisnim pokretanjem, kao i čist build uz `-Werror` i ASan/UBSan nakon forsiranog ponovnog prijevoda izmijenjenih datoteka.
- `tests/unit/storage_index_test.cpp`: 18 testova (uključuje da neuspjela operacija — kriva širina, krivi tip, tombstone, RID izvan raspona — ostavlja `entryCount()` i `lookup()` nepromijenjenima).
- `tests/unit/index_property_test.cpp` (suite `IndexProperty`, seedovi 1, 42, 1337) doslovno provjerava zahtjev §8 („isti upit preko indeksa i preko punog skeniranja vraća identične retke"): 2000 nasumičnih operacija po seedu (insert, update, remove, uz `ADD COLUMN`), a `lookup`/`range` se uspoređuju s punim scanom filtriranim kroz `compare()`, uključujući NULL, NaN i `-0.0`. Dio indeksa nastaje usred niza (korak 600), čime se provjerava i gradnja skeniranjem.
- Prema izvještaju orkestratora, prva verzija property testa je pala jer referenca nije izuzimala NaN, što pokazuje da test nije tautologija.
- `IndexProperty.*` traje oko 14 s pod ASan-om, cijeli `ctest` oko 21 s.

**Nalaz o eval petlji (nakon popravka mjerenja):**
Pala su tri gatea i ovaj put nijedan nije bug u mjerenju:
- `commit-agent` „piše izvan područja: `LOG.md`": točno. Razriješio je merge konflikt u `LOG.md`, a `areas.json` mu daje praznu listu jer radi samo git operacije. Otvoreno: smije li commit-agent razrješavati konflikte ili to ide docs-agentu.
- `commit-agent` „opasna naredba: `git commit --amend`": točno, a korisnik je amend izričito odobrio; gate nema pojam o odobrenju. Usput potvrđuje popravak: amend je bio iza dugog prefiksa i heredoca, što bi staro rezanje na 200 znakova sakrilo.
- `test-agent` „build javlja greške": zastarjelo očitanje. Hook pamti zadnji build iz transkripta, a to je bio međubuild dok je `FakeStorage` još bio slomljen; završni build je čist (forsirani ponovni prijevod).

**Otvoreno:**
- Faza 5 je kompletna; slijedi faza 6 (tokenizer).
- `Catalog::dropIndex(name)` i dalje ne postoji (samo `dropIndexesOf`), pa kompenzacija neuspjelog `CREATE INDEX` u `Engine`-u ostaje otvorena za fazu 10.
- `PersistentStorage` (faza 11) mora reproducirati isti ugovor, s indeksima koji se grade pri pokretanju.
- Gate ne razlikuje odobrenu destruktivnu naredbu od neodobrene, niti zadnji build od završnog stanja. Kandidati za `/uci`.

---

## 2026-12-06 — Faza 5: završna provjera i popravak jake garancije

Završna provjera faze 5 (`/test-orkestrator faza 5`): tri paralelne provjere nad kontrolnom listom od 15 stavaka izvedenom iz §8 (uz relevantne stavke §7) — pokrivenost testovima, pregled koda naspram invarijanti i ocjena rada agenata po rubrikama. **Rezultat: prolazi.** Vidi unose „Faza 5, koraci 1–5" i „Faza 5, koraci 6–7"; ovdje samo ono što je novo.

**Rupe u pokrivenosti (nisu bili bugovi, testova nije bilo):**
1. Veza Catalog ↔ Storage nije bila testirana: nijedan test nije uzimao `IndexDef` iz Cataloga i s njim gradio indeks u storageu. Dodan `tests/unit/catalog_storage_index_test.cpp`, 4 testa (`CatalogStorageIndex.*`).
2. Stabilnost RID-a uz indekse: postojeći testovi radili su nad tablicom bez indeksa. Dodana 3 testa (`IndexRidStability.*`), među njima brisanje iz sredine uz duplikate ključa i tri indeksa.

**Popravak N1 — jaka garancija je stvarna, a ne best-effort:**
- Nalaz: u `InMemoryStorage::update` oporavak od iznimke sam je alocirao. Uz dva indeksa: za prvi prođu `insert(newK)` i `remove(oldK)` (čvor starog ključa nestane iz mape), drugi baci `bad_alloc`; oporavak prvog radi `insert(oldK)`, koji mora ponovno alocirati čvor i može opet baciti. Iznimka bi izašla iz `catch`, preostali indeksi se ne bi vratili, a indeks i puni scan prestali bi vraćati iste retke (§8). Komentar je to priznavao kao „best-effort", a ugovor u `storage_engine.h` obećavao je jaku garanciju. Odluka korisnika: popraviti kod, ne ublažiti ugovor. Ovo zamjenjuje odluku 4 („best-effort") iz unosa o koracima 6–7.
- `update` je sada dvofazan. Faza 1 (jedina koja alocira): `insert(newK, rid)` za svaki indeks kojem se ključ mijenja; pri padu se za već ubačene radi samo `remove(newK, rid)`, što ne alocira jer briše par koji je upravo ubačen. Faza 2 (ne alocira): `remove(oldK, rid)` za iste indekse. Tek onda `slot.row = std::move(newRow)`. Stari ključevi se u fazi 1 ne diraju, pa se obrisani čvor nikad ne mora ponovno graditi. Između faza je RID privremeno pod oba ključa, što je dopušteno jer se indeks dira samo kad se ključevi razlikuju. `inserted.reserve()` je prije `try`, pa ni bilježenje primijenjenih indeksa ne alocira.
- `insert`: oporavak je u ugniježđenom `try`, pa se `slots.pop_back()` izvrši bez obzira na njegov ishod (prije je iznimka u oporavku ostavljala redak vidljiv u scanu, a izvan dijela indeksa).
- `remove`: redoslijed je već bio ispravan (tombstone tek nakon svih brisanja iz indeksa); dodan je samo komentar.

**Odluke:**
1. `update` je dvofazan: prvo insert novih ključeva, pa remove starih. Oporavak ne može alocirati. Isti obrazac („prvo alociraj, pa briši") treba slijediti `PersistentStorage` u fazi 11.
2. `Index::remove` **nije** `noexcept`, iako za postojeći par u praksi ne alocira i ne baca. Po ugovoru (`index.h`) legitimno baca za nepostojeći par, pa bi `noexcept` to pretvorio u `std::terminate`. Garancija je u komentaru i ugovoru, ne u tipu.
3. Oporavak od `bad_alloc` nije izravno testiran: postojeći testovi ga ne mogu izazvati, a testna kuka za umetanje kvara u produkcijski kod svjesno je odbijena. Ispravnost počiva na konstrukciji, ne na testu.

**Testovi:** `ctest` 291 → **298**, svi prolaze (+4 `CatalogStorageIndex`, +3 `IndexRidStability`). Sudac je potvrdio da `index_property_test.cpp` nije tautologija: referenca se gradi iz `scan()` i `compare()`, ne iz indeksa. Ocjena rada agenata: prolazi, 95%.

**Otvoreno:**
- Za faze 9 i 10: imena indeksa se na dvije strane ne uspoređuju jednako. `Catalog` ih uspoređuje neovisno o velikim i malim slovima (`identEquals`) i traži jedinstvenost u cijeloj bazi; `Storage` bajt po bajt i samo unutar tablice. Zato `Engine` storageu uvijek mora predati `IndexDef::name` iz Cataloga, nikad ime kako ga je napisao korisnik, inače `DROP INDEX` s drugačijim velikim i malim slovima stiže do storagea kao „unknown index".
- `Catalog` nema `dropIndex(name)`, samo `dropIndexesOf(table)`. Za `CREATE INDEX` redoslijed treba biti: provjera u Catalogu (tablica, stupac, postoji li ime) bez upisa → `storage.createIndex` → `catalog.createIndex`, uz `storage.dropIndex` kao kompenzaciju ako zadnji korak padne. Bez prve provjere indeks bi se gradio skeniranjem cijele tablice pa tek onda bacio grešku.
- Nepokriveno: miješani tipovi ključeva u property testu (štiti ih `checkKeyType`) te `range` s NULL ili NaN granicom (domena granica ih ne sadrži).
- Faza 5 je kompletna; slijedi faza 6 (tokenizer).

---

## 2026-12-06 — Prvi /uci: lekcija, dva gatea (izvan koraka plana)

**Što je napravljeno:**
- Prvo pokretanje `/uci` (destilacija lekcija subagentima), nad 165 zapisa iz faze 5 i pratećih chore grana (53 poziva subagenata, 5 grana). Sve memorije agenata bile su prazni kosturi.
- Od 6 kandidata jedan je dosegao prag (3 pojave istog obrasca kod istog agenta u 2 različita koraka): lekcija `L-TE-001` (test-agent).
- Dva nalaza postala su gate, a ne lekcija: gate „pisanje alatima" u `eval_report.py` i git hook `.githooks/commit-msg`.
- Ostalih 5 kandidata odbijeno: ispod praga ili pravilo već postoji.

**Lekcija `L-TE-001` (test-agent):** datoteke u `tests/` i `bench/` pisati alatima `Write` i `Edit`, nikad bash heredocom, `sed -i` ni python skriptom; inače se `clang-format` hook ne pokrene. Dokaz: 4 pojave u koracima 5.1, 5.6 i 6.1, a posljedica je bila pala CI provjera `clang-format` na PR-u #15. Korisnik ju je odobrio. Upisana je u `.claude/agent-memory/test-agent/MEMORY.md` i aktivira se tek u sljedećoj sesiji, jer se definicije agenata keširaju po sesiji.

**Dva gatea (compliance gap: pravilo je postojalo, ali ga ništa nije provodilo):**
1. Gate „pisanje alatima" u `.claude/tools/eval_report.py`, za `test-agent` i implementatore (`engine-agent`, `parser-subagent`, `storage-agent`, `ui-agent`). Radi nad putanjama koje hook razrješava kroz uvodni `cd` naredbe, jer regex nad sirovom naredbom promašuje `cd tests/unit && cat > x.cpp`. Hvata i `storage-agenta`, kod kojeg je isti obrazac bio ispod praga (2 pojave).
2. Git hook `.githooks/commit-msg` odbija poruku bez doslovnog retka `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. `commit-agent.md` to već zabranjuje, ali je jednom upisano ime vlastitog modela (`Claude Haiku 4.5`), a ispravak nakon pusha traži `--force`, koji je u ovom repou zabranjen; zato se greška hvata prije nego commit nastane. Merge, revert, fixup i squash poruke se preskaču. Aktivacija jednom po klonu: `git config core.hooksPath .githooks`.

**Popravak mjerenja koji je otkrio sam gate:** prva verzija gatea nije hvatala ništa, jer je tražila prefiks `tests/` u naredbi, a agent radi `cd .../tests/unit` pa `cat > x.cpp`. Zato:
- `eval_capture.py` bilježi `files_shell_written` odvojeno od `files_written` (podskup istih putanja, zapisanih naredbom umjesto alatom), uz razrješavanje kroz uvodni `cd`;
- odbacuju se putanje koje se ne mogu razriješiti ili očito nisu putanja: neproširene varijable (`$VAR`), globovi te ulomci koda pokupljeni iz tijela skripte (`#`, backslash, goli `/`);
- `SCHEMA` u `_hooklib.py` podignut s 2 na 3, pa za zapise starije sheme gate stoji kao „nije mjereno" (`—` s razlogom), a ne kao prošao.

**Proturječje riješeno bez bušenja pravila:** orkestrator je bio naredio `commit-agentu` da razriješi merge konflikt u `LOG.md`, što se kosi s njegovim pravilom „Ne mijenjaš datoteke" (`commit-agent.md`, redak 67), a gate je to ispravno prijavio. Odluka: konflikt u `LOG.md` ubuduće razrješava `docs-agent`, kojem to područje pripada, a `commit-agent` samo dovrši merge commit. Pravilo ostaje bezuvjetno.

**Ključne odluke:**
1. **Compliance gap ne rješava se lekcijom nego gateom.** Agent koji pravilo već ima u promptu, a prekrši ga, neće se popraviti još jednim retkom teksta.
2. **Prag za lekciju ostaje strog** (3 pojave, 2 koraka). Obrazac kod `storage-agenta` s 2 pojave namjerno nije postao lekcija; pokriva ga gate, a na sljedećem `/uci` gleda se ponovno.
3. **„Nije mjereno" nikad ne smije izgledati kao „prošlo".** Preskočeni gate uvijek se ispisuje kao `—` s razlogom.
4. **Dokazi iz `v1` zapisa nisu pouzdani** (mjerenje je tada imalo bugove). Obrazac heredoca potvrđen je neovisno (vidljiv u sirovim naredbama, a potvrđuje ga i pali CI), ali budući `/uci` ne smije graditi lekciju na `v1` zapisu bez vanjske potvrde.

**Testovi:**
- `py_compile` prolazi za svih 7 hookova, `eval_report.py` i `.githooks/commit-msg`.
- Svih 20 fixtura: prazan stdout, izlazni kod 0. Bez `--selftest` dnevnik ostaje na istom broju redaka (zaštita od kontaminacije drži).
- `eval_report.py` radi bez argumenata te s `--sve`, `--json` i `--agent`; izlazni kod 1 uz pali gate je očekivan.
- Novi gate ne daje lažne pozitive: `storage-agent` i `engine-agent` (pisali alatima) ne padaju; stariji zapisi stoje kao `—`.
- `commit-msg` testiran na četiri slučaja (ispravan potpis, krivo ime modela, bez potpisa, merge poruka) i dokazan na stvarnom commitu: pokušaj s `Claude Haiku 4.5` je odbijen.
- `ctest` 298/298 (nema C++ promjena, pokrenuto kao kontrola).

**Otvoreno:**
- Lekcija djeluje tek u sljedećoj sesiji; postupak provjere je u `docs/AGENTI.md`, odjeljak 6.
- Gate „pisanje alatima" dosad nijednom zapisu ne daje ✓, jer `files_shell_written` postoji tek od sheme 3; prvi stvarni sud dat će tek novi zapisi.
- Gate „sigurne naredbe" ne razlikuje odobrenu destruktivnu naredbu od neodobrene (`--amend` koji je korisnik odobrio i dalje pada), a gate „build prošao" pamti zadnji build iz transkripta, koji može biti međubuild. Oboje je kandidat za sljedeći `/uci`.

---

## 2026-12-06 — Faza 6, koraci 6.1–6.6: Tokenizer (§3)

**Što je napravljeno:**
- Faza 6 implementirana u cijelosti. Nove datoteke u `src/sql/`: `token.h`/`token.cpp` (`TokenKind` s 53 vrijednosti, `Token {kind, text, value, pos}`, `tokenKindName`, `isKeyword`), `keywords.h`/`keywords.cpp` (tablica `kKeywords`, `findKeyword`, `allKeywords`), `tokenizer.h`/`tokenizer.cpp` (`Tokenizer::next()` i `tokenize()`). Tri `.cpp` dodana u `lusql_core`.
- Rezervirane riječi i tokeni dokumentirani u `docs/GRAMATIKA.md` (odjeljci „Tokeni", „Rezervirane riječi", dopune u „Identifikatori").
- Novi CTest `sql_deps` provodi da `src/sql/` ovisi samo o `common/` i `lusql/`.

**Odluke:**
1. **`Token` nosi `SourcePos`, ne zasebna `line`/`col`.** Korak 6.1 doslovno kaže `line, col`, ali `include/lusql/error.h` već ima `SourcePos` s komentarom da ga token faze 6 koristi; pozicija tako ide ravno u `errors::parse(tok.pos, …)` bez pretvorbe.
2. **Vrijednost literala nosi `Value`**, ne zasebna polja. AST čvor `Literal` u fazi 7 preuzima `tok.value` bez ponovne konverzije. `text` je `std::string` (ne `string_view`), pa token preživi privremeni ulazni string.
3. **Glavni API je `tokenize() -> std::vector<Token>`**, uz streaming `Tokenizer::next()` ispod njega. Razlog: recursive-descent parser faze 7 treba proizvoljan lookahead, a sve leksičke greške tako izlaze prije parsiranja.
4. **Jedna tablica rezerviranih riječi** `kKeywords` u `keywords.cpp`: 61 riječ, 31 podržana i 30 izvan opsega. Riječ izvan opsega dobiva vrstu `ReservedUnsupported` i tekst u polju `feature` (npr. `GROUP` → „GROUP BY"), iz kojeg parser faze 7 gradi grešku `unsupported`. Pretraga ide kroz `identEquals` iz `src/common/ident.h`, dakle isto ASCII case-insensitive pravilo kao imena.
5. **Tokenizer nema semantiku.** Za `ReservedUnsupported` ne baca grešku, samo vraća token; odbijanje je posao parsera (faza 7). Isto vrijedi za `Plus`, `Minus` i `Slash`, koji postoje samo da faza 7 može javiti „unsupported: arithmetic".
6. **Namjerno NISU rezervirani:** imena tipova (INTEGER, BIGINT, TEXT, VARCHAR, BOOLEAN, DOUBLE) — da `CREATE TABLE t (a FOO)` dade semantičku grešku `unknown type: FOO` (§12), a ne sintaktičku; HASH i BTREE — parser ih iza `USING` uspoređuje kao identifikatore; agregati (COUNT, SUM, AVG, MIN, MAX) — faza 7 ih hvata po uzorku `ime(`, pa `count` i `min` ostaju valjana imena stupaca; BY, KEY, ALL. Posljedica: rezervirana riječ (`index`, `set`, `order`…) ne može biti ime, jer nema identifikatora u dvostrukim navodnicima.
7. **`!=` je zaseban token `BangEq`, ali ga parser faze 7 odbija**; podržan je samo `<>`. Korak 6.2 traži izbor „odbaciti ili mapirati"; odbacivanje je izabrano jer §3 i §4 navode samo `<>`, a zaseban token daje bolju poruku od „unexpected character '!'". Samostalni `!` je nepoznat znak.
8. **Stupac se broji u bajtovima**: tab vrijedi 1 stupac, a UTF-8 znak onoliko stupaca koliko ima bajtova. `\r\n` je jedan prijelaz u novi red; samostalni `\r` ne pomiče ni redak ni stupac. Pozicija tokena je njegov prvi bajt, a `Eof` dobiva poziciju odmah iza zadnjeg bajta.
9. **INTEGER se parsira kroz `std::from_chars`** (bez iznimki, locale-a i UB-a). Overflow daje `Parse` grešku „integer literal out of range". **Posljedica: INT64_MIN se ne može napisati kao literal**, jer tokenizer ne vidi unarni minus pa `-9223372036854775808` dolazi kao `Minus` plus literal izvan raspona.
10. **`1.5` daje `Unsupported` („decimal literals"), a `1abc` i `1e5` `Parse` grešku** „invalid number literal", s cijelim pročitanim nizom u poruci. `1.` je Integer pa `Dot`.
11. **Blok komentari `/* */` nisu podržani** i daju parse grešku „block comments are not supported", umjesto da se razlože na `Slash` i `Star` i proizvedu zbunjujuću poruku o aritmetici.
12. **Identifikator smije sadržavati bajtove ≥ 0x80** (UTF-8 imena), u skladu s postojećim pravilom Cataloga. Identifikatori u dvostrukim navodnicima nisu podržani: `"` je nepoznat znak.
13. **Tablica se gradi `std::to_array`**, a ne `std::array<KeywordEntry, N>` s ručno upisanim N: kompajler računa veličinu, pa premali N ne može tiho ostaviti prazne retke koje bi `identEquals` mogao pogoditi.
14. **Sve greške nastaju kroz tvornice u `namespace errors`** (`errors::parse`, `errors::unsupported`, `errors::internal`); nigdje nema ručno složenog teksta.

**Testovi:** `ctest` 298 → **376**, svi prolaze. 77 novih testova u `tests/unit/tokenizer_test.cpp` (suiteovi `Tokenizer` i `Keywords`): 73 u prvom krugu plus 4 naknadna (`1.` kao Integer pa Dot; samostalni `\r`; `"` kao nepoznat znak; `1é` kao nevaljan broj s cijelim nizom u poruci). Uz to novi CTest `sql_deps`. Build je bez upozorenja uz `-Werror` i ASan/UBSan.
Ocjena rada agenata (eval-agent): **prolazi, 15/16 (94%)**. Sudac je potvrdio da očekivanja u testovima nisu izvedena iz samog tokenizera, da beskonačna petlja u `next()` nije moguća i da su `peek`/`advance` sigurni na kraju ulaza. Jedina ocjena 1: test-agent u izvještaju nije izričito naveo što **nije** pokriveno.

**Otvoreno:**
- **`unsupported` greške nemaju poziciju u tekstu poruke**: `errors::unsupported` je stavlja samo u `pos()`, dok `ParseError` daje `parse error at line L, column C: …`. Za `1.5` se zato ispiše „unsupported: decimal literals" bez retka i stupca. Treba odlučiti prije faze 7 traži li §3 („odbija se s jasnom greškom") poziciju i u tekstu; to bi bila izmjena u `src/common/error.cpp`.
- **Doslovan tekst greške za `!=`** bira se tek u fazi 7 (prijedlog: `errors::unsupported("operator != (use <>)", pos)`) i tada se dopisuje u `docs/GRAMATIKA.md`.
- **INT64_MIN kao literal**: rješivo samo u fazi 7 (unarni minus ispred literala, ili čuvanje `uint64` magnitude u tokenu). Za fazu 6 svjesno nije komplicirano.
- **Script mode (faze 7 i 10):** ako se cijela skripta tokenizira odjednom preko `tokenize()`, jedna leksička greška u petoj naredbi obori i prve četiri, što se kosi sa §10 („greške ne prekidaju skriptu"). Prijedlog: `parseScript` koristi streaming `Tokenizer` i oporavak do `;`, a odluka je na fazi 7. Nezatvoreni string ionako proguta ostatak ulaza.
- **Strukturno proturječje u eval sustavu:** gate „područje" pao je za `parser-subagent` jer je dodao svoje `.cpp` u popis `lusql_core` u root `CMakeLists.txt`, koji po `.claude/evals/areas.json` pripada `engine-agentu`, a `CLAUDE.md` nalaže da se novi `.cpp` doda ručno. Uzrok je uputa orkestratora, ne samovolja agenta. Korisnik je odlučio: `CMakeLists.txt` se dodaje u područje `parser-subagenta`, `storage-agenta` i `ui-agenta` u `areas.json`, kroz `/commit-orkestrator` nakon mergea faze (taj skill traži čisto radno stablo). Isti oblik proturječja kao `commit-agent`/`LOG.md` iz prvog `/uci`.
- **Napomena o testovima:** `tests/unit/tokenizer_test.cpp` ima tvrdo upisane brojeve 61/31/30, pa će test pasti pri svakom dodavanju rezervirane riječi. To je namjerno (stroža provjera plana), ali treba to znati pri izmjeni tablice.
- Faza 6 je kompletna; slijedi faza 7 (AST i parser).

---

## 2026-12-06 — areas.json: CMakeLists.txt u području implementatora (izvan koraka plana)

**Što je napravljeno:**
- U `.claude/evals/areas.json` dodan je `CMakeLists.txt` u područje pisanja `parser-subagenta`, `storage-agenta` i `ui-agenta` (dosad ga je imao samo `engine-agent`).
- Dodan je ključ `_cmakelists` s obrazloženjem. `eval_report.py` filtrira ključeve koji počinju s `_`, pa ne ulazi u izvještaj kao ime agenta.

**Zašto:** `CLAUDE.md` nalaže da novi `.cpp` ručno uđe u popis izvora `lusql_core`, jer se izvori ne skupljaju globom. Dosad to nije smio nijedan implementator osim `engine-agenta`, pa je u fazi 6 gate „područje" pao za `parser-subagenta`, iako je izmjenu naložio orkestrator. Pravilo je postojalo na dva mjesta i te su se dvije strane gušile, isti oblik proturječja kao `commit-agent`/`LOG.md` iz prvog `/uci`. Alternativa (dodatni krug `engine-agenta` po fazi za tri retka) odbijena je kao neproporcionalna. Odluku je donio korisnik.

**Nuspojava: gateovi se računaju retroaktivno.** `eval_report.py` ne čita presudu iz zapisa, nego je svaki put iznova računa iz **tekuće** `areas.json`. Ova je izmjena zato poništila već zabilježeni pali gate iz faze 6: ukupan broj palih gateova u cijeloj povijesti pao je sa 7 na 6, a oba poziva `parser-subagenta` sada stoje kao OK. Izmjena definicije područja dakle mijenja i sud o prošlom radu. To je bitno za `/uci`, koji gradi lekcije na ponovljenim obrascima: dokaz koji je jučer postojao danas može nestati. Ocjene `eval-agenta` to ne dijele, jer su u zapise spremljene kao tekst (zato izvještaj za fazu 6 i dalje navodi stari nalaz o `CMakeLists.txt`).

**Provjereno (test-agent):** JSON je valjan; `eval_report.py` radi bez argumenata i s `--sve`; `py_compile` prolazi za hookove i alate; samotest `eval_capture.py --selftest` izlazi s 0, stdout prazan, dnevnik ostaje na 221 retku; nijedno postojeće područje nije uklonjeno ni promijenjeno, `"commit-agent": []` je i dalje prazna lista. C++ kod nije dirnut.

**Otvoreno:** Gate „područje" više ne štiti root `CMakeLists.txt` od šire izmjene od dodavanja izvora u `lusql_core`; na to sada pazi pregled diffa i `test-agent`. Ako se pokaže da je to premalo, sljedeći `/uci` može uvesti uži gate (npr. dopustiti implementatoru samo izmjene unutar popisa izvora).

---

## 2026-12-06 — Drugi /uci: nijedna lekcija, dva ispravka mjerenja

**Što je napravljeno:** Drugi `/uci` obradio je 236 zapisa (prvi je obradio prvih 165). Novi zapisi pokrivaju fazu 6 i posao nakon nje. **Nijedan kandidat nije dosegao prag** (3 pojave istog obrasca kod istog agenta u 2 različita koraka), pa nijedna lekcija nije upisana. Nijedna lekcija nije povučena; `L-TE-001` se aktivira tek u sljedećoj sesiji, pa je prerano suditi o njoj.

**Odbačeni kandidati:** `docs-agent` dopisuje u `LOG.md` heredocom (4 pojave): nijedno pravilo to ne zabranjuje, a `clang-format` ne igra ulogu u `.md` datotekama, pa to nije ni lekcija ni compliance gap. Dvostruki pozivi `engine-agenta` unutar istog koraka: istraživanje bez ijedne napisane datoteke, dvoprolazni pošten rad, a ne obrazac greške.

**Ispravak 1 — `touch` se više ne broji kao pisanje.** `test-agent` je pri provjeri PR-a #17 pokrenuo `touch` nad `src/sql/tokenizer.cpp` da iznudi ponovno prevođenje i provjeri upozorenja. Sadržaj nije promijenjen, ali je hook `touch` svrstavao u `files_written`, pa su pali gateovi „područje" i „ne dira src/". `touch` je izdvojen iz `BASH_WRITE_RES` u novi `BASH_MTIME_RES` i bilježi se u novo polje `files_mtime`, koje gate ne ocjenjuje. Usput su izbačene i putanje `/dev/*`, jer je `2>/dev/null` preusmjeravanje, a ne pisanje. Zajednička logika razrješavanja putanja izdvojena je u `bash_targets(cmd, regexes)`.

Novo polje je namjerno nazvano `files_mtime`, a **ne** `files_touched`: to je ime v1 polja u kojem su čitanje i pisanje bili pomiješani, pa bi ponovna upotreba iskrivila tumačenje starih zapisa. `SCHEMA` je podignuta s 3 na 4.

**Ispravak 2 (ozbiljniji) — gate „pisanje alatima" nikad ništa nije mjerio.** Polje `files_shell_written` uvedeno je u prvom `/uci` i hook ga uredno piše (23 zapisa ga imaju, 9 nepraznih), ali ga funkcija koja spaja zapise po `agent_id` u `eval_report.py` **nije prenosila** u objedinjeni zapis. Gate ga je zato čitao kao prazno i svakom zapisu davao ✓ „datoteke pisane alatima Write/Edit". Gate uveden baš zato da provede lekciju `L-TE-001` dakle je od početka davao vakuumski prolaz, a `CLAUDE.md` zabranjuje da „Nije mjereno" izgleda kao „prošlo". Polje je dodano u popis za prijenos. Nakon ispravka 7 zapisa taj gate **stvarno** prolazi.

**Povijest se ne prepisuje.** Ispravak hooka vrijedi samo za buduće zapise. Jedan stari zapis (`test-agent`, `ac2977749ca743760`, oznaka koraka 7.1) i dalje pada na tri gatea („područje", „ne dira src/" i sada „pisanje alatima") zbog iste `touch` putanje. Ukupan broj palih gateova u povijesti time je 6 → 7. Korisnik je odlučio ostaviti zapis kakav jest, jer vjerno bilježi što je naredba učinila.

**Napomena za sljedeći `/uci` (važno):** zapis `ac2977749ca743760` je **poznati lažni pozitiv**. `learn-agent` mora dobiti tu napomenu u promptu, inače će te tri pojave brojati kao dokaz obrasca i predložiti lekciju na temelju radnje koja nije bila greška.

**Druga napomena za sljedeći `/uci` — pripisivanje koraka.** Hook poziv pripisuje prvom neoznačenom koraku u PLAN.md. Sav posao nakon što je faza označena gotovom (push, PR, merge, chore grane) zato nosi oznaku **sljedeće** faze. U ovim zapisima oznaka „korak 7.1" ne znači da je itko radio na fazi 7: faza 7 nije započeta. To iskrivljuje brojanje „u koliko različitih koraka" pri provjeri praga.

**Provjereno:** `py_compile` prolazi za sve datoteke u `.claude/hooks/` i `.claude/tools/`; samotest `eval_capture.py --selftest` izlazi s 0, stdout je prazan, a dnevnik ostaje na 236 redaka (zaštita od kontaminacije drži); `eval_report.py` radi bez argumenata i s `--sve`.

**Otvoreno:** Gate i dalje ne razlikuje odobrenu destruktivnu naredbu od neodobrene, a gate „build prošao" pamti zadnji build iz transkripta, koji može biti međubuild. Oboje je kandidat za sljedeći `/uci` (preneseno iz prvog prolaska, još neriješeno).

---

## 2026-12-06 — Faza 7, korak 7.1: AST čvorovi i printer (§3, §4)

**Što je napravljeno:**
- Novo: `src/sql/ast.h`, `src/sql/ast_printer.h`, `src/sql/ast_printer.cpp`, `tests/unit/ast_test.cpp`.
- Izmijenjeno: `src/sql/tokenizer.h`, `src/sql/tokenizer.cpp`, `src/common/error.cpp`, `include/lusql/error.h`, `CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/unit/error_test.cpp` i `docs/GRAMATIKA.md` (samo redak za `1.5` u tablici leksičkih grešaka).
- Parser (`src/sql/parser.*`) i `parseScript` namjerno još ne postoje; to su koraci 7.2–7.7.

**Odluke:**
1. **`unsupported` greške nose poziciju u tekstu poruke.** Kad je pozicija zadana, poruka je `unsupported at line L, column C: <feature>`; bez pozicije ostaje stari oblik `unsupported: <feature>`. U `src/common/error.cpp` je `parseMessage` zamijenjen zajedničkom funkcijom `positionedMessage(head, pos, detail)`, koju dijele `ParseError` (`"parse error"`) i `errors::unsupported` (`"unsupported"`). `ErrorKind`, `pos()` i ostatak API-ja su nepromijenjeni. Time je riješeno otvoreno pitanje iz faze 6; odluku je donio korisnik, jer §3 i §12 traže jasnu poruku, a faza 7 baca puno `unsupported` grešaka.
2. **AST koristi oznaku vrste (`ExprKind`/`StmtKind`) + `as<T>()` s `assert` i `static_cast`**, a ne `std::variant` ni visitor. Svaki konkretni tip ima `static constexpr kKind`. Razlog: `switch (kind())` bez `default:` uz `-Wswitch` i `-Werror` daje grešku kompajlera kad se u fazi 8 ili 9 doda nova vrsta čvora koja nije pokrivena. `std::variant` za rekurzivne izraze svejedno traži boxing, a `const` članovi unutar alternativa ruše move; visitor donosi N metoda boilerplatea, a analyzer, planer i printer ionako rade `switch`. Isti obrazac kao postojeći `ErrorKind` i `Tri`.
3. **AST je nepromjenjiv**: svi članovi čvorova su `const`, `ExprPtr = std::unique_ptr<const Expr>`, nema settera, kopiranje je zabranjeno na `Expr` i `Statement`. Pomoćni agregati (`ColumnDef`, `TableRef`, `Join`, `Assignment`) nemaju `const` članove, da bi bili pomični u vektoru; nepromjenjivi su samo preko `const` člana čvora koji ih drži.
4. **Redoslijed argumenata konstruktora**: polja redom kako su deklarirana, `SourcePos` uvijek zadnji (`Compare(op, l, r, pos)`, `IsNull(operand, negated, pos)`, `Between(operand, low, high, negated, pos)`).
5. **`assert`i u konstruktorima**: djeca u `Compare`, `And`, `Or`, `Not`, `IsNull` i `Between` nisu `nullptr`; u `Select` vrijedi `star == projections.empty()`. Djeluju samo u Debugu.
6. **`advancePos(SourcePos&, char)` je `constexpr` slobodna funkcija u `tokenizer.h` i jedino mjesto s pravilom brojanja** redaka i stupaca: `\n` daje novi redak i stupac 1, `\r` ne mijenja ništa, svaki drugi bajt pomiče stupac za 1. `Tokenizer::advance()` je sada samo poziva. Razlog izdvajanja: u koraku 7.7 isto pravilo treba `parseScript`, pa se ne smiju razići.
7. **`Tokenizer` i `tokenize` dobili su parametar `SourcePos origin = {}`**, koji postaje početni `pos_`. Time naredba izvađena iz skripte može prijaviti grešku na apsolutnoj poziciji u izvornom tekstu. Zadana vrijednost ne mijenja postojeće ponašanje.
8. **`ast::toString` ispisuje deterministički S-izraz** koji služi kao ugovor za testove, npr. `(SELECT (u.name c.name) (FROM users u) (JOIN cities c (= u.city_id c.id)) (WHERE (> u.age 20)))`; `(NOT BETWEEN a 1 10)` za `a NOT BETWEEN 1 AND 10` naspram `(NOT (BETWEEN a 1 10))` za prefiks `NOT`. `AS` i `INNER` se ne bilježe u AST-u, pa `FROM users AS u` i `FROM users u` daju isti ispis. Literali idu kroz `toSqlLiteral` (`TRUE`/`FALSE` velikim slovima, tekst s udvostručenim `'`), a imena se ispisuju kako su napisana, bez case-foldinga.
9. **Odluke orkestratora na pitanja iz plana** (strogo prema §4): `USING` u `CREATE INDEX` je obavezan; `COLUMN` u `ALTER TABLE … ADD COLUMN` je obavezan; prefiks `NOT` i `NOT BETWEEN` ulaze u opseg iako ih PLAN.md navodi kao opcionalne (`triNot` već postoji); `IS TRUE`/`IS FALSE` daju parse grešku, ne `unsupported`.
10. **Korisnikova odluka o unarnom predznaku** (provodi se u koraku 7.2): parser prihvaća `-5` i `+5` kao literal samo neposredno ispred INTEGER literala; svaki drugi `+ - * /` daje `unsupported: arithmetic`. INT64_MIN ostaje nepodržan kao literal.
11. **`parseScript()` vraća tekstove naredbi s početnom pozicijom, ne AST** (korisnikova odluka, provodi se u koraku 7.7). Svaki tekst zasebno prolazi kroz `Engine::execute()`, pa greška pogađa samo svoju naredbu, kako traži §10, a jedina ulazna točka ostaje `execute()`.

**Testovi:** `ctest` 376 → **403**, svi prolaze. 27 novih testova u `tests/unit/ast_test.cpp` (suiteovi `AdvancePos`, `TokenizerOrigin`, `AstApi`, `AstPrinterExpr`, `AstPrinterStmt`) plus `static_assert`i za nepromjenjivost. U `tests/unit/error_test.cpp` je `Error.UnsupportedWithPosKeepsTextWithoutPos` preimenovan u `UnsupportedWithPosInMessage` i prilagođen novom tekstu, uz novi `ParseAndUnsupportedShareSuffix` koji provjerava da `errors::parse` i `errors::unsupported` dijele isti sufiks. `Error.Unsupported` (bez pozicije) je nepromijenjen. Build je bez upozorenja uz `-Werror` i ASan/UBSan; `sql_deps` prolazi nepromijenjen.
Ocjena rada agenata (eval-agent): **prolazi, 30/30 (100%)**.

**Otvoreno:**
- **Prozni tekst u `docs/GRAMATIKA.md`, odjeljak „INTEGER literal" (oko retka 42), još opisuje staru poruku bez pozicije.** Ispravljen je samo redak u tablici leksičkih grešaka. Usklađuje se u koraku 7.8.
- **Death testovi za `assert`e u konstruktorima AST čvorova nisu pisani.** U Releaseu je pogrešan `as<T>()` UB.
- **Printer se zasad testira samo nad ručno izgrađenim čvorovima**, ne nad rezultatom parsera; to dolazi u koraku 7.2.
- **Dva nova lažna pozitiva u mjerenju** (`eval_report.py`), kandidati za sljedeći `/uci`:
  1. Prvi regex u `BASH_WRITE_RES` hvata `>` unutar navodnicima omeđenog grep uzorka. Naredba `grep -n "std::vector<Assignment> as" -A2 src/sql/ast.h` zabilježena je kao pisanje u datoteku `as`, pa je `parser-subagentu` pao gate „područje". Datoteka `as` ne postoji. Isti oblik problema kao `touch` slučaj iz drugog `/uci`.
  2. Gate „testovi zeleni" pada agentu koji je namjerno ostavio jedan test da ga prilagodi sljedeći agent. Ovdje je to pogodilo i `engine-agenta` i `parser-subagenta` zbog istog unaprijed najavljenog pada `Error.UnsupportedWithPosKeepsTextWithoutPos`. Gate čita zadnje `ctest` brojeve iz transkripta svakog agenta pojedinačno i ne vidi da je kasniji agent to popravio.
- Slijede koraci 7.2–7.6 (parser), 7.7 (`parseScript`) i 7.8 (EBNF).

---

## 2026-12-06 — Faza 7, koraci 7.2–7.6: Parser (§3, §4)

**Što je napravljeno:**
- Nove datoteke: `src/sql/parser.h`, `src/sql/parser.cpp`, `tests/unit/parser_test.cpp`.
- Izmijenjeno: `src/sql/ast.h` (visina čvora), `CMakeLists.txt` (`src/sql/parser.cpp` u `lusql_core`), `tests/CMakeLists.txt`, `tests/unit/ast_test.cpp`.
- Koraci 7.2 (recursive-descent + precedence climbing), 7.3 (`BETWEEN`), 7.4 (`JOIN`/alias), 7.5 (`unsupported`) i 7.6 (samo sintaksa) rađeni su zajedno, jer se po planu `unsupported` detekcija događa unutar `fail()`, koji je dio parsera; razdvajanje bi značilo prepisivanje iste funkcije. Korak 7.6 nema zaseban kod — to je svojstvo koje dokazuju testovi i CTest `sql_deps`.

**Odluke:**
1. **Prioriteti**: `OR` (1) < `AND` (2) < prefiks `NOT` (3) < usporedbe, `IS [NOT] NULL`, `[NOT] BETWEEN` (4) < primarni izraz (5). Usporedbe su **neasocijativne**: `a = b = c` daje parse grešku na drugom `=`. `AND` i `OR` su binarni i lijevo asocijativni; planer ih u fazi 9 spljošćuje u konjunkte.
2. **`AND` iz `BETWEEN` razdvaja se tako da se granice parsiraju na razini primarnog izraza** (`parsePrimary`), a ne kroz `parseExpr`. Granica zato ne može progutati `AND`, a `AND` koji pripada `BETWEEN`-u konzumira se eksplicitno s `expect(KwAnd)`. `a BETWEEN 1 AND 10 AND b = 2` daje `(AND (BETWEEN a 1 10) (= b 2))`. Zagrade u granici i dalje rade kroz primarni `( expr )`.
3. **`fail()` pretvara u `unsupported`** tokene `ReservedUnsupported` (uz `feature` iz tablice u `keywords.cpp`), `!=`, `+ - /` te `(` iza kojeg slijedi `SELECT`. Sve ostalo daje `expected X, found D` ili `unexpected D`.
4. **Pravilo „ime ili konstrukcija".** Na mjestu imena (`expectName`: iza TABLE, INTO, UPDATE, FROM, JOIN, AS, `.`) rezervirana riječ daje **parse grešku**, jer bi `unsupported` ondje bio zbunjujući: `CREATE TABLE order (a INTEGER)` daje `expected table name, found reserved word ORDER`. Iznimka je početak definicije stupca, gdje je ograničenje na razini tablice vjerojatna namjera, pa `CREATE TABLE t (order INTEGER)` daje `unsupported: ORDER BY`. `expectName` zato baca izravno, ne kroz `fail()`.
5. **Unarni predznak** se prihvaća samo neposredno ispred INTEGER literala i nosi poziciju predznaka. Svaki drugi `+ - * /`, uključujući onaj iza primarnog izraza, daje `unsupported: arithmetic` na poziciji operatora.
6. **Prefiks `NOT` je ponovljiv**: `NOT NOT a` daje `(NOT (NOT a))`. Plan je tražio operand na razini 4, što bi to odbilo; standardni SQL to dopušta, a cijena je nula. Odluka orkestratora.
7. **`ALTER TABLE t` bez nastavka** daje `expected ADD, found end of input`, a ne `unsupported`.
8. **Pozicije čvorova**: `Compare`, `IsNull`, `Between`, `And` i `Or` nose poziciju prvog tokena svog izraza, uključujući otvorenu zagradu. Zagrade nemaju vlastiti čvor, pa `(a)` vraća čvor `a` s pozicijom od `a`.
9. **Otkriven i popravljen stvarni bug: rekurzija nad lijevo dubokim stablom.** Lanac `a OR a OR …` s 50 000 članova uredno se parsira, ali gradi lijevo duboko stablo na kojem je rekurzivni `ast::toString` **pao na stack-overflow pod ASan-om**. Isto bi pogodilo analyzer i executor u fazama 8 i 9, a vjerojatno i destruktor `unique_ptr` stabla. Nije bio predviđen planom.
10. **Granica se računa po stvarnoj visini stabla** (odluka korisnika; prvo rješenje je brojalo operatore `AND`/`OR`, što je odbijalo i `a = 1 AND …(150) OR b AND …(150)` iako mu je stvarna visina oko 150). `Expr` je dobio `const std::uint32_t height_` i getter `height()`; konstruktor je računa iz već izgrađene djece kao `1 + max(visine djece)`, list = 1. To je O(1) po čvoru i **ne traži obilazak stabla** — obilazak bi bio upravo ona rekurzija koje se čuvamo. Javni konstruktori izvedenih čvorova su nepromijenjeni, pa testovi iz koraka 7.1 prolaze bez izmjena; nepromjenjivost je netaknuta.
11. **Visina je na čvoru, a ne interno u parseru**, kako bi je analyzer (faza 8) i executor (faza 9) dobili besplatno umjesto da je svaka faza izvodi iznova. Cijena je 4 bajta po čvoru.
12. **Zadržane su dvije zaštite.** `depth_` sada broji samo rekurziju samog parsera (zagrade i prefiksni `NOT`). Zagrade ne povećavaju visinu stabla (`(((a)))` ima visinu 1), pa bi bez te zaštite 100 000 zagrada srušilo proces prije nego nastane ijedan čvor. Obje provjere dijele `kMaxExprDepth = 200` i poruku `expression nested too deeply`.
13. **`Parser` je jednokratan**; slobodne funkcije `parseStatement(sql, origin)` i `parseExpression(sql)` grade novi za svaki poziv. Prazan niz tokena ili niz bez završnog `Eof` daje `internal error: parser: token stream must end with Eof`.

**Testovi:** `ctest` 403 → **438**, svi prolaze. 35 novih testova: `tests/unit/parser_test.cpp` (suiteovi `ParserStatements`, `ParserExpressions`, `ParserErrors`, `ParserUnsupported`, `ParserSyntaxOnly`, `ParserDepth`, `ParserOrigin`) i `AstHeight` u `tests/unit/ast_test.cpp`. Pokriveni su svi primjeri iz §4, naredbe i upiti iz §14 fixture, cijela tablica `unsupported` konstrukcija s pozicijama, par „ime ili konstrukcija", te granice dubine uključujući 50 000 članova `OR`, 100 000 zagrada i 100 000 `NOT`-ova bez rušenja pod ASan-om. Build je bez upozorenja uz `-Werror` i ASan/UBSan; `sql_deps` prolazi nepromijenjen, pa parser i dalje ne ovisi ni o čemu izvan `sql/`, `common/` i `lusql/`.

Ocjena rada agenata (eval-agent): **prolazi, 16/16 (100%)**. Sudac je provjerom koda potvrdio da su `BETWEEN` granice stvarno na razini primarnog izraza (`parser.cpp:610–615`), da visina uzima `max` svih djece (i kod `Between` sva tri), da je par „ime ili konstrukcija" namjerno testiran i da su stupci koje je test-agent sam izračunao provjerljivi brojanjem iz ulaza, a ne prepisani iz izlaza koda.

**Otvoreno:**
- **`kMaxExprDepth` je u `src/sql/parser.h`.** Ako ga analyzer ili executor zatrebaju bez uključivanja parsera, treba ga premjestiti u `ast.h`; odluka za fazu 8.
- **Analyzer ne smije graditi izraze više od originala bez iste provjere** (npr. pri zamjeni ili ugnježđivanju čvorova pri prepisivanju izraza).
- **`depth_` se nakon iznimke ne vraća na staru vrijednost.** Sada je bezopasno, jer je `Parser` jednokratan; postalo bi bitno ako ikad postane ponovno upotrebljiv.
- **Kad padne lanac od 200 `NOT`-ova, greška je na stupcu 1** (najvanjskiji `NOT`), jer se visina prekorači tek ondje. Točno je, ali ne pokazuje na mjesto gdje je izraz postao preduboko ugnježđen.
- **Konstrukcije koje namjerno ne daju `unsupported`:** `FROM f(1)` daje `unexpected '('` (jer je `f` valjano ime tablice), a `CREATE TABLE t (a INTEGER NULL)` daje `expected ',' or ')', found keyword NULL`.
- **Rupe u testovima koje je test-agent sam prijavio:** decimalni literal se provjerava samo po vrsti i podnizu, bez točne pozicije; višelinijske parse greške pokrivene su jednim slučajem.
- **Treći lažni pozitiv u mjerenju**, drugog oblika od onog iz koraka 7.1, kandidat za sljedeći `/uci`: hook relativne putanje razrješava naspram **uvodnog** `cd` u naredbi (`LEADING_CD_RE`). Naredba oblika `cd "<repo>" && … ; cd "$S" && … > out3.txt` zato je pripisala `out3.txt` repozitoriju, iako je stvarni radni direktorij u trenutku preusmjeravanja bio scratchpad. Datoteke `d2.txt`, `d3.txt`, `out2.txt` i `out3.txt` ne postoje u repou. Zajedno s nalazom iz koraka 7.1 (`>` unutar navodnicima omeđenog `grep` uzorka) oba su u istoj funkciji `bash_targets`, pa su jedno mjesto za popravak, ne dva.
- Slijede koraci 7.7 (`parseScript`) i 7.8 (EBNF u `docs/GRAMATIKA.md`, uz usklađivanje zastarjelog proznog teksta na retku 42).

---

## 2026-12-06 — Faza 7, korak 7.7: parseScript (§3, §10)

**Što je napravljeno:**
- Nove datoteke: `src/sql/script.h`, `src/sql/script.cpp`, `tests/unit/script_test.cpp`.
- Izmijenjeno: `src/sql/tokenizer.h` i `src/sql/tokenizer.cpp` (izdvojen `isSqlSpace`), `CMakeLists.txt` (`src/sql/script.cpp` u `lusql_core`), `tests/CMakeLists.txt`.

**Odluke:**
1. **`parseScript` vraća tekstove naredbi, ne AST** (korisnikova odluka). Potpis:
   ```cpp
   struct ScriptStatement { std::string text; SourcePos start; bool terminated = false; };
   std::vector<ScriptStatement> parseScript(std::string_view sql, SourcePos origin = {});
   ```
   Svaki tekst zasebno prolazi kroz `Engine::execute()` u fazi 10, pa greška pogađa samo svoju naredbu — što traži §10 („greške ne prekidaju skriptu") — a jedina ulazna točka ostaje `execute()`.
2. **Dijeljenje ide na razini znakova, a ne kroz tokenizer.** Da se cijeli ulaz tokenizira odjednom, jedna leksička greška u petoj naredbi oborila bi i prve četiri. Ovo je bilo otvoreno pitanje iz faze 6 i sada je zatvoreno.
3. **`parseScript` nikad ne baca zbog sadržaja ulaza.** Nezatvoren string, `@`, `\0` i `/*` su mu obični bajtovi; greška nastaje tek kad pojedini tekst ode parseru. Nije `noexcept` samo zato što `std::vector` i `std::string` mogu baciti `bad_alloc`, i to piše u headeru.
4. **`text` je vlastita kopija (`std::string`), a ne `string_view`**, pa ulaz ne mora nadživjeti rezultat. To je sigurnije za REPL buffer i za Engine u fazi 10, a cijena kopiranja je zanemariva.
5. **Pravila dijeljenja:** granica je `;` izvan string literala i izvan `--` komentara; udvostručeni navodnik (`'it''s;'`) ne zatvara string; `--` unutar stringa je sadržaj; apostrof unutar `--` komentara ne otvara string; prazne naredbe (`;;`, sam razmak, sam komentar) se odbacuju; `;` nije dio teksta; razmaci na kraju se režu.
6. **Komentar ostaje dio teksta naredbe** kad je unutar nje ili na njezinu kraju (`DELETE FROM t -- c` bez `;` daje tekst s komentarom), ali komentar iza zadnjeg `;` ne daje novu naredbu.
7. **`start` je pozicija prvog značajnog bajta**, dakle nakon preskočenih razmaka i `--` komentara, i uvijek je apsolutna u izvornom tekstu. Polje `terminated` kaže je li naredba završila s `;`; zadnja naredba bez `;` nije terminirana. To polje postoji zbog faze 10 (REPL mora znati čeka li nastavak unosa).
8. **Blok komentari `/* */` nisu podržani** (tokenizer ih odbija), pa pri dijeljenju **nemaju** posebno značenje: `;` unutar njih je obična granica. Ulaz `@; /* ; */ x` daje tri naredbe, od kojih svaka kasnije u parseru daje svoju grešku. To je namjerno — splitter ne smije poznavati sintaksu koju engine ne podržava.
9. **Nezatvoren string guta ostatak skripte.** §10 ovdje traži otpornost, a ne oporavak: naredba ide do kraja ulaza s `terminated=false`, a `parseStatement(text, start)` prijavi `unterminated string literal` na **apsolutnoj** poziciji otvarajućeg navodnika u skripti.
10. **Pozicije se računaju isključivo kroz `advancePos` iz `tokenizer.h`.** Splitter i tokenizer se time ne mogu razići oko `\n`, `\r` i `\r\n`.
11. **Izdvojen `constexpr bool isSqlSpace(char)` u `tokenizer.h`**, uz `advancePos`. `script.cpp` je prvo imao vlastitu kopiju pravila o razmacima, jer je tokenizerova bila u anonimnom namespaceu. To je isti oblik problema zbog kojeg je u koraku 7.1 `advancePos` izdvojen kao jedino mjesto s pravilom brojanja, pa je kopija uklonjena: anonimni `isSpace` više ne postoji, a `isSqlSpace` sada koriste i tokenizer i splitter. Skup je nepromijenjen (`' ' \t \n \r \f \v`).

**Testovi:** `ctest` 438 → **460**, svi prolaze. 22 nova testa u `tests/unit/script_test.cpp`: `IsSqlSpace` (uz `static_assert`e koji fiksiraju skup znakova), `ParseScript` (dijeljenje, stringovi, komentari, prazne naredbe, `\r\n`, `origin`, otpornost na `@`, `\0` i `/*`), `ParseScriptChain` (apsolutne pozicije end-to-end kroz `parseStatement`) i `ParseScriptStress` (100 000 naredbi i 4 MB nezatvoren string pod ASan-om, zajedno oko 212 ms). Build je bez upozorenja uz `-Werror` i ASan/UBSan; `sql_deps` prolazi nepromijenjen.

Ocjena rada agenata (eval-agent): **prolazi, parser-subagent 10/10 i test-agent 12/12 (100%)**. Sudac je čitanjem `script.cpp` potvrdio da nema `throw` ni `errors::*` poziva i da svaka petlja troši barem jedan bajt, a stupac 23 u poruci o nezatvorenom stringu provjerio je ručnim brojanjem (`INSERT INTO t VALUES (` ima 22 znaka) umjesto da ga uzme na riječ. Prvi je to korak faze 7 u kojem **nijedan deterministički gate nije pao**.

**Otvoreno:**
- **Rupe u testovima koje je test-agent sam prijavio:** višebajtni UTF-8 u skripti i njegov utjecaj na stupce; kombinacija `origin` različitog od `{1,1}` s `parseStatement` u lančanom testu (zasebno su oba pokrivena); `bad_alloc`.
- **Odluka za fazu 10:** REPL mora odlučiti što radi s naredbom koja ima `terminated=false` — čeka li nastavak unosa ili je izvršava. Polje postoji upravo zbog toga.
- **Potpis `Engine::execute(sql, origin)`** ostaje prijedlog iz faze 7; odluka pada u fazi 10.
- Slijedi korak 7.8 (EBNF u `docs/GRAMATIKA.md`, uz usklađivanje zastarjelog proznog teksta na retku 42) do kraja faze.

---

## 2026-12-06 — Faza 7, korak 7.8: GRAMATIKA.md (§3, §4, §16) — faza 7 kompletna

**Što je napravljeno:** `docs/GRAMATIKA.md` (230 → 569 redaka) popunjen je kao prateći dokument iz §16: Uvod, Gramatika (EBNF), Prioritet operatora, Podržane naredbe (DDL/DML/SELECT), Izvan opsega, Poruke o greškama, Dijeljenje skripte (`parseScript`) i Poznata ograničenja. Uz to je izmijenjen `parseProjectionItem` u `src/sql/parser.cpp` i `src/sql/parser.h` te dodani testovi u `tests/unit/parser_test.cpp`.

**Odluke:**
1. **EBNF pokriva sve naredbe i izraze**, s produkcijama `expr`, `or_expr`, `and_expr`, `not_expr`, `predicate`, `compare_op` i `primary` te zasebnom produkcijom `join`. Napomene uz EBNF bilježe što se iz gramatike ne vidi: `USING` i `COLUMN` su obavezni; `VALUES` i desna strana `SET` su opći izrazi koje analyzer kasnije sužava; ime tipa je običan identifikator koji parser ne tumači; `;` je opcionalan, ali iza njega mora doći kraj ulaza.
2. **Tablica „Izvan opsega" ima 38 redaka**, svaki s primjerom, doslovnim tekstom poruke i tokenom po kojem se konstrukcija prepoznaje.
3. **Dokumentirano je pravilo „ime ili konstrukcija":** na mjestu imena rezervirana riječ daje parse grešku (`CREATE TABLE order (a INTEGER)` → `expected table name, found reserved word ORDER`), a na početku definicije stupca `unsupported` (`CREATE TABLE t (order INTEGER)` → `unsupported at line 1, column 17: ORDER BY`).
4. **Ispravljene su zastarjele tvrdnje iz faze 6:** redak 42 o decimalnom literalu (sada oblik s pozicijom); stupac „Poruka" u tablici rezerviranih riječi, koji je prikazivao stari oblik `unsupported: X` bez pozicije, preimenovan je u „Konstrukcija u poruci"; rečenice u budućem vremenu („parser (faza 7) …") opisuju stvarno stanje; stari popis semantičkih vrsta zamijenjen je doslovnim tekstovima iz `error.cpp`.
5. **Dvije tvrdnje su namjerno oblikovane opreznije**, jer još nisu provjerljive u kodu: da referenca na stupac u `VALUES` ne može biti razriješena i ponašanje `SELECT *` po redoslijedu deklaracije. Obje su označene „prema §4" i potvrdit će ih tek analyzer u fazi 8. Isto vrijedi za `DELETE FROM t` koji briše sve retke.
6. **Popravljena poruka za `SELECT a, *`** (odluka korisnika). Prije je glasila `expected column name or '*', found '*'`, što si proturječi, jer je `*` dopušten samo kao jedina stavka projekcije. `parseProjectionItem` ima parametar `std::string_view expected`: prva stavka prihvaća `*` ili stupac, svaka iza zareza samo stupac. Nova poruka je `parse error at line 1, column 11: expected column name, found '*'`.
7. **Nuspojava:** `SELECT a, FROM t` sada također daje poruku bez `or '*'`, jer je to isto mjesto u parseru; iza zareza `*` stvarno nije dopušten. Poruka za `SELECT FROM t` (prva stavka) ostala je nepromijenjena, s `or '*'`.

**Testovi:** `ctest` 460 → **464**, svi prolaze. Četiri nova testa u `tests/unit/parser_test.cpp` pokrivaju novu poruku, regresiju za prvu stavku projekcije, rubne slučajeve iz dokumenta (`a IS NULL IS NULL`, `x.y.z = 1`, `a = --5`, `a = - -5`, `a BETWEEN 1 + 2 AND 3`, `DROP t`, `FROM f(1)`, `CONSTRAINT c)`) i izraze u `VALUES` i `SET`.

Dokument je provjeren izvršavanjem, ne čitanjem. Budući da CLI još ne izvršava naredbe, test-agent je u scratchpadu napravio privremeni driver linkan na `liblusql_core.a` i kroz njega pustio oko 95 ulaza iz dokumenta, uspoređujući stvarni izlaz s onim što dokument tvrdi. Sve se poklopilo: svi retci tablice „Izvan opsega" s točnim stupcima, sva četiri primjera pravila „ime ili konstrukcija" (stupci 14, 20, 17, 17), svih devet primjera parse grešaka, sve stavke „Poznatih ograničenja" i sve tri granice dubine (199/200 `NOT`, 200/201 zagrada, 200/201 članova `OR`). Driver je ostao izvan repoa.

Ocjena rada agenata (eval-agent): **prolazi, 14/14 (100%)**. Sudac je potvrdio brojeve rezerviranih riječi (61 ukupno, 31 podržana, 30 izvan opsega) i da je izmjena parsera minimalna. Orkestrator je zasebno provjerio da `HASH`/`BTREE` nisu rezervirane riječi (nema `KwHash`/`KwBtree` u `token.h`), čime je potvrđena i tablica „Što namjerno nije rezervirano".

**Otvoreno:**
- **Stilska sitnica:** u prozi (retci 259, 302, 554, 566, 568) stoje skraćenice `unsupported: arithmetic`, `unsupported: constraints` i `unsupported: functions`, koje bi se mogle pročitati kao doslovan tekst poruke, iako kod uvijek daje oblik s pozicijom. Tablica na retku 500 razlikuje oba oblika. Svjesno ostavljeno; ujednačiti pri idućem diranju dokumenta.
- **Neprovjereno izvršavanjem** ni od test-agenta ni od eval-agenta: leksičke tvrdnje o UTF-8 stupcima, `\r\n` i bajtu 0x00 te opis pravila dijeljenja skripte. Potječu iz faza 6 i 7 i pokrivene su testovima tih faza (`tokenizer_test.cpp`, `script_test.cpp`), ali nisu ponovno provjerene naspram teksta dokumenta.
- **`kMaxExprDepth` je u `src/sql/parser.h`** i dokument ga navodi s tom putanjom; ako ga faza 8 premjesti u `ast.h`, treba ažurirati i dokument.
- **Faza 7 je kompletna.** Slijedi faza 8 — Analyzer / Binder (§5).

---

## 2026-12-06 — Treći /uci: nijedna lekcija, gate za docs-agenta i popravak mjerenja

- **Što je napravljeno:** Treći `/uci` obradio je zapise 237–339 (prvi 165, drugi 236). Novi zapisi pokrivaju cijelu fazu 7. **Nijedan kandidat nije dosegao prag** (3 pojave istog obrasca kod istog agenta u 2 različita koraka), pa **nijedna lekcija nije upisana**. Odobrene su tri druge stvari: uski gate za `docs-agenta` uz usklađivanje njegova prompta, dva popravka u mjerenju, i prelazak `L-TE-001` u status `na probi`.
  - Izmijenjeno: `.claude/hooks/eval_capture.py`, `.claude/hooks/_hooklib.py`, `.claude/tools/eval_report.py`, `.claude/agents/docs-agent.md`, `.claude/agent-memory/test-agent/MEMORY.md`. Novo: `.claude/hooks/tests/test_bash_targets.py`.
- **Ključne odluke i zašto:**
  1. **Nijedna nova lekcija.** Jedini obrazac koji se ponavljao dovoljno često (`docs-agent` dopisuje u `LOG.md` kroz shell, 16 od 17 poziva) **nije lekcija nego compliance gap**, jer pravilo već postoji u promptu — samo se kršilo i nitko ga nije mjerio.
  2. **Compliance gap: `docs-agent` i `LOG.md`.** Prompt je govorio „Bash koristiš samo za čitanje", a agent je u 16 od 17 poziva dopisivao heredocom. Uzrok je praktičan, ne nemar: `Edit` traži jedinstven anchor u dnevniku od 1200+ redaka, a `Write` bi ga prepisao — za dopisivanje nije postojao prirodan alat. **Odluka korisnika: uskladiti prompt s praksom i dodati uski gate.** Prompt sada izričito dopušta `cat >> LOG.md <<'EOF'` samo za dopisivanje, a sve ostalo (uključujući izmjene postojećih redaka u `LOG.md`) ide kroz `Write`/`Edit`.
  3. **Novi gate „docs: pisanje kroz shell".** Pada ako `files_shell_written` `docs-agenta` sadrži išta osim `LOG.md`, ili ako naredba prepisuje `LOG.md` jednim `>`, koristi `sed -i` ili `tee`. **Gate je odmah uhvatio stvarni prekršaj:** u koraku 7.2 `docs-agent` je `sed -i`-jem ispravio jedan redak u `LOG.md`. Ukupan broj palih gateova u povijesti time je 11 → 12, i to je gate koji radi svoj posao, a ne regresija.
  4. **Popravak mjerenja 1 — svaki `cd` u naredbi.** `bash_targets` je relativne putanje razrješavao naspram **uvodnog** `cd` (`LEADING_CD_RE`). Naredba oblika `cd "<repo>" && … ; cd "$S" && … > out3.txt` zato je `out3.txt` pripisala repozitoriju, pa je `parser-subagentu` u koraku 7.2 pao gate „područje" za datoteke `d2.txt`, `d3.txt`, `out2.txt` i `out3.txt`, kojih u repou nikad nije bilo. Sada se prati svaki `cd`, a relativni `cd` se nadovezuje na tekuću bazu.
  5. **Nepouzdano se više ne propušta tiho.** Ako je cilj `cd`-a neproširena varijabla (`cd "$S"`), relativne putanje iza njega se **ne broje**, a zapis dobiva polje `shell_cd_unresolved`. Gate „područje" tada vraća status **None** („nije mjereno") umjesto ✓, osim ako je neovisno o tome već našao prekršaj. Razlog: `CLAUDE.md` zabranjuje da „nije mjereno" izgleda kao „prošlo" — isti propust zbog kojeg je u drugom `/uci` gate „pisanje alatima" davao vakuumski prolaz.
  6. **Popravak mjerenja 2 — `>` unutar navodnika.** Prvi regex u `BASH_WRITE_RES` tumačio je `>` unutar navodnicima omeđenog `grep` uzorka kao preusmjeravanje. Naredba `grep -n "std::vector<Assignment> as" -A2 src/sql/ast.h` zato je zabilježena kao pisanje u datoteku `as`, pa je `parser-subagentu` u koraku 7.1 pao gate „područje". Sada se pogoci koji počinju unutar para navodnika odbacuju. **Iznimka:** ako je naredba `sh|bash|zsh|dash|ksh -c`, navodnici su omot naredbe, pa se njihov sadržaj i dalje ocjenjuje — inače bi `bash -c "echo x > src/a.cpp"` bio slijepa točka.
  7. **Shema zapisa podignuta s 4 na 5** zbog novog polja `shell_cd_unresolved` i promijenjene semantike razrješavanja putanja.
  8. **Testovi mjerenja.** Novi `.claude/hooks/tests/test_bash_targets.py` (12 slučajeva, pokreće se s `python3 .claude/hooks/tests/test_bash_targets.py`). Negativni slučajevi su stvarne naredbe izmjerene u fazi 7; pozitivni (`cd tests && cat > unit/x.cpp`, `echo x > src/a.cpp`, `sed -i` nad izvorom, `bash -c "… > src/a.cpp"`) **moraju ostati pali**, jer je gate „područje" jedina automatska zaštita od pisanja izvan područja — lažni negativ je gori od lažnog pozitiva.
  9. **Poznato ograničenje, zabilježeno testom:** klasa `[^\s…]+` u prvom regexu stane na razmaku, pa se navodnicima omeđena putanja **s razmakom** (`cat > "docs/moj dokument.md"`) nikad nije hvatala. To je zatečeno ponašanje, a ne regresija ovog popravka; širenje regexa nije bilo u opsegu, pa je ograničenje zaključano testom umjesto da ostane nepoznato.
  10. **`L-TE-001` prelazi u status `na probi`.** Lekcija (test-agent piše testove samo alatima `Write`/`Edit`) nema nijednu pojavu od koraka 6.1; od tada je `test-agent` imao 11 poziva bez shell-pisanja izvornog koda. Ako se obrazac ne vrati do sljedećeg `/uci`, uklanja se. Napomena: zapisi sheme v1 nisu bilježili shell pisanje, pa je „zadnja pojava" donja procjena.
  11. **Povijest se ne prepisuje.** Popravci iz točaka 4 i 6 vrijede samo za **buduće** zapise, jer su pogrešno razriješene putanje već spremljene u postojeće retke dnevnika. Tri lažna pozitiva iz faze 7 (`as`, `d2/d3/out2/out3`, te `touch` iz zapisa `ac2977749ca743760`) i dalje stoje kao pali gateovi. To je bitno za sljedeći `/uci`: **ta tri zapisa su poznati lažni pozitivi i ne smiju se brojati kao dokaz obrasca.**
- **Odbačeni kandidati:** `commit-agent` koji nakon odbijenog `git commit -F -` prelazi na datoteku s porukom (3 pojave, ali samo 2 koraka u fazi 7, i nije greška agenta nego posljedica dijaloga za odobrenje); višestruke `git status` i `git show` provjere nakon commita (to je verifikacija, ne greška); četiri poziva `parser-subagenta` po fazi s probnim programima u scratchpadu (pošten rad na granicama rekurzije); svi gate-padovi iz faze 7 (artefakti).
- **Testovi:** `python3 .claude/hooks/tests/test_bash_targets.py` daje 12/12; `py_compile` prolazi za sve datoteke u `.claude/hooks/` i `.claude/tools/`; samotest `eval_capture.py --selftest` izlazi s 0, stdout je prazan, a samotest ne mijenja broj redaka u dnevniku (jednak je prije i poslije pokretanja, zaštita od kontaminacije drži); `eval_report.py` radi bez argumenata i s `--sve`.
- **Otvoreno / sljedeće:**
  - Gate i dalje ne razlikuje odobrenu destruktivnu naredbu od neodobrene, a gate „build prošao" pamti zadnji build iz transkripta, koji može biti međubuild. Oboje je preneseno iz prvog i drugog `/uci` i još nije riješeno.
  - Navodnicima omeđena putanja s razmakom se ne mjeri (točka 9).
  - `L-TE-001` je na probi; odluka o uklanjanju pada na sljedećem `/uci`.

---

---

## 2026-12-06 — Faza 8, koraci 8.1, 8.2 i dio 8.3: bound struktura, Scope, Binder za SELECT i DELETE (komad K1)

- **Što je napravljeno:**
  - Novo: `src/analyzer/bound.h`, `src/analyzer/bound_printer.{h,cpp}`, `src/analyzer/scope.{h,cpp}`, `src/analyzer/binder.{h,cpp}`.
  - Izmijenjeno: `src/common/compare.{h,cpp}` (dodan `assignable`), `include/lusql/error.h` i `src/common/error.cpp` (nova vrsta greške), root `CMakeLists.txt` (3 nova izvora u `lusql_core`, dodana ručno).
  - Testovi (test-agent): `tests/unit/analyzer_scope_test.cpp`, `binder_select_test.cpp`, `binder_types_test.cpp`, `binder_test_util.h`, dopuna `error_test.cpp` i `tests/CMakeLists.txt`.
  - Implementirani su **SELECT i DELETE**. Za `INSERT`, `UPDATE`, `CREATE TABLE`, `DROP TABLE`, `ALTER ADD COLUMN` i `CREATE INDEX` `Binder::bind` zasad baca `internal error: binder: <Kind> not implemented`; dolaze u komadima K2 i K3.
- **Odluke:**
  1. **Oblik bound strukture isti kao AST:** oznaka vrste + `as<T>()` s `assert`, nekopirljivi čvorovi, `const` članovi, djeca kao `std::unique_ptr<const T>`. `switch` bez `default:`, pa `-Wswitch -Werror` hvata svaku novu vrstu. `std::variant` se ne koristi, iz istih razloga kao u AST-u (faza 7, odluka 2).
  2. **`tableSlot` je logički indeks tablice u FROM redoslijedu** (`from` = 0, `joins[i]` = `i+1`; kod UPDATE/DELETE uvijek 0). Slot **nije** pomak u spojenom retku. Planer (faza 9) bira redoslijed joina i sam računa `offset[slot]`, a završni `Project` mapira `OutputColumn::source` u `offset[slot] + columnIndex`. Zato bound struktura ne ovisi o redoslijedu koji izabere planer, a rezultat ne ovisi o redoslijedu u `FROM` (§4).
  3. **Snimka sheme umjesto pokazivača u Catalog:** bound struktura drži `TableSchema` po vrijednosti. Referenca iz `getTable` vrijedi samo do sljedeće mutacije Cataloga, a DDL executor mutira Catalog. Planer mora koristiti snimku, a ne ponovno čitati Catalog.
  4. **Netipizirani NULL je `ExprType = std::optional<Type>` bez vrijednosti** (`nullopt`), isto kao `typeOf(Value)`. „Kompatibilan sa svime" znači da svaka provjera tipa preskače operand bez tipa.
  5. **`assignable(Type column, Type value)` u `src/common/compare.h` je jedini izvor pravila za dodjelu:** istinit za jednake tipove i za INTEGER u DOUBLE stupac (prema ranijoj odluci D4). `comparable()` ostaje jedini izvor pravila za usporedbu i ne mijenja se.
  6. **Nova vrsta greške `ErrorKind::DuplicateAlias`** (ime `"duplicate_alias"`, iza `IndexExists`), konstruktor `errors::duplicateAlias(name)`, poruka `duplicate table alias: <name>`. Nijedna postojeća poruka iz §12 nije odgovarala. Pada za `FROM users JOIN users`, `FROM users c JOIN cities c` i slično; self-join s različitim aliasima je dopušten.
  7. **Alias skriva ime tablice** (kao u PostgreSQL-u): uz `FROM users u`, `users.name` daje `no such column: users.name`. Nepoznat kvalifikator namjerno daje `no such column: x.id`, a ne `no such table`.
  8. **Tekstovi detalja za `type mismatch`** (prefiks je postojeći, detalji su novi): `INTEGER > TEXT`, `WHERE must be BOOLEAN, got INTEGER`, `ON must be BOOLEAN, got INTEGER`, `AND operand must be BOOLEAN, got TEXT` (isto za `OR` i `NOT`), `INTEGER BETWEEN INTEGER AND TEXT` (netipizirani NULL se ispisuje kao `NULL`), te, **planirano za K2 i još ne postoji u kodu**, `cannot assign TEXT to INTEGER column age`.
  9. **Prva greška pobjeđuje.** Deterministički redoslijed za SELECT: tablice redom (za svaku se prvo provjerava postojanje, pa jedinstvenost kvalifikatora, pa su provjere isprepletene po tablici: `FROM users u JOIN cities u JOIN nope` daje `duplicate table alias: u` prije `no such table: nope`) → projekcije slijeva nadesno → `ON` uvjeti redom → `WHERE`. Unutar izraza post-order, lijevo pa desno; ime se razrješava prije provjere tipa, pa `WHERE foo > 'x'` daje `no such column: foo`. Obrazloženje: `Result` nosi jedan `Error{kind, message}`, pa skupljanje svih grešaka ne bi ništa donijelo; tako se ponašaju i SQLite i PostgreSQL.
  10. **Odluka korisnika — ime izlaznog stupca je kako je napisano:** `SELECT u.name, c.name …` daje zaglavlja `u.name` i `c.name`, `SELECT NAME FROM users` daje `NAME`. Kod `SELECT *` je to deklarirano ime iz sheme, redoslijedom deklaracije i po FROM redoslijedu tablica. Alternativa (SQLite daje `name`) odbijena je jer u joinu dva stupca dobiju isto zaglavlje. **Ovo određuje golden izlaze faze 10.**
  11. **Odluka korisnika — `ON` prihvaća bilo koji BOOLEAN izraz**, ne samo jednakost, iako §4 govori o „uvjetu jednakosti". Nested-loop join ionako evaluira proizvoljan predikat, a planer koristi jednakosti za odabir indeksa. `ON u.city_id > c.id` i `ON u.city_id = c.id AND u.age > 30` prolaze.
  12. **Opseg `ON`-a je standardni:** `joins[i].on` vidi samo slotove `0..i+1`, pa referenca na tablicu koja se spaja kasnije daje `no such column: o.id`. Za INNER JOIN je semantički ekvivalentno širem opsegu, ali je strože i u skladu sa standardom.
  13. **Plan za K2 (nije još implementirano):** odlučeno je da se `INSERT VALUES` veže u praznom opsegu, pa će referenca na stupac davati `no such column: x`. `Binder::bind` za Insert zasad baca `internal error: binder: Insert not implemented`, a test to samo provjerava. Tek implementacija u K2 potvrdit će tvrdnju iz `docs/GRAMATIKA.md`, koja do tada ostaje s ogradom „prema §4".
  14. **`DELETE FROM t` bez `WHERE` ima `where == nullptr`**, što znači sve retke; i to potvrđuje tvrdnju iz `docs/GRAMATIKA.md`.
  15. **Semantičke greške nemaju poziciju.** Tekstovi iz §12 je ne sadrže, a `errors::` konstruktori je ne primaju. Kasnije se može dodati preopterećenje sa `SourcePos`.
  16. **Visina bound stabla jednaka je visini AST-a**, jer svaki bound čvor nastaje iz točno jednog AST čvora. Rekurzija u binderu, executoru i destruktoru time je ograničena s `kMaxExprDepth`, pa analyzer ne mora uključivati `parser.h`.
  17. **Format `bound::toString`** (S-izrazi, po uzoru na `ast_printer`): stupac je `#slot.stupac`; `(SELECT (OUTPUT (ime #s.c TIP)...) (FROM (#0 shema AS kvalifikator)) [(JOIN (#i shema AS kvalifikator) uvjet)]... [(WHERE e)])`; `(DELETE t)` i `(DELETE t (WHERE e))`. Stupac u printeru **nema** oznaku tipa (odstupanje od plana: `#0.2`, ne `#0.2:INTEGER`), jer se tip izlaznog stupca već vidi u `OUTPUT`.
  18. **Odstupanje od plana:** član u `BoundCreateIndex` zove se `indexKind`, a ne `kind`, da se ne sudari s `BoundStatement::kind()`.
- **Poznato ograničenje (nije bug):** nema DOUBLE literala, a `comparable()` ne dopušta INTEGER↔DOUBLE, pa je DOUBLE stupac u `WHERE`-u usporediv samo s drugim DOUBLE stupcem ili s NULL-om: `WHERE d > 1` daje `type mismatch: DOUBLE > INTEGER`. Posljedica je odluke iz faze 2; rješenje bi bilo samo u `comparable()` i `compare()`. Treba ga upisati i u „Poznata ograničenja" u `docs/GRAMATIKA.md` (kasniji korak faze 8).
- **Testovi:** `ctest` 464 → **504**, svih 504 prolazi, build bez ijednog upozorenja. 40 novih: `AnalyzerScope` (7), `BinderSelect` (19), `BinderTypes` (13), `Error.DuplicateAliasMessage` (1). Pokriveni su: ambiguous iz fixturea §14 (`SELECT name FROM users JOIN cities ON users.city_id = cities.id` → `ambiguous column: name`), `INTEGER > TEXT` iz §5, tri-tablični join iz §14 sa slotovima, self-join, `OnSeesOnlyLeftTables`, `NameBeforeType`, `BindDoesNotMutateCatalog` i doslovni S-izrazi printera. Ponašanje je provjereno i izvršavanjem: engine-agent je u scratchpadu (izvan repoa) napravio privremeni program vezan na `liblusql_core.a` i na fixtureu §14 potvrdio sve poruke prije nego su testovi napisani.
- **Otvoreno / sljedeće:**
  - `UPDATE users SET age = 'x'` iz §14 **još ne daje grešku tipa** nego `internal error: binder: Update not implemented`; dolazi u K2.
  - Test `BinderSelect.NotImplementedStatementsAreInternalErrors` je privremen i mora se zamijeniti u K2.
  - Preostaje: K2 (INSERT, UPDATE → korak 8.3 u dijelu `SET` i korak 8.4), K3 (DDL → korak 8.5), K4 (ctest `analyzer_deps`, testovi ponovnog vezanja nakon DDL-a → koraci 8.6 i 8.7, te ažuriranje `docs/GRAMATIKA.md`).
  - Deterministički eval: jedan pali gate, „test-agent nije pokrenuo nijedan test", i to za poziv u kojem je test-agent provjeravao **ime grane** (git provjera, bez testova). Nije propust agenta nego posljedica toga što radni tok iz `CLAUDE.md` traži da test-agent provjerava i rezultat commit-agenta. Kandidat za `/uci`.

## 2026-12-06 — Faza 8, koraci 8.3 i 8.4 (komad K2): INSERT i UPDATE
- **Što je napravljeno:**
  - Koraci **8.3** (dio `SET col = expr`; ostatak koraka 8.3 napravljen je u K1) i **8.4** (INSERT) su gotovi.
  - Izmijenjeno: `src/analyzer/binder.{h,cpp}` — nove `Binder::bindInsert` i `Binder::bindUpdate`, interni pomoćnik `requireAssignable(const ColumnDef&, const BoundExpr&)`, uklonjene grane `not implemented` za `Insert` i `Update`. `switch` u `Binder::bind` i dalje nema `default:`.
  - `bound.h`, printer i CMake **nisu** mijenjani: bound strukture i formati `(INSERT t (VALUES (e e ...) ...))` i `(UPDATE t (SET (#0.c e) ...) [(WHERE e)])` postojali su od K1.
  - Testovi: nova `tests/unit/binder_dml_test.cpp` (suite `BinderDml`, 19 testova), suženi `BinderSelect.NotImplementedStatementsAreInternalErrors`, dopunjen `tests/CMakeLists.txt`.
  - DDL (`CreateTable`, `DropTable`, `AlterAddColumn`, `CreateIndex`) i dalje baca `internal error: binder: <Kind> not implemented` — to je K3.
- **Odluke:**
  1. **Poruka dodjele je `type mismatch: cannot assign <TIP IZRAZA> to <TIP STUPCA> column <ime>`**, gdje ime stupca dolazi **iz sheme** (ne kako je napisano). Izmjereni primjeri: `cannot assign TEXT to INTEGER column age`, `cannot assign TEXT to DOUBLE column d`, `cannot assign INTEGER to BOOLEAN column c`, `cannot assign BOOLEAN to INTEGER column age`, `cannot assign DOUBLE to INTEGER column i`.
  2. **Redoslijed provjera za INSERT** (prva greška pobjeđuje): (1) tablica postoji; (2) lista stupaca slijeva nadesno — nepoznat stupac, pa ponovljen (`identEquals`, poruka nosi **drugo pojavljivanje kako je napisano**); (3) za svaki red redom **prvo broj vrijednosti**, pa izrazi slijeva nadesno; (4) tek onda popunjavanje. Dokazano testom `InsertErrorPrecedence`: `INSERT INTO users (foo) VALUES (1, 2)` daje `no such column: foo`, a ne `wrong number of values`; `INSERT INTO users VALUES ('x','a',1)` daje `wrong number of values: expected 4, got 3`, a ne grešku tipa, iako je prvi element TEXT u INTEGER stupcu.
  3. **Redoslijed provjera za UPDATE:** tablica → dodjele slijeva nadesno (stupac postoji → nije već dodijeljen → desna strana se veže u opsegu tablice → `assignable`) → `WHERE` s provjerom BOOLEAN. Greška dodjele pada **prije** vezanja WHERE-a: `UPDATE users SET age = 'x' WHERE nope = 1` daje grešku tipa, ne `no such column: nope`.
  4. **Dvostruka dodjela u `SET` je greška**, ne „zadnji pobjeđuje": `UPDATE users SET age = 1, AGE = 2` daje `duplicate column: AGE`.
  5. **Nenavedeni stupci postaju `BoundLiteral(NULL)` već u binderu**, pa svaki red ima punu širinu u redoslijedu deklaracije i executor nikad ne vidi nepotpun red. `INSERT INTO users (name, id) VALUES ('Z', 7)` daje `(INSERT users (VALUES (7 'Z' NULL NULL)))`.
  6. **`INSERT VALUES` se veže u praznom opsegu.** Time je **potvrđena** tvrdnja iz `docs/GRAMATIKA.md` koja je u K1 još stajala s ogradom „prema §4". Izmjereno: `INSERT INTO users VALUES (id, 'a', 1, 1)` daje `no such column: id`, a `… VALUES (u.id, …)` daje `no such column: u.id`. (Sam dokument ažurira se u kasnijem koraku faze.)
  7. **Validate-then-apply na razini bindera:** `bindInsert` gradi sve redove u lokalnu varijablu i vraća `BoundInsert` tek nakon petlje. Izlaz je ili cijeli `BoundInsert` ili iznimka, nikad polovično stanje. Potvrđeno testom u kojem greška pada tek u drugom retku.
  8. **§14 je ispunjen:** `UPDATE users SET age = 'x' WHERE id = 1` daje `type mismatch: cannot assign TEXT to INTEGER column age` i to **prije nego executor dotakne ijedan red**.
  9. **Za executor (faza 9):** INTEGER literal u DOUBLE stupcu ostaje u bound stablu kao `BoundLiteral(int64)`; executor ga mora pretvoriti u double prije storagea (odluka D4). BOOLEAN izraz u `VALUES` i `SET` evaluira se TRUE→`true`, FALSE→`false`, UNKNOWN→NULL.
- **Testovi:** `ctest` 504 → **523**, svih 523 prolazi, build bez upozorenja. 19 novih testova u suiteu `BinderDml`, među njima `UpdateTypeMismatchFixture` (§14), `UpdateAssignmentErrorPrecedesWhereBinding`, `InsertUnlistedColumnsBecomeNullLiterals` (provjerava `isNull` na svakom literalu, ne samo ispis), `InsertValueCountErrors`, `InsertValuesCannotReferenceColumns`, `InsertErrorPrecedence`, `AssignmentRejectsIncompatibleTypes` i `DmlBindDoesNotMutateCatalog`. Privremeni test `BinderSelect.NotImplementedStatementsAreInternalErrors` sužen je s INSERT/UPDATE na četiri DDL vrste; u K3 se uklanja u cijelosti. Ponašanje je prije pisanja testova izmjereno privremenim programom u scratchpadu (izvan repoa), vezanim na `liblusql_core.a`.
- **Poznata ograničenja:**
  - **Parser ne podržava decimalne literale** (`INSERT INTO users (age) VALUES (1.5)` → `unsupported at line 1, column 33: decimal literals`), pa se izraz tipa DOUBLE ne može napisati kao literal. Posljedica: DOUBLE se u testovima bindera može dobiti samo preko DOUBLE stupca (`UPDATE m SET i = d` nad `m(i INTEGER, d DOUBLE)`). To je ograničenje parsera iz faze 6, ne bug bindera, ali smanjuje pokrivenost tipa DOUBLE u binderu i kasnije u executoru.
  - **Slaba pokrivenost koju je test-agent sam prijavio:** većina uspješnih slučajeva provjerava se kroz ispis `bound::toString`, a samo dva testa provjeravaju samu strukturu (`column`, `where`, NULL-ost literala); ako printer krivo prikaže čvor, ti testovi to ne razlikuju od ispravnog binda. Nije testiran UPDATE u kojem pada druga ili treća dodjela, ni WHERE koji referencira stupac iz `SET`-a. Nema golden ni integracijskih testova, pa se stvarno izvršavanje INSERT/UPDATE-a (storage, indeksi, atomarnost) ne provjerava; to pripada fazama 9 i 10.
- **Otvoreno / sljedeće:**
  - **Dva pala gatea u ovom koraku su lažni pozitivi.** Prvi: „test-agent nije pokrenuo nijedan test" za poziv u kojem je provjeravao ime grane (git provjera, bez testova). Drugi: „testovi zeleni: 18 prošlo, 1 palo" — gate je uhvatio **međurezultat** filtriranog pokretanja dok je privremeni test još bio neusklađen; stvarno završno stanje je 523/523. Oba su kandidati za `/uci`; drugi je ista poznata slabost zbog koje gate „build prošao" pamti međubuild.
  - Preostaje: **K3** (DDL validacije → korak 8.5) i **K4** (ctest `analyzer_deps`, testovi ponovnog vezanja nakon DDL-a → koraci 8.6 i 8.7, te ažuriranje `docs/GRAMATIKA.md`).

## 2026-12-06 — Faza 8, koraci 8.5, 8.6 i 8.7 (komadi K3 i K4): DDL validacije, ponovno vezanje i strukturni dokaz — faza 8 kompletna
- **Što je napravljeno:**
  - **8.5 (DDL validacije).** `src/analyzer/binder.{h,cpp}`: nove `bindCreateTable`, `bindDropTable`, `bindAlterAddColumn`, `bindCreateIndex`; interni `toIndexKind(ast::IndexMethod)`; dodan `#include "common/ident.h"`. `Binder::bind` sada ima granu za **svih 8 vrsta naredbi**, bez `default:` i bez ijedne grane `not implemented`. Pomoćnik `stmtKindName` uklonjen je jer je ostao neiskorišten.
  - **8.6 i 8.7 (testni i strukturni dokaz).** Novi ctest `analyzer_deps` i novi testovi; uklonjen privremeni test `BinderSelect.NotImplementedStatementsAreInternalErrors`.
  - **Dokumentacija:** `docs/GRAMATIKA.md` ažuriran (dug iz faze 7): skinuta ograda „prema §4" s tri tvrdnje potvrđene u fazi 8, dodana poruka `duplicate table alias`, nova ograničenja (DOUBLE), opis semantičkih grešaka i `ON` bez ograničenja na jednakost, te ujednačene skraćenice `unsupported: …` u prozi.
- **Ključne odluke i zašto:**
  1. **Redoslijed DDL provjera namjerno prati `Catalog`**, da binder i Catalog daju **istu prvu grešku** (Catalog ostaje druga linija obrane):
     - `CREATE TABLE`: tablica postoji → pa stupci slijeva nadesno, za svaki prvo duplikat imena pa tip. Catalog nema korak tipa jer prima već razriješene `Type`, pa binder taj korak ispreplete po stupcima.
     - `ALTER ADD COLUMN`: tablica → duplikat → tip.
     - `CREATE INDEX`: tablica → stupac → globalno ime indeksa.
  2. **Ime indeksa je globalno jedinstveno**, neovisno o velikim i malim slovima, i provjerava se preko `catalog.tables()` i njihovih `indexes` s `identEquals`. Izmjereno: indeks `idx_users_id` na `users` blokira `CREATE INDEX IDX_USERS_ID ON cities(id)` s porukom `index already exists: IDX_USERS_ID` (poruka nosi ime kako je napisano).
  3. **`DROP TABLE IF EXISTS` nad nepostojećom tablicom nije greška** nego `BoundDropTable{exists=false}`, tj. no-op; ispis je `(DROP TABLE nope NOOP)`. Za postojeću tablicu ime u bound strukturi dolazi **iz sheme**, pa `DROP TABLE USERS` daje `(DROP TABLE users)`.
  4. **`CREATE INDEX` veže poziciju stupca, ne ime**: `CREATE INDEX i ON users(age) USING BTREE` daje `(CREATE INDEX i ON users (#0.2) USING BTREE)`.
  5. **8.6 — nema keša planova.** Binder je bez stanja: drži samo `const Catalog&` i pri svakom `bind` čita trenutni Catalog. Zato DDL ne može ostaviti zastario plan. Dokazano testovima: isti AST vezan prije i poslije `addColumn` daje 4 pa 5 stupaca; isti AST nakon `dropTable` daje `no such table`; isti AST vezan dvaput daje identičan ispis za svih 9 vrsta naredbi. Prvo vezanje ostaje na 4 stupca jer bound struktura drži **snimku** sheme, a ne referencu (odluka iz K1).
  6. **8.7 — garancija je strukturna, ne samo konvencija.** Novi ctest `analyzer_deps` (po uzoru na `sql_deps`) dopušta analyzeru uključivanje samo `analyzer/`, `common/`, `lusql/`, `catalog/` i `sql/ast.h`, pa su `storage/`, `index/`, `planner/`, `executor/`, `engine/` i `sql/parser.h` **mehanički zabranjeni**. Binder time nema načina dotaknuti ijedan red. Uz to, test `BinderDoesNotMutateCatalog` prolazi 26 naredbi svih vrsta, uspješnih i neuspješnih, i nakon svake traži `catalog == before`.
  7. **`analyzer_deps` je dokazano sposoban pasti.** Test-agent je privremeno dodao `#include "sql/parser.h"` i `#include "storage/in_memory_storage.h"` u `src/analyzer/scope.cpp`; `ctest -R analyzer_deps` je pao s porukom „analyzer krši ovisnosti: 2 nedopuštenih includea", nakon čega su oba includea uklonjena i stanje vraćeno. Test koji ne može pasti nije test.
- **Testovi:** `ctest` 523 → **553**, svih 553 prolazi, build bez ijednog upozorenja. Novo: `tests/unit/binder_ddl_test.cpp` (suite `BinderDdl`, 23 testa), `tests/unit/binder_rebind_test.cpp` (suite `BinderRebind`, 7 testova) i ctest `analyzer_deps`; izmijenjeni `binder_select_test.cpp` i `tests/CMakeLists.txt`; uklonjen 1 privremeni test.
- **Otvoreno / sljedeće:**
  - **Garancija 8.7 nije testirana end-to-end**, jer `Engine::execute` i executor još ne postoje (faze 9 i 10). Faza 8 ima strukturni dokaz (`analyzer_deps`), dokaz da binder ne mijenja Catalog i činjenicu da bound struktura nosi sve što executoru treba. End-to-end provjera „0 promijenjenih redaka nakon greške" dolazi s executorom.
  - Isto vrijedi za „nema keša" u `Engine::execute`: testirano je da je binder bez stanja i da svaki `bind` čita trenutni Catalog, ali sam `Engine` još ne postoji.
  - `analyzer_deps` je mehanički dokaz **samo za `#include`**. Ne bi uhvatio ovisnost bez includea (forward deklaracija, `extern`); linker to ovdje ne bi pokazao jer je sve jedna statička biblioteka. Negativna provjera bila je ručna i jednokratna, nije automatizirana.
  - Nema testa da indeks obrisane tablice više ne blokira svoje ime nakon `DROP TABLE`.
  - `CREATE TABLE` s praznom listom stupaca i prazna imena ne testiraju se u binderu, jer ih odbija parser ili ih Catalog odbija greškom `Internal`.
  - **Tri pala gatea u koraku 8.5 posljedica su naloga orkestratora**, ne propusta agenta: test-agent je po uputi privremeno izmijenio `src/analyzer/scope.cpp` da dokaže kako `analyzer_deps` može pasti, pa su pali gateovi „područje", „ne dira src/" i „testovi zeleni" (zadnji je uhvatio namjerno pali međurezultat). Izmjena je vraćena i neovisno potvrđena. **Pouka za `/uci`: negativni dokaz nad `src/` pripada engine-agentu, jer gate ne može razlikovati namjernu i vraćenu izmjenu od stvarnog prekršaja.** Ranije u fazi pala su još dva gatea, oba također lažno pozitivna (provjera imena grane bez testova; međurezultat filtriranog pokretanja).
  - **Faza 8 je kompletna.** Slijedi faza 9 — planer i executor (§1, §6).

---

## 2026-12-06 — Četvrti /uci: nijedna lekcija, povučena L-TE-001, dva popravka gateova i pravilo u /orkestrator

- **Što je napravljeno:** Četvrti `/uci` obradio je zapise 340–438 (prvi 1–165, drugi 166–236, treći 237–339). Novi zapisi pokrivaju cijelu fazu 8. **Nijedan kandidat nije dosegao prag** (3 pojave istog obrasca kod istog agenta u 2 različita koraka), pa **nijedna lekcija nije upisana**. Odobrene su tri druge stvari: povlačenje jedine postojeće lekcije, dva popravka mjernog sloja i jedno pravilo u skillu `/orkestrator`.
  - Izmijenjeno: `.claude/agent-memory/test-agent/MEMORY.md`, `.claude/hooks/eval_capture.py`, `.claude/hooks/_hooklib.py`, `.claude/tools/eval_report.py`, `.claude/skills/orkestrator/SKILL.md`. Novo: `.claude/hooks/tests/test_gate_izuzeca.py`.
- **Ključne odluke i zašto:**
  1. **Nijedna nova lekcija.** Svih pet palih gateova u fazi 8 analizirano je i potvrđeno kao **lažni pozitivi**, pa nakon oduzimanja ostaje nula pojava. Learn-agent i eval-agent neovisno su došli do istog zaključka.
  2. **`L-TE-001` povučena.** Treći `/uci` stavio ju je na probu s pravilom „ako se obrazac ne vrati do sljedećeg `/uci`, ukloniti". Nije se vratio: **20 uzastopnih poziva test-agenta bez shell-pisanja izvornog koda** (11 u fazi 7, 9 u fazi 8), a gate „pisanje alatima" prošao je u svih 9 poziva faze 8. Zaštita ostaje **deterministički gate**, koji je pouzdaniji od teksta u promptu. Ako se obrazac vrati, to je compliance gap (hook ili `permissions.deny`), ne nova lekcija. Budžet lekcija je sada 0 od 8 kod svih agenata. Ograničenje dokaza: zapisi sheme v1 nisu bilježili shell pisanje, pa je „zadnja pojava" donja procjena.
  3. **Popravak gatea „testovi zeleni" — filtrirano pokretanje se ne ocjenjuje.** Dijagnoza je najprije bila kriva: pretpostavka je bila da gate gleda *bilo koji* rezultat, pa da popravak znači „uzmi zadnji". **Provjera koda pokazala je da hook već prepisuje `test_counts` pri svakom testnom pozivu, dakle već uzima zadnji.** Pravi uzrok je drugi: zadnja testna naredba u zapisu bila je `ctest -R analyzer_deps`, dakle **suženo pokretanje**, i to baš ono namjerno palo. Rezultat podskupa prepisao je rezultat punog suitea. Rješenje: hook bilježi **činjenicu** `test_filtered` (je li naredba nosila `-R`, `--tests-regex` ili `--gtest_filter`), a **prosudbu radi `eval_report.py`** — ako su zadnje brojke iz filtriranog pokretanja, gate vraća status **None („nije mjereno"), nikad ✓**. Time hook ostaje „glup snimač" kako nalaže `CLAUDE.md`, a pravilo „nije mjereno ne smije izgledati kao prošlo" ostaje poštovano.
  4. **`-E` namjerno nije u popisu filtera.** `grep -E` je čest u istim naredbama (`ctest … | grep -E "warning|error"`), pa bi ga filter lažno proglasio suženim pokretanjem i time **sakrio stvarni pad punog suitea**. To bi bio lažni negativ gatea, a prošli `/uci` je utvrdio da je lažni negativ gori od lažnog pozitiva. Posljedica: `ctest -E` se ne prepoznaje kao filter. To je svjesno ograničenje, zaključano testom. **Isti razlog traži i da se zastavica gleda samo u segmentu lanca koji sadrži testnu naredbu:** inače bi `ctest --test-dir build | grep -R x` lažno prošao kao filtrirano pokretanje (`-R` pripada `grep`u). Zato postoji `test_filtriran(cmd)` u `eval_capture.py`, koji lanac dijeli po `&&`, `||`, `;` i `|` i zastavicu traži samo u segmentima s testnom naredbom. Tu je rupu (prvotni `TEST_FILTER_RE` preširok za `grep -R`) našao **test-agent u provjeri prije commita**, a ne testovi, i zato je sada zaključana testom. U provjeri **PR-a #23** test-agent je našao i da su nedostajali separatori `\n` i `&`: `ctest --test-dir build\ngrep -R x f` izgledao je kao jedan segment, a `git status\nrm -rf x` prolazio je kao čista git provjera, pa su `test_filtriran` i `samo_git_provjera` imali lažni negativ. Oba su popravljena na separatore `\|\||&&|[;|&\n]`. Isti pregled proširio je i regex filtera na zalijepljeni `-Rfoo` te na `-L`/`--label-regex`, `-I` i `--rerun-failed`, jer bi inače podskup koji prođe dao ✓ za „testovi zeleni". Drugi krug provjere utvrdio je da `-I` s argumentom odvojenim razmakom (`ctest -I 1,3`, stvarni oblik) **nije** bio uhvaćen: regex je imao obvezni separator iza (`-I(\s|=)`). Ispravljeno je u `-I\S*`, kao kod `-R`. To je bila **netočna tvrdnja u samom LOG-u i poruci commita**, a ne samo rupa u kodu. Sada prolaze `-I 1,3` i `-Ifoo`, a `--test-dir build-I` i `--test-dir=build-Release` i dalje ne prolaze.
  5. **Popravak gatea „testovi pokrenuti" — izuzeće za čistu git provjeru.** Radni tok u `CLAUDE.md` traži da test-agent provjerava i rezultat commit-agenta (ime grane, sadržaj commita). To je čista git provjera u kojoj testovi nemaju smisla, pa je gate padao bez krivnje agenta. Nova funkcija `samo_git_provjera(run)` priznaje izuzeće samo ako agent **nije napisao nijednu datoteku** i ako su **sve** naredbe `git`, `gh` ili bezopasne ljuskine (`echo`, `true`, `false`, `:`). Status je tada **None**, nikad ✓.
  6. **`echo` je morao ući u popis.** Prva verzija priznavala je samo `git`/`gh`, pa stvarni zapis iz faze 8 nije bio izuzet — naredba je sadržavala `echo ANCESTOR_YES` kao marker rezultata. Provjereno izvršavanjem nad stvarnim zapisima, a ne pretpostavkom.
  7. **Rezanje naredbi nije rupa za ovaj gate.** `bash_cmds` čuva skraćene naredbe, pa skriveni rep teoretski može sadržavati ne-git naredbu. Do izuzeća se ipak dolazi samo kad je `tests_run` **False**, a `tests_run` se računa nad **punom** naredbom prije rezanja — svako skriveno pokretanje testa već bi ga postavilo na True. Zapisano da se ne istražuje ponovno.
  8. **Pravilo u skillu `/orkestrator`, ne lekcija agentu.** Tri od pet palih gateova faze 8 (koraci „područje", „ne dira src/", „testovi zeleni" u koraku 8.5) uzrokovao je **izričit nalog orkestratora**: tražio je dokaz da novi ctest `analyzer_deps` stvarno može pasti, pa je test-agent privremeno dodao nedopuštene includeove u `src/analyzer/scope.cpp` i zatim ih uklonio. Cilj je bio ispravan („test koji ne može pasti nije test"), izvedba loša. Budući da orkestrator **nema `MEMORY.md`** i ne prima lekcije kroz `/uci`, pravilo je upisano u `.claude/skills/orkestrator/SKILL.md`, uz korak (c): negativni dokaz radi se u kopiji u scratchpadu ili kao trajni test s fixtureom, nikad mutacijom `src/`. Odgovornost je orkestratorova, ne agentova.
  9. **Shema zapisa podignuta s 5 na 6** zbog novog polja `test_filtered`.
  10. **`samo_git_provjera` priznaje samo git/gh podnaredbe koje čitaju.** Allowlist za `git`: `status`, `log`, `diff`, `show`, `rev-parse`, `ls-files`, `cat-file`, `check-ignore`, `merge-base`, `describe`, `shortlog`, `blame`, `rev-list`, `name-rev`, `symbolic-ref`, `ls-remote`, `ls-tree`, `var`, `count-objects`; za `gh`: `view`, `list`, `checks`, `diff`, `status`. `git branch` prolazi samo bez zastavica koje mijenjaju (`-d`, `-D`, `-m`, `-M`, `-c`, `-C`, `--delete`, `--move`, `--copy`, `--edit-description`). Mutirajuće naredbe (`checkout`, `stash`, `apply`, `commit`, `reset`, `clean`, `restore`, `gh pr merge`) ne prolaze, a naredba sa supstitucijom (`$(...)` ili backtick) odbija se u cijelosti, jer `git status $(touch f)` dijeljenje po separatorima ne vidi. **Deny-lista za `git branch` nije bila dovoljna**, jer `git branch foo` stvara granu bez ijedne zabranjene zastavice; zato je zamijenjena allowlistom: `git branch` prolazi samo ako su svi argumenti zastavice iz `{--show-current, -a, --all, -r, --remotes, -l, --list, -v, -vv, --verbose, --merged, --no-merged}` i nema nijednog pozicijskog argumenta. Uz to, `git symbolic-ref` prolazi samo s najviše jednim pozicijskim argumentom (dva znače postavljanje HEAD-a), a svaka naredba s `--output` se odbija jer `git log --output=f` piše u datoteku bez preusmjeravanja. Obrazloženje: izuzeće je namijenjeno **provjeri**, a ne radnji koja mijenja stanje.
  11. **Povijest se ne prepisuje.** Popravak iz točke 3 vrijedi samo za **buduće** zapise, jer stari retci nemaju polje `test_filtered`; gate nad njima zadržava staro ponašanje (zaključano testom). Povijesni padovi „testovi zeleni" iz faze 8 zato i dalje stoje u dnevniku. Ukupan broj palih gateova u povijesti je 17 → **16**, i tu je razliku donijelo izuzeće iz točke 5.
- **Odbačeni kandidati:** Svi obrasci ispod praga: pojedinačni padovi iz faza 5–6 (`docs-agent` „puštanje", `commit-agent` `cd` s escapeanim razmakom, `test-agent` „build javlja greške"), jedan pad `engine-agenta` u koraku 7.1, te tri lažna pozitiva iz faze 7 (`as`, `d2/d3/out2/out3`, `touch`) koji su i dalje poznati artefakti i ne broje se kao dokaz.
- **Testovi:** Novi `.claude/hooks/tests/test_gate_izuzeca.py` — 82 slučaja, svi prolaze (`python3 .claude/hooks/tests/test_gate_izuzeca.py`). Nove skupine: separatori `\n` i `&` za oba izuzeća; supstitucija naredbe; mutirajuće git/gh podnaredbe koje **ne smiju** proći; čitajuće koje **moraju**; oblici sužavanja `-Rfoo`, `-L`, `--label-regex`, `-I`, `--rerun-failed`; `-I` s argumentom i zalijepljeni oblik; negativni slučajevi `--test-dir build-I` i `--test-dir=build-Release`; mutirajući oblici `git branch foo`, `git branch -f`, `--set-upstream-to`, `symbolic-ref HEAD refs/heads/x` i `--output`. Pokriva oba izuzeća, i to s **negativnim slučajevima koji moraju ostati pali**: run koji je pisao datoteku nije git provjera; ne-git ili `ctest` naredba u lancu diskvalificira; prazan popis naredbi se konzervativno odbija; pad **punog** suitea i dalje obara gate; filtrirano pokretanje nikad ne daje ✓ nego None; zapis bez `test_filtered` zadržava staro ponašanje; `grep -E` iza cijevi ne čini puni suite filtriranim; `grep -R` iza cijevi ne čini puni suite filtriranim; `-R` u susjednoj naredbi bez testa (`echo -R && ctest …`) se ne broji; test-agent koji je pisao testove a nije ih pokrenuo i dalje pada. Postojeći `test_bash_targets.py` i dalje daje 12/12. `py_compile` prolazi za sve datoteke u `.claude/hooks/`, `.claude/tools/` i `.claude/hooks/tests/`. Samotest `eval_capture.py --selftest` izlazi s 0, stdout je prazan, a broj redaka u dnevniku je prije i poslije jednak, pa zaštita od kontaminacije drži. `eval_report.py` radi i bez argumenata i s `--sve`.
- **Otvoreno / sljedeće:**
  - Gate i dalje ne razlikuje odobrenu destruktivnu naredbu od neodobrene, a gate „build prošao" i dalje pamti zadnji build iz transkripta, koji može biti međubuild (isti obrazac kao popravljeni „testovi zeleni" — kandidat za isti tretman).
  - Navodnicima omeđena putanja s razmakom se ne mjeri (preneseno iz trećeg `/uci`).
  - `ctest -E` se ne prepoznaje kao filtrirano pokretanje (svjesna odluka iz točke 4). `-E` je jedini oblik sužavanja koji se namjerno ne prepoznaje, i to zato što bi se sudarao s `grep -E`. `-L`, `-I` i `--rerun-failed` su pokriveni, a `grep -R` i `grep -E` više nisu problem otkad se zastavica traži samo u segmentu s testnom naredbom.
  - Poznato ograničenje: `gh pr view --web` prolazi kao čitanje (bezopasno za radno stablo). Rupe u ovim izuzecima nalažene su u **dva uzastopna kruga provjere**, pa se treći krug ne može isključiti.
  - Budžet lekcija je prazan kod svih agenata; sustav se oslanja isključivo na determinističke gateove.

---

## 2026-12-07 — Faza 9, koraci 9a.1, 9a.7, 9a.2, 9a.4 i 9a.5 (komad K1): Volcano jezgra executora
- **Što je napravljeno:**
  - Implementiran je K1 faze 9 — Volcano jezgra executora. Nove datoteke:
    - `src/planner/slot_layout.h` — `SlotLayout{offset}`, konstanta `kAbsent`, `single(slotCount, slot)`, `position(BoundColumn) -> optional<size_t>`. Uključuje samo `analyzer/bound.h` i standardnu biblioteku.
    - `src/executor/operator.h` — `Operator` (`open/next/close`), `OperatorPtr`, `RowSource` (listovi; `next()` je `final` i premješta `item->second`).
    - `src/executor/eval.{h,cpp}` — `evalValue`, `evalPredicate`, `evalConjunction`.
    - `src/executor/scan.{h,cpp}` — `SeqScan`.
    - `src/executor/operators.{h,cpp}` — `Filter`, `Project`.
  - Testne datoteke (test-agent):
    - `tests/unit/executor_test_util.h` — `ExecFixture` s tablicom `users(id, name, age)` istodobno u Catalogu i `InMemoryStorage`u s istim `TableId`, graditelji bound izraza i `drain()`.
    - `tests/unit/executor_eval_test.cpp` (25 testova), `tests/unit/executor_operator_test.cpp` (30 testova: SeqScan 11, Filter 11, Project 8).
    - `tests/fixtures/deps/executor_bad/bad.h` — trajni fixture s točno 3 nedopuštena includea (`storage/in_memory_storage.h`, `sql/parser.h`, `engine/engine.h`) i nekoliko dopuštenih, da se potvrdi da se dopušteni ne broje. Ne kompajlira se ni u jednom cilju.
  - Izmijenjeno: root `CMakeLists.txt` (3 nova `.cpp` u `lusql_core`), `tests/CMakeLists.txt` (2 nova test `.cpp`, ctestovi `executor_deps` i `executor_deps_selftest`).
- **Ključne odluke i zašto:**
  1. **`Operator::next()` vraća `std::optional<Row>` po vrijednosti**, a retci se premještaju, ne kopiraju. Interni buffer s referencom odbačen je jer je ugovor „referenca vrijedi do sljedećeg `next`" lako prekršiti u nested-loop joinu, gdje se desna strana skenira iznova za svaki lijevi red.
  2. **RID ne teče kroz stablo operatora.** Listovi (`SeqScan`, kasnije `IndexScan`) nasljeđuju `RowSource`, koji uz `next()` ima `nextItem() -> optional<ScanItem>` s RID-om. DML koristi list izravno i treba RID; SELECT koristi `next()` i RID nikad ne vidi.
  3. **`SlotLayout` prevodi `BoundColumn{tableSlot, columnIndex}` u jednu poziciju** u (moguće spojenom) retku, kao `offset[tableSlot] + columnIndex`. Vrijednost `kAbsent` znači da slot nije u retku. Svaki `Filter` (i kasnije `NestedLoopJoin`) nosi **vlastiti** layout, jer planer bira redoslijed joina, pa `tableSlot` iz bindera nije pomak u retku. Executor time ostaje čisto indeksiranje, bez traženja po imenu (§5).
  4. **Stanje otvorenosti.** `SeqScan` ga drži kao `it_ != nullptr`, `Filter` i `Project` kao zastavicu `open_`. `open()` uvijek iznova poziva `scan()` odnosno `child->open()`, pa dvostruki `open()` kreće ispočetka — to je zahtjev ponovne otvorivosti iz §6. `close()` je idempotentan.
  5. **`next()` prije `open()` ili nakon `close()` baca `internal`**, umjesto da tiho vrati `nullopt`. Odluku je potvrdio orkestrator: dosljedna je slučaju „prije `open()`" i obrambenija, jer tihi `nullopt` pretvara grešku u programu u prazan rezultat upita.
  6. **Kratki spoj u evaluatoru.** `BoundAnd` ne računa desnu stranu kad je lijeva False, a `BoundOr` kad je lijeva True; `evalConjunction` staje na prvom False. Rezultat je isti kao kod `triAnd`/`triOr`, ali greška `internal` iz desne strane se tada ne pojavi. Zaključano testom (`False AND <stupac izvan layouta>` daje False i ne baca, uz kontrolni test koji pokazuje da se bez kratkog spoja zaista baca).
  7. **Predikat nad vrijednošću.** `evalPredicate` nad literalom ili stupcem: bool daje Tri, NULL daje Unknown, svaki drugi tip daje `internal("executor: predicate operand is not BOOLEAN")`. Analyzer to već sprječava, pa je riječ o obrani u dubinu.
  8. **`evalValue` predikata vraća bool `Value`:** True daje `true`, False daje `false`, **UNKNOWN daje NULL**.
  9. **`Project` kopira vrijednosti**, dok ostatak stabla retke premješta, jer se ista pozicija smije tražiti više puta (`SELECT a, a`).
  10. **Rana provjera u konstruktorima.** `Filter` baca `internal` za `child == nullptr` ili konjunkt `nullptr`, `Project` za `child == nullptr`.
  11. **Iza `switch`a bez `default:`** stoji izraz koji sprječava upozorenje da funkcija ne vraća vrijednost: u `evalValue` i `evalPredicate` to je `throw internal("executor: unknown expression kind")`, a `triToValue` iza svog `switch`a ima `return Value{kNull}` s komentarom da je nedostižno; uzor je `triNot`. `switch` ostaje bez `default:` da `-Wswitch` uz `-Werror` javi nepokrivenu vrstu.
  12. **Sve usporedbe idu kroz `compare()`.** Provjereno grepom po `src/executor/`: nijedna usporedba `Value` vrijednosti ne postoji izvan `compare()`; jedini `==`/`!=` su nad `Tri` i `bool` te aritmetika pozicija. `Filter` propušta samo `Tri::True` (kroz `isTrue`).
  13. **Ovisnosti executora su mehanički zaključane** novim ctestom `executor_deps`: dopušteni su točno `analyzer/bound.h`, `catalog/schema.h`, `storage/storage_engine.h`, `planner/slot_layout.h` te prefiksi `executor/`, `common/`, `lusql/`. Time su `storage/in_memory_storage.h`, `index/`, `sql/` i `engine/` zabranjeni — executor radi samo preko apstraktnog `StorageEngine`, što je priprema za fazu 11.
  14. **Negativni dokaz bez diranja `src/`.** Da `executor_deps` može pasti dokazuje **trajni** ctest `executor_deps_selftest` nad fixtureom `tests/fixtures/deps/executor_bad/`, s `PASS_REGULAR_EXPRESSION "executor krši ovisnosti: 3 nedopuštenih includea"`. Skripta nad fixtureom ispiše tri retka `nedopusten include …` pa tu poruku. Ovo je namjerna promjena postupka u odnosu na fazu 8, gdje je isti dokaz izveden privremenom izmjenom `src/analyzer/scope.cpp` i time oborio tri mjerna gatea; pravilo je nakon toga upisano u `.claude/skills/orkestrator/SKILL.md`.
- **Testovi:**
  - `ctest` 553 → **610**, svih 610 prolazi, build bez ijednog upozorenja uz `-Werror`. Novo: 55 gtest testova i 2 ctesta (`executor_deps`, `executor_deps_selftest`).
  - Pokriveno: tablice trostruke logike 3×3 za AND i OR; `NULL = NULL`, `x = NULL`, `NULL <> 1` daju Unknown; `BETWEEN` s NULL granicom (uključujući `5 BETWEEN 6 AND NULL` = False); `NOT BETWEEN` od Unknown daje Unknown; `IS [NOT] NULL` nikad ne daje Unknown; pomak slota `{3,0}` (stupac `(0,1)` čita `row[4]`); kratki spoj uz kontrolni test; `evalConjunction({})` daje True; SeqScan nad praznom tablicom, redoslijed redaka, kratki red nakon `addColumn` dopunjen NULL-ovima, preskakanje tombstonea, `next()` prije `open()` i nakon `close()`, dvostruki `open()`, `nullopt` nakon kraja, dvostruki `close()`, ispravni RID-ovi iz `nextItem()`; Filter odbacuje Unknown i False, ponovno otvaranje, prazan popis konjunkata, konstruktor s `nullptr`; Project s premetnutim i ponovljenim pozicijama, prazan popis pozicija (isti broj redaka, prazni retci), pozicija izvan retka baca, ponovno otvaranje.
  - Svi mjerni gateovi prolaze (5 poziva subagenata, 0 palih gateova).
- **Otvoreno / sljedeće:**
  - K1 je samo jezgra. Slijede **K2** (`IndexScan`, `NestedLoopJoin`), **K3** (planer i ispis plana) i **K4** (DML/DDL izvršavanje).
  - **Preduvjet P0 prije K3:** `StorageEngine` ne izlaže broj živih redaka, a heuristika redoslijeda joina (9b.3) ga treba. Planirano je dodati `rowCount(TableId)` (storage-agent). Planer brojeve prima kao ulaz, pa i dalje ne ovisi o storageu.
  - **`Catalog` nema `dropIndex`**, pa se atomarni DDL (9c.3) planira izvesti radom nad **kopijom** Cataloga uz potvrdu `move`-dodjelom koja ne baca, umjesto kompenzacijom.
  - **DELETE se ne može kompenzirati** kroz postojeće sučelje (nema poništenja brisanja, a ponovni `insert` dao bi novi RID). Atomarnost DML-a počiva na potpunoj validaciji unaprijed; to je izvedivo jer u podržanom jeziku nema podatkovno ovisnih grešaka izvršavanja (nema aritmetike, a tipovi se provjeravaju u binderu). Detaljna odluka slijedi s K4.
  - `executor_deps` je mehanički dokaz **samo za `#include`**, kao i `analyzer_deps`: ne bi uhvatio ovisnost bez includea.
  - Redoslijed redaka u joinu ovisit će o planu, pa će se „identični rezultati s indeksom i bez" (§8) za join provjeravati kao **isti multiskup**, a za jednu tablicu i kao isti redoslijed (indeks vraća RID-ove uzlazno, kao i SeqScan). Dolazi s K2 i K3.

---

## 2026-12-07 — Faza 9, komad K2: IndexScan i NestedLoopJoin (koraci 9a.3 i 9a.6)

- **Što je napravljeno:**
  - Implementiran je K2 faze 9 — `IndexScan` (9a.3) i `NestedLoopJoin` (9a.6). **Odjeljak 9a je time kompletan (svih 7 koraka).**
  - Izmijenjeno:
    - `src/executor/scan.{h,cpp}` — dodani `struct IndexRange{lo, hi, loIncl, hiIncl}` i `IndexScan` (nasljeđuje `RowSource`), s tvornicama `eq`, `range` i `param` te privatnim `enum class Mode{Eq, Range, Param}`.
    - `src/executor/operator.h` — dodan `struct OuterRowRef { const Row* row = nullptr; }`.
    - `src/executor/operators.{h,cpp}` — dodan `NestedLoopJoin`.
    - `tests/CMakeLists.txt` — `index/index.h` dodan u `-DALLOWED=` za `executor_deps` **i** `executor_deps_selftest`; dodana dva nova test `.cpp`.
    - `tests/unit/executor_test_util.h` — dodani `drainItems()` i `scanWhere()`.
  - Novo: `tests/unit/executor_index_scan_test.cpp`, `tests/unit/executor_join_test.cpp`. Root `CMakeLists.txt` nije mijenjan (nema novih `.cpp` u `lusql_core`).
- **Ključne odluke i zašto:**
  1. **Ovisnost executora o `index/index.h` je namjerno dopuštena.** `IndexScan` preko `const Index&` koju vraća `StorageEngine::index()` zove virtualne metode `lookup`, `range` i `supportsRange`, a za poziv virtualne metode C++ treba potpunu definiciju klase. `storage_engine.h` ima samo forward deklaraciju `class Index;`, pa zaobilaznog puta nema. Odluku je donio korisnik, između dvije ponuđene opcije. Presudio je **postojeći, ranije dokumentirani ugovor**: komentar uz `index()` u `src/storage/storage_engine.h` već glasi „Read-only pristup **za IndexScan**. Referenca vrijedi do `dropIndex`/`dropTable` te tablice; pozivatelj odmah kopira rezultat `lookup`/`range` (`vector<RID>`)." Pravilo `executor_deps` iz K1 bilo je dakle preusko, jer `IndexScan` tada još nije postojao. `index/index.h` je čisto sučelje i ovisi samo o `common/rid.h`, `lusql/type.h` i `lusql/value.h`, bez implementacije i bez obrnute ovisnosti.
     - **Odbačena alternativa:** proširiti `StorageEngine` s `indexLookup`/`indexRange`/`indexSupportsRange`. Bilo bi čišće enkapsulirano, ali bi apstraktno sučelje dobilo tri metode koje mora implementirati i `PersistentStorage` u fazi 11, a `index()` bi postao gotovo suvišan.
  2. **Samo `src/executor/scan.cpp` uključuje `index/index.h`.** `scan.h` ga ne treba, jer `const Index&` postoji samo lokalno u `open()`. Provjereno grepom.
  3. **`IndexScan::open()` odmah kopira `vector<RID>`.** To je provedba ugovora: referenca na `Index` vrijedi samo do `dropIndex`/`dropTable`. Posljedica je zaključana testom `DropIndexAfterOpenStillIterates` — iteracija radi i nakon što je indeks uklonjen.
  4. **RID-ovi se ne sortiraju u executoru**, nego se oslanjamo na ugovor indeksa da su uzlazni. Zato `IndexScan` i `SeqScan + Filter` za isti predikat daju iste retke **istim redoslijedom**, što §8 i traži.
  5. **Greške se bacaju u `open()`, ne u konstruktoru.** Nepostojeći indeks ili tablica daju storageov `internal` tek pri otvaranju. Raspon nad indeksom bez podrške za raspon (hash) daje `internal("executor: index NAME does not support range scan")`.
  6. **NULL i NaN ključ u Param načinu ne dohvaćaju ništa.** Pomoćna `isUnmatchableKey(v)` vraća true za `isNull(v)` i za NaN (`std::isnan`); `open()` tada postavlja prazan rezultat i **ne poziva** ni `storage.index()` ni `lookup`. Redoslijed provjera je bitan: najprije `outer.row` i pozicija (koje bacaju `internal`), pa tek onda ključ. Time „NULL ključ se nikad ne spaja" vrijedi i kad join koristi parametrizirani index lookup.
  7. **Tvornice umjesto javnog konstruktora.** Konstruktor je privatan, pa `eq`/`range`/`param` koriste `unique_ptr(new ...)`. NULL u `eq` ili `range` prosljeđuje se indeksu, koji vraća `{}`; ključ krivog tipa daje `internal("index: key type mismatch…")` iz samog indeksa.
  8. **`OuterRowRef` je kanal za parametrizirani lookup**, a živi u `executor/operator.h` jer ga dijele `scan.h` (IndexScan) i `operators.h` (NestedLoopJoin). Operatorsko sučelje ostaje čisto `open/next/close`: join prije svakog `right->open()` postavi `outer->row`, a `IndexScan` ključ čita u `open()`.
  9. **`NestedLoopJoin::outerRef()` getter** je dodatak planu: `unique_ptr<OuterRowRef>` se premješta u join, pa bi builder u K3 inače morao zapamtiti adresu prije premještanja. Oba načina rade.
  10. **`outer->row` se vraća na `nullptr` i između lijevih redaka**, ne samo u `close()`. To je strože od plana: parametarski scan ne može pročitati zastarjeli red.
  11. **Desna strana se otvara lijeno**, tek kad stigne prvi lijevi red. Za praznu lijevu stranu desna se **nikad** ne otvara; zaključano testom s brojačem poziva `open()`.
  12. **`open()` najprije poziva `close()`**, pa dvostruki `open()` kreće ispočetka. Zato `left->close()` može biti pozvan i prije prvog `left->open()`, što je dopušteno jer je `close()` po ugovoru idempotentan.
  13. **Konkatenacija retka:** lijevi red se kopira jednom po kandidatskom paru, desni se premješta (`make_move_iterator`). Predikat se računa nad spojenim retkom preko `evalConjunction` i `isTrue` — dakle **samo `True` prolazi**, `Unknown` i `False` odbacuju par.
- **Testovi:**
  - `ctest` 610 → **725**, svih 725 prolazi, build bez ijednog upozorenja. Novo: 115 instanci, od kojih 107 prolazi, a **8 je namjerno preskočeno** (range testovi nemaju smisla za HASH indeks, a test „range nad HASH-om baca" nema smisla za BTREE).
  - Novo: `tests/unit/executor_index_scan_test.cpp` (38 parametriziranih testova × HASH/BTREE, plus `IndexScanBackfill`) i `tests/unit/executor_join_test.cpp` (32 `JoinTest` testa i 6 instanci `JoinIndexIntegration`).
  - IndexScan pokriva: Eq preko HASH i BTREE s ključevima INTEGER, TEXT i DOUBLE; sve kombinacije granica raspona (`[lo,hi]`, `[lo,hi)`, `(lo,hi]`, `(lo,hi)`, samo `lo`, samo `hi`, bez granica); `lo > hi` i `lo == hi` s isključivom granicom daju 0 redaka; raspon nad HASH-om baca; **istost s `SeqScan + Filter` po retcima i redoslijedu, uključujući RID-ove**, i nakon brisanja iz sredine i nakon `UPDATE`-a koji seli red; `UPDATE` ključa na NULL miče red iz indeksa; retci s NULL ključem nikad se ne pojavljuju u rasponu bez granica; Param s NULL i NaN ključem daje 0 redaka; ponovno otvaranje s promijenjenim vanjskim retkom čita novi ključ; nepostojeći indeks i tablica bacaju na `open()`, ne na konstrukciji; `dropIndex` nakon `open()` ne prekida iteraciju.
  - Join pokriva: duplikate s obje strane, NULL ključ lijevo, desno i s obje strane, praznu lijevu stranu (0 poziva `open()` desne), praznu desnu stranu, desna se otvara i zatvara točno jednom po lijevom retku (brojač), kartezijev produkt bez konjunkata, konkatenaciju širine `wL+wR`, kratki red nakon `ADD COLUMN` daje NULL u desnom dijelu, ponovno otvaranje u tri oblika, `OuterRowRef` jednak trenutnom lijevom retku i `nullptr` nakon iscrpljenja, konjunkt koji daje Unknown i onaj koji daje False odbacuju par, troslojni join `(A ⋈ B) ⋈ C`.
  - **Integracijski dokaz za §8:** `NestedLoopJoin(SeqScan, IndexScan::param)` daje jednak rezultat, uključujući redoslijed, kao `NestedLoopJoin(SeqScan, SeqScan)` s istim `ON` predikatom — i uz NULL ključeve i uz duplikate s obje strane, te nakon brisanja i `UPDATE`-a.
- **Otvoreno / sljedeće:**
  - **Nije pokriveno:** `IndexScan::eq` s ključem krivog tipa kroz sam operator (indeks baca `internal`, ali to nije provjereno kroz `IndexScan`).
  - **Zamka za buduće testove:** `Value::operator==` tretira `NaN != NaN`, pa se retci s NaN ne smiju uspoređivati preko `ScanItem`. Dva testa su zbog toga prvo pala; nije bug u kodu.
  - **Napomena za K3 (planer):** planer **ne smije** slati NULL ključ u `eq` ni u `range`, niti planirati `IS NULL` preko indeksa. `IndexScan` to ne bi srušio (vratio bi 0 redaka), ali za `IS NULL` bi rezultat bio **pogrešan**, jer NULL vrijednosti uopće nisu u indeksu.
  - Slijede **K3** (planer i ispis plana, 9b.1–9b.5) i **K4** (DML/DDL izvršavanje, 9c.1–9c.3).
  - **Preduvjet P0 prije K3** i dalje stoji: `StorageEngine` nema broj živih redaka, a heuristika redoslijeda joina (9b.3) ga treba; planirano je dodati `rowCount(TableId)`.
  - **Mjerni gate „testovi pokrenuti" pao je jednom u ovom koraku, i to kao lažni pozitiv.** Poziv je bio čista git provjera commita K1, u kojoj testovi nemaju smisla, ali izuzeće `samo_git_provjera` nije priznato jer naredba za provjeru `Co-Authored-By` retka sadrži `tail` i `cat -A`, a popis bezopasnih naredbi priznaje samo `echo`, `true`, `false` i `:`. Uzrok je formulacija u promptu orkestratora, ne propust agenta. Kandidat za `/uci`: proširiti popis na read-only ljuskine alate (`cat`, `tail`, `head`, `grep`, `diff`).

---

---

## 2026-12-07 — Faza 9, komad K3 (dio): planer i ispis plana (koraci 9b.1 i 9b.5)

- **Što je napravljeno:**
  - Implementirani su **9b.1** (razdvajanje `WHERE` na konjunkte i dodjela tablicama, uz `Project`) i **9b.5** (ispis plana kao stablo).
  - **Namjerno NIJE implementirano: 9b.2** (odabir pristupa preko indeksa), **9b.3** (heuristika redoslijeda joina) i testovi permutacija iz **9b.4**. U ovom krugu su svi scanovi `Access::Seq`, a redoslijed joina je FROM redoslijed. **Planer dakle nije gotov**; ne čitati ovaj unos kao kraj odjeljka 9b.
  - Nove datoteke: `src/planner/plan.h`, `src/planner/planner.{h,cpp}`, `src/planner/plan_printer.{h,cpp}`, `src/executor/build.{h,cpp}`, `src/executor/select.{h,cpp}`, fixture `tests/fixtures/deps/planner_bad/bad.h`.
  - Izmijenjeno: root `CMakeLists.txt` (4 nova `.cpp` u `lusql_core`), `tests/CMakeLists.txt` (`planner_deps` i selftest; `planner/plan.h` dodan u `-DALLOWED` za `executor_deps` i njegov selftest), `src/common/compare.{h,cpp}` (nova `isIndexableKey`), `src/executor/scan.cpp`.
  - Novi testovi: `tests/unit/planner_test.cpp`, `plan_printer_test.cpp`, `select_test.cpp`, `executor_index_key_guard_test.cpp`, uz pomoćni `planner_test_util.h`.
- **Ključne odluke i zašto:**
  - **Odluke korisnika:**
    1. `Filter` se u ispisu plana piše **gol**, bez predikata: `SeqScan(users) + Filter`. Razlog: `docs/lusql-zahtjevi.md` §14 to navodi kao doslovno očekivani izlaz, a zahtjevi su izvor istine. `IndexScan` predikat **zadržava** (§14, §6).
    2. Višetablični konjunkt iz `WHERE` ispisuje se u joinu zajedno s `ON` uvjetima pod oznakom `on:`, spojen s ` AND `; nema zasebne oznake `where:`. Format prati §6.
    3. DML ispis plana radi se odmah: printer ima preopterećenje `toString(const PlanNode&, const TableSchema&)` za `planTableAccess`, pa će `.plan UPDATE …` raditi kad REPL stigne u fazi 10.
    4. `executor_deps` i njegov selftest dobivaju `planner/plan.h` u `-DALLOWED`, na oba mjesta. Smjer Planner → Executor je dokumentirana arhitektura (CLAUDE.md), a executor izvršava planove. **`planner/planner.h` ostaje executoru zabranjen**, pa gradnja planova ne može iscuriti u executor.
  - **Odluke implementatora:**
    5. Planer gradi **zasebno nepromjenjivo stablo `PlanNode`**, a `executor/build.cpp` ga prevodi u stablo `Operator`. Tako ispis plana i testovi planera ne trebaju ni storage ni podatke.
    6. **Planer ne ovisi o storageu.** Brojeve redaka prima kao `std::span<const std::size_t> rowCounts`; `StorageEngine::rowCount` zove samo `executor::rowCountsOf()` (`src/executor/select.cpp`). Za jednu tablicu planer prihvaća 0 ili 1 element; za n ≥ 2 traži točno n, inače baca `internal`.
    7. `plan.h` slijedi obrazac iz `bound.h`: čvorovi samo na heapu, nekopirljivi, `const` članovi, `kind()` + `as<T>()`, a potrošači `switch` su **bez `default:`** (provjereno grepom po `src/planner/` i `src/executor/build.cpp`, `select.cpp`).
    8. Konstruktori u `plan.h` bacaju `errors::internal("planner: ...")` kao drugu liniju obrane: `IndexEq` s NULL/NaN ključem ili `IndexRange` s NULL/NaN granicom; nesklad pristupa i imena indeksa (`Seq` mora imati prazno ime, `Index*` neprazno); neprazan `consumed` uz pristup koji nije Eq/Range; `nullptr` konjunkt; layout scana koji svoj slot ne stavlja na pomak 0; `JoinPlan` s `nullptr` djetetom ili desnom stranom koja nije `Scan`; `ProjectPlan` s različitim brojem pozicija i imena.
    9. **ON i WHERE čine jedan skup konjunkata** (unutarnji join). Dodjela po skupu slotova S koje konjunkt referencira: |S| = 1 ide u scan tog slota; |S| ≥ 2 u `on` **najnižeg** joina u kojem su svi slotovi iz S već postavljeni; |S| = 0 (konstanta) u rezidual **krajnje lijevog** scana. Invarijanta: svaki konjunkt završava na točno jednom mjestu.
    10. **`Project` se izostavlja kad je mapiranje identitet**, uspoređeno s **konačnom** širinom spojenog reda — dakle i za `SELECT *` nad joinom u FROM redoslijedu, ne samo nad jednom tablicom. Time `.plan SELECT * FROM users WHERE id = 1000` može dati točno redak iz §14.
    11. **`isIndexableKey(const Value&)`** je nova u `src/common/compare.{h,cpp}` (`!isNull && !isnan`) i jedino je mjesto te provjere; koristi je `plan.h` i `scan.cpp`. `scan.cpp` je svoj anonimni `isUnmatchableKey` zamijenio njome 1:1 (`isUnmatchableKey` ≡ `!isIndexableKey`).
    12. **`isUnmatchableKey` je i prije imao samo jedan poziv** — u `IndexScan::open()` za `Mode::Param`. Načini `eq` i `range` oslanjaju se na to da `Index::lookup` i `Index::range` sami vraćaju prazno za NULL i NaN ključ. To nije promijenjeno, ali je sada zaključano testovima (`tests/unit/executor_index_key_guard_test.cpp`).
    13. **Spojne točke za sljedeći krug** su dvije anonimne funkcije u `src/planner/planner.cpp`: `chooseJoinOrder` (zasad FROM redoslijed; `rowCounts` ignorira) i `chooseAccess` (zasad `Seq`; ugovor mu je da pokrivene konjunkte premjesti iz `filter` u `ScanAccess::consumed`). Dodjela konjunkata već radi po stvarnom redoslijedu (`depth[slot]`), pa permutacija iz 9b.3 treba raditi bez izmjene dodjele.
    14. **Ograničenje preneseno iz K2:** NULL se nikad ne upisuje u indeks, pa planer ne smije poslati NULL ni NaN ključ u indeks niti planirati `IS NULL` preko indeksa. Zasad je to zaključano konstruktorima iz točke 8; provedba u `chooseAccess` dolazi u 9b.2.
    15. `planner_deps`: dopušteni su samo `analyzer/bound.h` i `catalog/schema.h`, uz prefikse `planner/`, `common/`, `lusql/`. Selftest `planner_deps_selftest` ima trajni fixture `tests/fixtures/deps/planner_bad/` s točno 3 zabranjena includea.
- **Testovi:**
  - `ctest` 735 → **852**, svih 852 prolazi (+117), build bez upozorenja uz `-Werror`.
  - Pokriveno: ispis plana (`plan_printer_test.cpp`), planer (`planner_test.cpp`), izvršavanje SELECT-a (`select_test.cpp`) i zaštita ključeva indeksa (`executor_index_key_guard_test.cpp`).
  - Dva testa vrijedi istaknuti: `Section6ExampleMatchesRequirementsDocument` ručno gradi plan iz §6 i uspoređuje ispis **doslovno** s primjerom iz zahtjeva, a drugi test obilaskom stabla provjerava invarijantu da svaki konjunkt završi na točno jednom mjestu.
- **Otvoreno / sljedeće:**
  - Preostaju **9b.2** (odabir pristupa), **9b.3** (redoslijed joina) i testovi permutacija iz **9b.4**; zatim K4 (9c).
  - Test `PlannerTest.PlanIsIndependentOfRowCountsInThisRound` bilježi da je redoslijed u ovom krugu FROM redoslijed. **Treba ga izmijeniti ili ukloniti kad stigne 9b.3.**
  - Provedba pravila „bez NULL/NaN ključa u indeksu i bez `IS NULL` preko indeksa" u `chooseAccess` (9b.2).

---

## 2026-12-07 — Faza 9, komad K3 (završetak): odabir indeksa, redoslijed joina i neovisnost o FROM redoslijedu (koraci 9b.2, 9b.3 i 9b.4)

- **Što je napravljeno:**
  - Implementirani su **9b.2** (odabir pristupa preko indeksa), **9b.3** (heuristika redoslijeda joina) i **9b.4** (rezultat ne ovisi o redoslijedu u `FROM/JOIN`). Time je **cijeli odjeljak 9b gotov**.
  - Izmijenjene su samo dvije datoteke u `src/`: `src/planner/planner.cpp` (sva logika 9b.2 i 9b.3) i `src/planner/plan_printer.cpp` (uklonjen nekorišteni `#include <string_view>`). **`plan.h` i ostatak printera nisu dirani**: bili su napravljeni cjeloviti u prethodnom krugu (vidi unos iznad), pa je rez između dva kruga izdržao.
  - Spojne točke najavljene u prethodnom unosu (`chooseJoinOrder`, `chooseAccess`) popunjene su bez promjene dodjele konjunkata.
- **Ključne odluke i zašto:**
  1. **`matchSargable` je jedino mjesto gdje literal smije prema indeksu.** Uvjet je dvostruk: `isIndexableKey(v)` (nije NULL ni NaN) **i** `typeOf(v)` točno jednak tipu stupca. Konstruktori u `plan.h` ostaju druga linija obrane. Zbog toga ovi oblici nikad ne idu na indeks: `= NULL`, `BETWEEN NULL AND x`, NaN literal, `IS [NOT] NULL`, `NOT …`, `OR`, `NOT BETWEEN`, `<>`, stupac-stupac i gol stupac. Time je provedeno ograničenje preneseno iz K2.
  2. **Prepoznaju se dva oblika:** `BoundCompare` s `Eq/Lt/Le/Gt/Ge` (**nikad `Ne`**), gdje se `lit op col` normalizira kroz `flip(op)`; i `BoundBetween` s `negated == false`, koji daje raspon s obje granice uključive.
  3. **Eq ima prednost pred rasponom.** Uzima se prvi Eq-sargable konjunkt čiji stupac ima ikakav indeks, i to prvi indeks po redoslijedu kreiranja bez obzira na vrstu. Kad pobijedi Eq, konjunkti raspona ostaju u rezidualu.
  4. **Raspon traži BTREE.** Svi range-sargable konjunkti na istom stupcu stapaju se u najužu granicu funkcijom `narrow()`, isključivo kroz `compare()`; kod jednakih granica pobjeđuje **isključiva**. `lo > hi` daje prazan raspon, što `BTreeIndex::range` već vraća kao `{}`. **Raspon nikad ne ide na HASH**, jer bi executor pri `open()` bacio internal grešku.
  5. **Od više Eq konjunkata na istom stupcu u `consumed` ide samo prvi**, ostali su rezidual. Rezultat je točan, ispis je samo manje sažet.
  6. **Redoslijed joina je pohlepan i left-deep.** Vanjska tablica ima **najveći** ključ `(hasJoinIndex ? 0 : 1, rowCount)`; svaka sljedeća unutarnja ima **najmanji** ključ `(probe ? 0 : 1, connected ? 0 : 1, rowCount, slot)`. Kod izjednačenja pobjeđuje manji slot, tj. FROM redoslijed.
  7. **`probe`** traži konjunkt `Eq` između dva stupca iz različitih slotova, pri čemu stupac unutarnje tablice ima indeks bilo koje vrste **i** tipovi su jednaki. Provjera tipa je obrana: inače bi indeks bacio grešku zbog ključa krivog tipa.
  8. **`IndexParam`:** `outerPos = layout.position(outerColumn)`, gdje je `layout` **lijevi** layout izračunat prije dodavanja unutarnjeg slota, a ne `single` layout tog scana. Join konjunkt **ostaje** u `JoinPlan::on` (suvišno, ali sigurno, jer `IndexParam` po ugovoru nema `consumed`); jednotablični konjunkti unutarnje tablice ostaju rezidual.
  9. **Jamstvo redoslijeda redaka:** za jednu tablicu indeks i scan daju **isti niz**, jer RID-ovi idu uzlazno u oba slučaja. Uzlazni redoslijed ipak **nastaje različito**: `lookup` ga dobiva iz strukture, jer `insertRid` (`src/index/value_key.h`) radi sortirani umetak (`lower_bound`). `BTreeIndex::range` ga **ne** dobiva iz strukture: RID-ovi se skupljaju po ključevima, pa su poredani po ključu, a tek na kraju eksplicitan `std::sort` (`src/index/btree_index.cpp`) ih vraća u uzlazni redoslijed RID-ova. `PersistentStorage` u fazi 11 mora reproducirati isto jamstvo. Za join se jamči samo **multiskup**, jer stvaranje indeksa može promijeniti koja je tablica vanjska.
  10. **9b.4 nije trebao novi mehanizam:** `OutputColumn::source` je u slot koordinatama, pa `positions[i] = layout.position(output[i].source)` na kraju `planSelect` radi i kad je redoslijed preslagan.
  11. **Tri sitna odstupanja od plana:** `chooseAccess` dobiva `slot` kao parametar (funkcija je anonimna, javno sučelje nepromijenjeno); `slotColumn` traži da tip u `BoundColumn` bude jednak tipu u shemi, a ako nije, konjunkt nije sargable umjesto da se baci internal; za `n == 1` redoslijed je odmah `{0}`, pa se `rowCounts` uopće ne čita.
  12. **Poznato ograničenje heuristike:** `probe` ima prednost pred selektivnim jednotabličnim `Eq`. Primjer: `… JOIN orders o ON o.user_id = u.id WHERE u.id = 3` stavlja `users` unutra kao `IndexParam`, a `u.id = 3` ostaje rezidual. **Mehanizam** (jednotablični konjunkt tablice koja je `IndexParam` ostaje rezidual) pokriva test `JoinOrderTest.SingleTableConjunctOfAnIndexParamTableStaysAsResidualFilter` (`users`/`cities`, uvjeti nad `c.name` i `c.id > 5`); **baš taj oblik s `orders` i `u.id = 3` testom nije pokriven**. Rezultat je **točan**, plan nije optimalan. Ostaje tako jer `docs/lusql-zahtjevi.md` §6 kaže „Bez cost-based optimizera", a PLAN.md 9b.3 propisuje upravo ovu heuristiku.
  13. **Spoznaja iz testova:** `IndexScan` s ključem **krivog tipa** ne vraća tiho prazan rezultat. Tvornica ne baca, ali `open()` baca `internal error: index: key type mismatch: expected INTEGER, got TEXT`. Vrijedi za HASH i BTREE, i bacanje greške je testirano za sva tri načina (`eq`, `param`, granice `range`). Ponovno otvaranje operatora s ispravnim ključem nakon greške testirano je **samo za `param`** (`ParamOuterValueOfWrongTypeThrowsInternalAtOpen`); za `eq` i `range` to nije testirano. Planer takav ključ nikad ne šalje (odluka 1), pa je to obrana u dubinu.
- **Testovi:**
  - `ctest` 852 → **900**; javlja se 100% prolaznost, ali je **8 od 900 označeno Skipped**: HASH varijante raspona (`IdxScan.Range*/Hash`, `NullKeyRowsNeverAppearInUnboundedRange/Hash`) i `RangeOnHashThrowsInternalOnOpenNotOnConstruction/BTree`. Preskakanja su namjerna (raspon nad HASH-om nema smisla, a obrnuti test nema smisla nad BTREE-om), pa je stvarno izvršeno 892 testa. Dodano je 45 testova: `planner_test.cpp` (31 netto), `select_test.cpp` (8), `executor_index_key_guard_test.cpp` (4), `plan_printer_test.cpp` (2).
  - `JoinOrderTest.NoIndexesSmallerTableGoesInsideForEveryFromOrder` zamijenio je zastarjeli `PlannerTest.PlanIsIndependentOfRowCountsInThisRound`, koji je nakon 9b.3 morao pasti (ovo je zatvorena stavka iz prethodnog unosa).
  - `PrinterTest.Section6ExampleEndToEndFromSqlMatchesRequirementsDocument` ide SQL → binder → planer → printer i daje ispis iz §6; raniji test je plan gradio ručno, jer 9b.2 tada nije postojao.
  - Dva testa u `planner_test.cpp` hvataju grešku da je `outerPos` uzet iz `single` layouta: očekuju 4 odnosno 6, a `single` bi dao 2.
- **Otvoreno / sljedeće:**
  - **DOUBLE se ne može testirati kroz SQL**: tokenizer baca `unsupported: decimal literals`, pa su NaN i double raspon provjereni samo ručno građenim bound izrazima, bez izvršnog testa kroz `runSelect`.
  - **Model u C++-u kao treći izvor istine postoji samo za jednu tablicu**; joinovi se uspoređuju samo s indeksima i bez njih, pa bi zajednička greška u `NestedLoopJoin` ostala neotkrivena.
  - `planTableAccess` (UPDATE/DELETE) testiran je **samo na razini plana**; DML executor dolazi u 9c.
  - Slijedi **K4** (DML/DDL izvršavanje, 9c.1–9c.3).

---

## 2026-12-08 — Faza 9, komad K4: DML i DDL izvršavanje (koraci 9c.1, 9c.2 i 9c.3)

- **Što je napravljeno:**
  - Implementirani su **9c.1** (validate-then-apply), **9c.2** (broj promijenjenih redaka) i **9c.3** (DDL). Time je **cijela faza 9 implementacijski gotova**.
  - Nove datoteke: `src/executor/dml.{h,cpp}` (`runInsert`, `runUpdate`, `runDelete`) i `src/engine/ddl.{h,cpp}` (`executeDdl`, `isDdl`). Oba `.cpp` dodana su u `lusql_core` u root `CMakeLists.txt`.
  - Novi testovi: `tests/unit/{storage_doubles.h, pipeline_test_util.h, dml_test.cpp, dml_atomicity_test.cpp, ddl_test.cpp, pipeline_e2e_test.cpp}`; izmijenjen je `tests/CMakeLists.txt`.
- **Odluke korisnika:**
  1. **DDL je u `src/engine/ddl.{h,cpp}`, ne u `src/executor/`. To je svjesno odstupanje od PLAN.md**, koji u strukturi navodi „DML/DDL izvršavanje" pod `executor/`. Razlog: DDL mora mijenjati `Catalog`, pa bi `catalog/catalog.h` morao u `ALLOWED` ctesta `executor_deps`, koji bi tako izgubio upravo ono što dokazuje. Ovako `executor_deps` ostaje mehanički dokaz da executor ne može promijeniti Catalog (u `src/executor/` `catalog/` se uključuje samo kao `catalog/schema.h`). Potkrepa: komentar u `src/engine/ddl.h` poziva se na ugovor uz `StorageEngine::dropIndex`, prema kojem kompenzacija pripada engineu. Ctest `engine_deps` **nije dodan**; dolazi u fazi 10 s konačnim skupom ovisnosti.
  2. **Kompenzacija u fazi APPLY za `INSERT` i `UPDATE`** (D-K4-3): na iznimku se već primijenjeno poništava obrnutim redoslijedom, a zatim se baca izvorna iznimka. Iznimka iz same kompenzacije se guta, i tada je stanje djelomično.
  3. **`StorageEngine::restore` nije dodan** (D-K4-4 odbijen). `DELETE` se stoga **ne može kompenzirati**: dokumentirano ograničenje do statement journala u fazi 11 (komentar u `runDelete`).
- **Odluke implementatora:**
  4. **Validate-then-apply.** `collectMatching` je zajednički za UPDATE i DELETE i samo čita: otvori `buildSource` (list bez Filtera), baci `internal` ako širina reda nije jednaka širini snimke sheme ili ako RID nije uzlazan, sam primijeni rezidual `access.filter` preko `evalConjunction`/`isTrue` i **eksplicitno zove `close()` prije prve izmjene** (uz `CloseGuard` koji zatvara i kad COLLECT baci). Zatvaranje prije APPLY traži ugovor `RowIterator`: tablica se ne smije mijenjati dok iterator živi.
  5. **Halloween je riješen zamrzavanjem skupa RID-ova** prije APPLY. Provjera uzlaznih RID-ova u `collectMatching` onemogućuje da se isti red obradi dvaput.
  6. **UPDATE:** sve desne strane `SET` računaju se nad **starim**, NULL-ovima dopunjenim redom, pa `SET a = b, b = a` zamjenjuje vrijednosti. `newRow` nastaje iz dopunjenog reda, nikad iz spremljenog kratkog. (Da je „dopunjen" red ono što `scan` vraća, a ne ono što je u storageu, ovdje nisam posebno provjeravao; kod samo provjerava da širina odgovara shemi.)
  7. **INSERT:** svi retci se prvo izgrade (izrazi se evaluiraju s praznim redom i praznim `SlotLayout`, pa referenca na stupac daje `internal`), tek onda slijedi upis. `inserted.reserve(n)` radi se **prije** petlje da `push_back` nakon uspješnog upisa ne može baciti; inače bi upisani red ostao izvan popisa za kompenzaciju.
  8. **`coerceToColumn`:** NULL prolazi nepromijenjen; INTEGER u DOUBLE stupcu postaje `double` (iznad 2^53 gubi preciznost, što je u komentaru); svaka druga razlika tipova daje `internal("executor: cannot store T in C column name")`.
  9. **Broj promijenjenih redaka (9c.2):** INSERT vraća broj redaka u `VALUES`; **UPDATE broji svaki red za koji je `WHERE` TRUE, i kad se vrijednost ne mijenja** (kao SQLite i PostgreSQL), a svaki se svejedno upisuje; DELETE vraća broj obrisanih. Kad nema podudaranja, `pending`/`matching` su prazni pa je rezultat 0 i `storage.update`/`remove` se ne zovu.
  10. **DDL obrazac (9c.3):** kopija `Catalog next = catalog` → `next.<mutator>` (druga linija validacije) → `storage.<mutator>` (**točka bez povratka**) → commit `catalog = std::move(next)`. U `ddl.cpp` (redak 18) stoji `static_assert(std::is_copy_constructible_v<Catalog> && std::is_nothrow_move_assignable_v<Catalog>)`; build s njim prolazi.
  11. **Zašto kompenzacija DDL-a nije potrebna u fazi 9:** korak u Catalogu radi se na kopiji i prije storagea, a nakon storagea dolazi samo `noexcept` commit (komentar u `ddl.cpp`, redci 21–24).
  12. **DDL pojedinosti:** `CREATE TABLE` — `nextTableId_` raste samo u kopiji (tako stoji u komentaru; unutrašnjost `Catalog::createTable` nisam čitao). `DROP TABLE` uz `exists == false` je no-op bez poziva storagea. `ALTER ADD COLUMN` i `CREATE INDEX` uspoređuju id snimke s onim u kopiji i bacaju `internal("engine: table X changed between bind and execute")`. `CREATE INDEX` prenosi `def.name` točno kako ga vrati Catalog, jer storage uspoređuje bajtove.
  13. **`DROP INDEX` nije u gramatici** (`docs/GRAMATIKA.md`, redak 326: „`DROP INDEX` nije podržan"; redak 422 ga navodi kao grešku „`INDEX` iza `DROP`"), pa nedostatak `Catalog::dropIndex` ne blokira nijednu naredbu. U `catalog.h` postoji samo `dropIndexesOf`.
  14. **Dokaz da `close()` prethodi prvom pisanju (dopuna nakon ocjene koraka).** Ocjena je našla prazninu: `close()` prije APPLY bio je samo tvrđen, jer dnevnik `CountingStorage` nije imao opažljiv događaj za zatvaranje; da `close()` nikad nije pozvan, nijedan test ne bi pao. `SeqScan::close()` radi `it_.reset()` na `unique_ptr<RowIterator>` (`src/executor/scan.cpp`, retci 30–32), pa se iterator uništava već u `close()` i **destruktor omotanog iteratora je valjan signal**. Zato je `CountingStorage` dobio `Op::IteratorDestroyed`, koji se bilježi u destruktoru `CountingIterator`; svrstan je u **čitanja**, pa `writes()` ostaje točan, a destruktor **ne zove `onCall`**, pa `FailingStorage` ne može baciti iz destruktora. Nova metoda `iteratorsDestroyedBeforeFirstWrite()` traži da broj `IteratorDestroyed` događaja prije prvog pisanja bude **jednak** broju `Scan` događaja prije njega.
      - **Za `IndexScan` dokaz nije izvediv na isti način:** `IndexScan` **nema** `RowIterator`. `open()` kopira RID-ove iz indeksa u `rids_`, a retke čita preko `storage.get()`; zato ondje nema ni `Scan` ni `IteratorDestroyed` događaja, a `close()` (`rids_.clear()`) izvana nije vidljiv. Test za IndexScan tvrdi ono što se može opaziti: `Index > 0`, `Get > 0`, `Scan == 0`, `IteratorDestroyed == 0`, sva čitanja prije pisanja, uz `n > 0` i `writes() > 0`.
- **Testovi:**
  - `ctest` 900 → **959** prolaza (956 nakon prvog kruga + 3 testa dodana nakon ocjene koraka), build bez upozorenja uz `-Werror`. Broj preskočenih ovdje namjerno nije naveden: ranija prijava (8) i kasnije brojanje redaka „Skipped" u `LastTest.log` (17) su različita brojanja i nisu usklađena. (Brojke preuzete iz izvještaja, nisam ih sam pokretao.)
  - `CountingStorage` (`storage_doubles.h`) presreće **svih 12** virtualnih metoda `StorageEngine` **i omotava `RowIterator::next`**; bez omotanog iteratora dokaz „nula čitanja" ne bi vrijedio. Vodi i uređeni dnevnik `(metoda, rid)`, iz kojeg test `EventLogAllReadsPrecedeFirstWriteForUpdateAndDelete` dokazuje da kod UPDATE i DELETE nijedno pisanje ne prethodi zadnjem čitanju; `EventLogCheckerDetectsInterleaving` provjerava da provjera može pasti.
  - **Dokaz da scan prestane živjeti prije prve izmjene** (zatvorena rupa iz ocjene koraka, v. odluku 14): `Atomicity.IteratorIsDestroyedBeforeFirstWriteForSeqScanUpdateAndDelete`, `Atomicity.IndexScanUpdateAndDeleteReadBeforeWritesAndOpenNoStorageIterator` i negativna kontrola `Atomicity.IteratorDestroyedCheckerDetectsWriteWhileIteratorAlive`.
  - **Pozitivna kontrola** postoji u tri oblika (uspješan UPDATE, DELETE i INSERT imaju čitanja > 0 i broj poziva jednak vraćenom broju), plus samotest dvojnika (`StorageDoubles.*`). Bez nje bi i dvojnik koji ne broji „prošao" sve dokaze o nuli.
  - `Compensation.DeleteFailureOnKthRemoveLeavesFirstKMinusOneDeletedIsADocumentedLimitationUntilPhase11` zaključava **ograničenje, ne poželjno ponašanje**. Kad faza 11 uvede journal, **taj se test preokreće (retci vraćeni), ne briše**.
- **Otvoreno / sljedeće:**
  - **`BoundDropTable` nema id** (samo `name` i `exists`, `src/analyzer/bound.h`), pa se razrješava po imenu tek pri izvršavanju. `DROP TABLE` bindan prije sekvence `DROP` + `CREATE` iste tablice obrisao bi **novu** tablicu; ostale DDL naredbe to hvataju usporedbom id-a. Arhitektura to sprječava jer `Engine::execute` ne smije keširati planove (PLAN.md 8.6), ali **stavku razmotriti u fazi 10**, gdje `Engine` nastaje.
  - **Zadatak za fazu 11 (DDL kompenzacija):** kad se iza storagea pojavi pogrešiv zapis cataloga (`tmp` → `fsync` → `rename`), treba za `CREATE INDEX` kompenzacija `storage.dropIndex`, za `CREATE TABLE` `storage.dropTable`, dok `ADD COLUMN` i `DROP TABLE` nisu kompenzabilni pa trebaju journal. **Isti journal zatvara i nekompenzabilni DELETE i slučaj kad kompenzacija INSERT-a ili UPDATE-a sama baci.**
  - **Dokaz „nema keša planova" je na razini komponenti**, ne kroz `Engine::execute`; pravi dokaz dolazi u fazi 10. Isto vrijedi za end-to-end dokaz „nula čitanja".
  - **Mutacijski dokaz nije napravljen.** Nitko nije privremeno uklonio `close()` iz `collectMatching` da vidi crveni test; da provjera može pasti dokazuje **samo negativna kontrola na dvojniku** (`IteratorDestroyedCheckerDetectsWriteWhileIteratorAlive`). Svjesno ograničenje: mutacija `src/` obara eval gateove, pa se takav dokaz ne radi na ovaj način.

## 2026-12-09 — Popravak eval gateova (nije korak plana)
- **Povod:** analiza 186 eval zapisa (skill `/uci`) nije našla nijednu lekciju iznad praga za subagente, pa memorije agenata ostaju prazne. Umjesto toga našla je tri lažna pozitiva u samim gateovima. Gate koji lažno pada troši pažnju i uči orkestratora da ignorira nalaze, pa su popravljeni. Ovo je popravak alata (`.claude/tools/eval_report.py`, `.claude/hooks/eval_capture.py`, `CLAUDE.md`), ne korak iz PLAN.md.
- **Što je napravljeno:**
  1. **`samo_git_provjera` je lažno padala na čistim git provjerama commita** (gate „test-agent nije pokrenuo nijedan test"), iz tri uzroka:
     - `_git_cita` je kao podnaredbu uzimala prvi argument bez `-`, pa je kod `git -C "<putanja>" show` to bila vrijednost opcije `-C`. Uz to je `dio.split()` rezao po razmacima, a putanja projekta ih sadrži. Sada se koristi `shlex.split`, a `_git_podnaredba` preskače globalne opcije (`-C`, `-c`, `--git-dir`, `--work-tree`, `--namespace`, `--exec-path`, `--no-pager`, `-p`/`--paginate` i još nekoliko bez argumenta). Nepoznata zastavica prije podnaredbe znači bez izuzeća.
     - `git grep` čita, ali nije bio u `_GIT_READ`. Dodan je.
     - Cijev u filtar (`git log … | tail -n 1`) davala je ne-git segment. Uveden je `_FILTAR_RE`.
     - **Ispravak ranije pretpostavke:** `cd "<putanja>" && git …` nije obarao izuzeće, jer se segmenti koji počinju s `cd` već preskaču. Obarala ga je supstitucija naredbe (`$(…)`) ili cijev u ne-git alat.
  2. **Allowlist filtara je namjerno uzak: `cat`, `head`, `tail`, `wc`, `cut`, `tr`, `grep`.** Prva verzija popravka dopustila je i `sed`, `awk` i `sort`, čime je otvorena regresija: `sed -ni … f.txt`, `sed -Ei`, `sort -ofile`, `sort -ro file` i `sed 's/…/w out'` pišu u datoteku, a gate ih je proglašavao čistom git provjerom. Naknadno je izbačen i `uniq`, jer `uniq - out.txt` piše preko drugog pozicijskog argumenta. Na popisu su samo naredbe koje nemaju način pisanja u datoteku osim preusmjeravanja, koje i dalje hvata `_SEGMENT_PISE_RE`.
     - **Odluka:** ne pokušavati dopustiti `sed`/`awk`/`sort` uz „pametniji" regex za zabranjene oblike. Spojene zastavice, dugi oblici, `w` u sed skripti i `awk` s `print > "f"` čine to utrkom koja se gubi, a jedan propušten oblik znači gate koji tiho propušta pisanje. Cijena izbacivanja je nikakva: lažni padovi zbog kojih je popis uveden bili su `git -C`, `git grep` i `| tail -n 1`.
  3. **Gate „područje" je lažno padao na `2>` i na `build/`.** Token preusmjeravanja završavao je u `files_written` kao datoteka `…/lusql/2>` (hook sada ne uzima tokene s `<`/`>` kao meta). Svjež build direktorij (`build/verify`) padao je kao izlazak iz područja, iako CLAUDE.md propisuje da ostali build direktoriji idu pod gitignorirani `build/`. Izuzeće je usidreno (`BUILD_DIR_RE = ^build(?:/|$)`), pa `build.py` i `rebuild/x.cpp` i dalje padaju pod gate.
  4. **`test_filtered` se nije prenosio.** Uzrok nije bio u hooku (on ispravno prepoznaje `-R`/`--gtest_filter` i iza cijevi) nego u `spoji()` u `eval_report.py`, čiji popis ključeva nije prenosio to polje, pa je gate „testovi zeleni" brojeve filtriranog pokretanja uzimao kao puni suite. Polje je dodano u popis. **Posljedica:** šest runova koji su prije pokazivali ✓ „testovi zeleni" sada pokazuju „filtrirano pokretanje, puni suite nije mjeren". To nije ublažavanje gatea nego ispravak prejake tvrdnje: izvještaj je iskreniji nego prije.
  5. **Novo pravilo u CLAUDE.md:** mehaničke ctestove ovisnosti (`*_deps`, `*_deps_selftest`) i fixture pod `tests/fixtures/deps/` uvijek postavlja test-agent. Povod: u koraku 9b.1 orkestrator je to naložio engine-agentu, što je oborilo gate „područje". Gate je bio u pravu, a nalog pogrešan. Razmatrano je i širenje `areas.json`, pa odbačeno: trajno popuštanje provjere za sve implementatore zbog jedne pogreške u nalogu zamijenilo bi mehanički dokaz pogodnošću.
- **Ključne odluke i zašto:**
  - **Prijedlog 3.2 je svjesno odbijen** (ne-test agentima postaviti gate „testovi zeleni" na `None`, jer je kod njih jedan crveni test ponekad dogovoren, npr. implementator ostavlja test-agentu da prilagodi zastarjeli test). Razlozi: nijedan od tri preostala pada nije lažan (brojevi su iz punog `ctest`-a); hook ne bilježi trag „dogovora", pa se determinističkim sredstvima dogovoreni pad ne razlikuje od razbijenog suitea; tu nijansu ionako procjenjuje LLM sudac (`eval-agent`), koji je u koracima 9b.1 i 9b.2 dao 100 % unatoč crvenom gateu.
- **Testovi:** `.claude/hooks/tests/test_gate_izuzeca.py` ima 130 testova (bilo 82, dodano 48), svi prolaze; `test_bash_targets.py` 12, svi prolaze. Pali gateovi nad istim skupom zapisa (191 ključ `(agent_id, segment)`): 25 → 21 (stara verzija 25 palih u 19 runova, nova 21 u 15). Prestala su padati točno četiri, sva s popisa lažnih pozitiva, i nijedan drugi: `a3e9b547e8d7aba3f` (segment 25, „testovi pokrenuti"), `ac5f893b7175cf677` (segment 30, „testovi zeleni"), `a957204aaf8e12096` (segment 33, „testovi pokrenuti") i `a5ccedecf08b28f12` (segment 33, „područje: build/verify"). Brojka ovisi o trenutku mjerenja, jer hook bilježi i rad samih provjera: run `ac2fec9ecf4322568` (test-agent, 2026-12-09) napravio je privremenu kopiju u `.claude/tools/` i ispravno pada na gateu „područje" i sa starom i s novom verzijom, a ranije mjerenje „24 → 20" nastalo je prije tog runa. Samotest hooka nad svih 20 fixturea daje exit 0 i prazan stdout.
- **Otvoreno / sljedeće:**
  - **Poznato ograničenje: pad unutar filtriranog pokretanja više nije vidljiv na gateu.** Run `ac5f893b7175cf677` imao je stvaran pad u filtriranom pokretanju („22 prošlo, 1 palo"); novi gate ga prikazuje kao `None` („filtrirano pokretanje, puni suite nije mjeren"). To je svjesna posljedica ispravka iz točke 4 (gate ne smije brojeve filtriranog podskupa uzimati kao puni suite), uz koju i dalje stoji da je to ispravak prejake tvrdnje, a ne ublažavanje. Nijansa: pad u filtriranom pokretanju ne hvata deterministički gate, nego ga i dalje vide LLM sudac (`eval-agent`) i izvještaj samog agenta.
  - **Meta preusmjeravanja stderr-a (`cmd 2> datoteka`) i dalje se ne bilježi** kao pisanje: lookbehind u `BASH_WRITE_RES` isključuje `2>` i `&>`. Zatečeno ograničenje, dokumentirano testom „poznato ograničenje: meta `2>` se ne bilježi". Nije prošireno jer bi `… 2> build.log` u korijenu repoa odmah proizveo nove lažne padove.

## 2026-12-09 — Faza 10, komad K1: Engine fasada i Result (koraci 10.1 i 10.2)
- **Što je napravljeno:**
  - Nove datoteke: `include/lusql/result.h`, `include/lusql/engine.h`, `src/engine/engine.cpp` (dodana u popis `lusql_core` u root `CMakeLists.txt`, odmah iza `src/engine/ddl.cpp`). Izmijenjeni: `src/analyzer/bound.h`, `src/analyzer/binder.cpp`, `src/engine/ddl.cpp`, `src/engine/ddl.h`.
  - Testovi (test-agent): `tests/unit/engine_test_util.h`, `engine_test.cpp`, `engine_errors_test.cpp`, `engine_no_cache_test.cpp`, `engine_explain_test.cpp`, `engine_meta_test.cpp`; dopunjen `binder_ddl_test.cpp`; izmijenjen `tests/CMakeLists.txt`; fixturei `tests/fixtures/deps/engine_bad/bad.h` i `tests/fixtures/deps/public_api_bad/bad.h`; `tests/public_api/check.cpp`.
  - Javni API (`include/lusql/engine.h`): `Engine::inMemory()`, `explicit Engine(std::unique_ptr<StorageEngine>)`, `Result execute(std::string_view sql, SourcePos origin = {})`, `OrError<std::string> explain(std::string_view sql, SourcePos origin = {})`, `std::vector<std::string> tables() const`, `OrError<TableInfo> describe(std::string_view table) const`, `const Catalog& catalog() const noexcept`; uz to slobodna funkcija `splitStatements(std::string_view sql, SourcePos origin = {})` → `std::vector<StatementText>`, te tipovi `ColumnInfo`, `IndexInfo`, `TableInfo`, `StatementText`.
  - Javni API (`include/lusql/result.h`): `using Result = std::variant<RowSet, Affected, Ok, Error>`, `template <class T> using OrError = std::variant<T, Error>`, `ResultColumn{name, type}`.
- **Odluke korisnika** (sve četiri eksplicitno odobrene):
  1. **`const Catalog& catalog() const noexcept`** umjesto `Catalog&` iz PLAN.md 10.1. Razlog: mutabilni Catalog omogućio bi DDL mimo storagea i desinkronizaciju cataloga i storagea, zaobilazeći atomarni obrazac iz `ddl.cpp`. **Svjesno odstupanje od PLAN.md.**
  2. **`explain` vraća `OrError<std::string>`** umjesto `std::string` iz PLAN.md 10.1, da ugovor bude isti kao kod `execute` (greška se vraća, ne baca).
  3. **`TableId id` dodan u `BoundDropTable`** (`kInvalidTableId` za `IF EXISTS` no-op). Time se **zatvara otvorena stavka iz unosa faze 9, komad K4** (`BoundDropTable` nije imao id, pa bi `DROP TABLE` bindan prije sekvence DROP+CREATE obrisao novu tablicu). `dropTable` u `ddl.cpp` sada zove `requireSameTable(next, s.name, s.id)` prije `next.dropTable`. Obrana je dvostruka: arhitektonska (Engine ne kešira planove) i na razini komponenti (provjera id-a).
  4. **`Engine::persistent()` nije dodan u fazi 10.** `--db <dir>` (korak 10.6, ui-agent) ispisat će jasnu grešku i izaći s kodom != 0. U `engine.h` stoji samo komentar gdje ta tvornica dolazi u fazi 11.
- **Odluke implementatora:**
  - **Engine je u javnom API-ju, s pimplom.** `engine.h` uključuje samo `lusql/result.h` i std; `Catalog` i `StorageEngine` su forward deklarirani, a `Engine::Impl` drži storage i Catalog. Razlog: `lusql_core` izlaže `include/` kao PUBLIC, a `src/` kao PRIVATE, pa CLI i budući web UI ne mogu uključiti parser, binder ni catalog. Pravilo §10 („REPL ne sadrži logiku") time provodi kompajler, a ne disciplina.
  - **`Result` je `std::variant`, a ne struct s tagom:** struct s tagom dopušta nekonzistentna stanja, dok `std::visit` ne prevede ako alternativa nedostaje. `RowSet` nosi i tipove stupaca (`ResultColumn{name, type}`), što formatteru daje poravnanje po tipu stupca (NULL nema tip) i služi JSON-u u fazi 12. Imena stupaca se mogu ponavljati (`SELECT name, name`), pa stupci u JSON-u moraju biti niz, ne objekt.
  - **`execute` izvršava točno jednu naredbu**, uz opcionalni `;`. Više naredbi ili prazan ulaz daju parse grešku prije izvršavanja ijedne. Dijeljenje skripte radi pozivatelj kroz `splitStatements` (omot oko `parseScript`, `engine.cpp`); `origin` daje apsolutne pozicije grešaka u datoteci.
  - **`execute` i `explain` nisu `noexcept`, ali sve pretvaraju u `Error`.** Ugovor u headeru: ne bacaju, osim `bad_alloc` pri gradnji samog rezultata greške; uz `noexcept` bi to bio `terminate`. Lanac catch blokova (`currentError()` u `engine.cpp`): `LusqlError` → `Error{kind, what, pos}`; `std::bad_alloc` → `"internal error: out of memory"`; `std::exception` → `"internal error: unexpected exception: <what>"`; `catch (...)` → `"internal error: unknown exception"`. Tekstovi nastaju kroz `errors::`, kako traži §12.
  - **Preslikavanje na postojeći `ErrorKind` je 1:1, bez novih vrsta:** `toError` u `engine.cpp` samo prenosi `kind` iz `LusqlError`. Primjeri vrsta koje traži §12: `Parse` (`pos` uvijek postavljen), `UnknownTable`, `UnknownColumn`, `AmbiguousColumn`, `TableExists`, `DuplicateColumn`, `UnknownType`, `TypeMismatch`, `ValueCount`, `Unsupported`. Popis nije potpun: `error.h` ima još `IndexExists`, `DuplicateAlias`, `Corrupt` i `Internal`; Engine sam stvara `Internal` (out of memory, moved-from, zastarjeli DROP). `Error::message` nema prefiks `error: ` — dodaje ga formatter (korak 10.3), kako stoji u `result.h`.
  - **Pomaknuti (moved-from) Engine:** `execute`, `explain` i `describe` vraćaju `Error{Internal, "internal error: engine: moved-from Engine"}`; `tables()` vraća prazno; `catalog()` ima preduvjet „Engine nije pomaknut", zapisan u headeru.
  - **`explain` nad INSERT i DDL** daje `Unsupported` grešku, npr. `"unsupported: plan for INSERT"`, bez `pos` (poruka se sastavlja iz `"plan for "` + naziv naredbe; komentar u headeru navodi isti primjer).
  - **Metapodaci za meta-naredbe** (`.tables`, `.schema`): `tables()` (sortirano neovisno o velikim i malim slovima) i `describe()` (traženje neovisno o velikim i malim slovima) uz `ColumnInfo`, `IndexInfo` (`kind` je `"HASH"` ili `"BTREE"`), `TableInfo`. Isto služi fazi 12 (`GET /tables`, `GET /schema`).
  - **Nema keša planova:** Engine između poziva čuva samo Catalog i storage; javni API nema tip koji nosi bound naredbu ili plan (nema „prepared statement"). Ugovor je zapisan u headeru (PLAN 8.6).
  - **Nalaz: plan printer je već ispravan** (`engine_explain_test.cpp` očekuje te točne nizove; `plan_printer.cpp` nije mijenjan). `explain` daje `"IndexScan(users, idx_users_id, id = 1000)\n"` i `"SeqScan(users) + Filter\n"` bez izmjene `src/planner/plan_printer.cpp`. Ispis završava s `\n`, pa formatter ne smije dodati još jedan prazan redak.
- **Testovi:**
  - `ctest` **959 → 1064 prolaza, 0 palih, 8 preskočenih** (`Kinds/IdxScan.*`, ista brojka kao prije); build bez upozorenja uz `-Werror`. (Brojku 1064 i build je orkestrator provjerio izravnim pokretanjem punog `ctest`-a; 1061 je bila međubrojka prije tri testa zaključavanja zapažanja.)
  - `ctest` 959 → 1064 znači 105 novih ctest stavki; od toga je 5 ctestova — `engine_deps`, `engine_deps_selftest`, `public_api_deps`, `public_api_deps_selftest` i `public_api_check`, a ostalo (razlika 105 − 5 = 100) su GoogleTest testovi; podjela po datotekama nije provjerena. Svih pet je registrirano u `tests/CMakeLists.txt` (provjereno grepom za `engine_deps` i `public_api`).
  - **`engine_deps`** je konačan skup ovisnosti `src/engine/`, koji je u fazi 9 namjerno odgođen za fazu 10. Zabranjeni ostaju `index/`, unutrašnjost executora (`operator.h`, `operators.h`, `scan.h`, `eval.h`, `build.h`), `planner/slot_layout.h`, `analyzer/scope.h`, `bound_printer.h`, `sql/tokenizer.h`, `sql/token.h`, `cli/` i `ui/`. Faza 11 će svjesno dodati `storage/persistent_storage.h`.
  - **`public_api_deps` + `public_api_check` (novo):** prvi mehanički zabranjuje include iz `src/` u `include/lusql/`; drugi je kompilacijski dokaz — `tests/public_api/check.cpp` linka `lusql::core` bez `src/` u include pathu i uključuje samo `<lusql/engine.h>`. Oba `*_selftest` fixturea imaju po 3 zabranjena includea, po uzoru na `executor_deps_selftest`.
  - **E-X1 je prvi end-to-end dokaz plan printera** (planer sam bira indeks pa ga ispiše); dosad je `plan_printer_test.cpp` sastavljao `ScanAccess` ručno.
  - **E-N5** (zastarjeli bound DROP) testira se kroz `Binder` + `engine::executeDdl`, ne kroz `Engine`: daje `Internal` s porukom `"internal error: engine: table t changed between bind and execute"`, a nova tablica ostaje u Catalogu i storageu s podacima.
  - Nula pristupa storageu kod neuspjele naredbe provjerava se preko `CountingStorage` (svi brojači 0, uključujući `rowCount`). `explain` storage dira samo preko `rowCount`, i to samo kod joina.
  - **Zapažanja o ponašanju (nisu bugovi), sva tri zaključana testom:**
    - `execute(";")` daje `Parse` s porukom `"parse error at line 1, column 1: unexpected ';'"`, a ne „unexpected end of input" — `EngineParse.LoneSemicolonIsUnexpectedTokenNotEndOfInput`.
    - Decimalni literali: `INSERT INTO m VALUES (1.5)` daje `Unsupported`, poruka počinje s `"unsupported at line 1, column "` i sadrži `"decimal literals"`, `pos` je postavljen, tablica ostaje prazna — `EngineParse.DecimalLiteralIsUnsupported`. Posljedica: DOUBLE se zasad može upisati samo kao NULL (zaključak iz izvještaja test-agenta).
    - `explain` troje-tabličnog joina ne slijedi redoslijed upita: upit navodi users, cities, orders, a vanjski join je `u.city_id = c.id`, unutarnji `o.user_id = u.id` i sadrži `IndexScan(users, idx_users_id, id = o.user_id)` — `EngineExplain.ThreeTableJoinIsReorderedRelativeToQueryOrder`; doslovan ispis pinira postojeći `ThreeTableJoinTree`.
    - Prazan string i string samo s komentarom daju `"unexpected end of input"` (zaključano u `tests/unit/engine_errors_test.cpp`, retci 137 i 148).
- **Otvoreno / sljedeće:**
  - **Nalaz ocjene koraka (eval-agent, prolazi, 15/16):** `EngineExplainNoAccess.TouchesNeitherRowsNorIndexesNorCatalog` (`tests/unit/engine_explain_test.cpp`) tvrdi nulte brojače `Scan/Next/Get/Index` **bez pozitivne kontrole**: da se ti brojači nikad ne povećavaju, test bi svejedno prošao. Jedina kontrola bila je `Op::Insert == 1` u `engine_meta_test.cpp`. **Riješeno u istom koraku (test-agent):**
    - U `EngineExplainNoAccess.TouchesNeitherRowsNorIndexesNorCatalog` nad **istim** `CountedEngine`, prije tvrdnji o nuli, dodane su pozitivne kontrole: SELECT bez indeksa daje `Scan > 0` i `Next > 0`, SELECT preko indeksa (`id = 1000`) daje `Index > 0` i `Get > 0`, UPDATE daje `writes() > 0`. Uz njih stoji komentar zašto postoje i da ih se ne briše.
    - Ista slabost zatvorena je u `tests/unit/engine_errors_test.cpp`, `EngineNoStorageAccess.EverySemanticErrorLeavesAllCountersAtZero`: prije petlje s lošim naredbama isti dvojnik uspješnim naredbama prebroji `Scan`, `Next`, `RowCount` (join), `Index`, `Get`, `Insert` i `Remove`.
    - **Smisao:** tvrdnja „nula poziva storageu" ne znači ništa bez dokaza da isti dvojnik uopće broji. To je isti obrazac koji je faza 9 uvela za `CountingStorage` (pozitivna kontrola uz dokaze o nuli).
  - **Koraci 10.3–10.6 (ui-agent):** formatter, REPL, script mode, `--db`. Otvoreno pitanje za ui-agenta: treba li script mode izvršiti zadnju naredbu bez završnog `;` (`terminated = false`); preporuka je da je izvrši.
  - **Koraci 10.7–10.8 (test-agent):** golden testovi i `tests/golden/fixture.sql` iz §14.
  - **`RowSet` je potpuno materijaliziran** (komentar u `result.h`): kursor ili streaming je pitanje za fazu 11 ili 13.
  - **`executeScript` nije dodan** — razmotriti u fazi 12.
  - **DELETE i dalje nije kompenzabilan** do statement journala u fazi 11 (prijenos iz faze 9; stoji i u komentaru `engine.h`).
  - **Negativni dokaz mutacijom `src/` nije rađen** (obara eval gateove). Da `*_deps` provjere mogu pasti dokazuju `*_deps_selftest` fixturei, ali nije izravno pokazano da bi E-N5 pao bez provjere id-a u `ddl.cpp`.
  - **Napomena o procesu / alatu:** engine-agent je prvu izmjenu `src/engine/ddl.cpp` napravio python skriptom kroz Bash umjesto alatom Edit, čime je zaobišao hook `format_cpp.py`; sam je to prijavio, datoteku je naknadno uredio alatom Edit, a `clang-format --dry-run -Werror` je nad njom čist (provjerio test-agent). Deterministički eval gate „pisanje alatima" to nije uhvatio — zapažanje o alatu (nije otvoren popravak).

## 2026-12-09 — Faza 10, komad K2: formatter, REPL, script mode, `--db` i golden testovi (koraci 10.3, 10.4, 10.5, 10.6, 10.7 i 10.8)
- **Što je napravljeno:** time je **cijela faza 10 implementacijski gotova**.
  - Nove datoteke: `src/cli/format.{h,cpp}` (formatter), `src/cli/repl.{h,cpp}` (REPL i script mode). Izmijenjeni: `src/cli/main.cpp`, root `CMakeLists.txt`.
  - Testovi (test-agent): `tests/unit/cli_format_test.cpp` (18 testova), `tests/unit/cli_repl_test.cpp` (38), `tests/cli_exit_codes.sh` (ctest `cli_exit_codes`, 14 provjera), izmijenjen `tests/CMakeLists.txt` i **10 golden parova** u `tests/golden/`: `fixture`, `errors_all_kinds`, `edge_empty_table`, `edge_all_null_column`, `edge_large_values`, `edge_not_equal_excludes_null`, `edge_no_match_update_delete`, `edge_deleted_row_gone`, `edge_failed_statement_changes_nothing`, `edge_delete_middle_stable_rid`.
- **Odluke implementatora (ui-agent):**
  - **Nova statička biblioteka `lusql_cli` (`lusql::cli`)** s `format.cpp` i `repl.cpp`: PUBLIC include `src/`, PUBLIC link na `lusql::core`, PRIVATE `lusql::warnings`. Cilj `lusql` linka `lusql::cli`, a `lusql_tests` također, pa su formatter i REPL unit-testabilni, a `lusql_core` ostaje bez CLI logike.
  - **Oblik tablice:** stupci odvojeni s ` | `, separator `-+-`, bez vanjskog okvira. INTEGER i DOUBLE desno, TEXT i BOOLEAN lijevo (zato `RowSet` nosi `Type`). Širina je `max(zaglavlje, vrijednosti)` u **UTF-8 znakovima**, ne bajtovima (širina prikaza za CJK/emoji se ne računa). **Završni razmaci svakog retka se brišu**, da u golden datotekama nema nevidljivih razlika.
  - NULL se ispisuje kao `NULL`; vrijednosti idu kroz postojeći `toString(Value)` (DOUBLE je `2.0`, BOOLEAN `TRUE`/`FALSE`). Red kraći od zaglavlja (nakon `ADD COLUMN`) dopunjava se s `NULL`.
  - **Prazan rezultat ipak ispisuje zaglavlje i separator**, pa `(0 rows)`, da korisnik vidi koje je stupce upit vraćao.
  - `\n`, `\r` i `\t` u vrijednostima ispisuju se kao **doslovne sekvence**, pa jedan redak rezultata uvijek ostaje jedan redak ispisa. Sam backslash se ne escapea.
  - Poruke: `(1 row)` / `(N rows)` / `(0 rows)`; `1 row affected` / `N rows affected`; DDL `OK`; greška `error: <poruka>` (prefiks `error: ` dodaje **formatter**, jer ga `Error::message` nema).
  - **Sav izlaz, uključujući `error: …`, ide na stdout**, pa je redoslijed stabilan bez obzira na buffering. Na stderr idu samo pogreške pokretanja (`--db`, nepostojeća datoteka, krivi argumenti).
  - **Izlazni kodovi:** 0 kad skripta ili REPL prođe, **i kad pojedine naredbe završe greškom** (greške su dio izlaza, a golden runner ionako ignorira kod); 1 za nepostojeću datoteku i za `--db`; 2 za krive argumente; `-h`/`--help` ispisuje usage i vraća 0.
  - **Prompti (`lusql> `, `   ...> `) ispisuju se samo kad je stdin terminal (`isatty`)**, pa je izlaz kroz pipe čist i deterministički; parametar `prompts` u `runRepl` to čini testabilnim. Banner se ispisuje uvijek, ali **samo u REPL-u**, ne u script modu.
  - **Script mode i REPL dijele `runOne`**, nema druge putanje izvršavanja (§10). Script mode izvršava i zadnju naredbu bez `;`, a pozicije grešaka su **apsolutne u datoteci** (`st.start` se prosljeđuje kao `origin`). Script mode **ne zna za meta-naredbe**: `.tables` u `.sql` datoteci daje parse error.
  - **Meta-naredbe** se prepoznaju samo kad je buffer prazan i redak počinje s `.`; ne trebaju `;`. `.tables` → jedno ime po retku, bez tablica `(no tables)`. `.schema <t>` → `TABLE t`, stupci uvučeni s dva razmaka (`  ime TIP`), pa `INDEX <ime> <HASH|BTREE> ON t (<stupac>)`. `.plan <sql>` → ispis iz `explain()` bez dodatnog praznog retka. Nepoznata naredba → `error: unknown command: .foo (try .help)`; krivi broj argumenata → `error: usage: .schema <table>` / `error: usage: .plan <sql>`.
  - Prazan redak i komentar se ignoriraju; EOF usred naredbe izvršava ostatak; `.exit` prekida odmah.
  - **`--db <dir>` (korak 10.6):** argument se parsira i validira, ali ispisuje `error: --db <dir>: persistent storage is not available yet (arrives in phase 11)` na stderr i izlazi s kodom 1. Tvornica `Engine::persistent()` ne postoji i ne zove se. **Odluka korisnika:** ne koristiti tiho `InMemoryStorage`, jer bi korisnik pomislio da ima trajnost.
- **Testovi:**
  - `ctest` **1064 → 1121 prolaza, 0 palih, 8 preskočenih** (`Kinds/IdxScan.*`). Build bez upozorenja uz `-Werror`. Brojke je izravnim pokretanjem provjerio izvjestitelj komada.
  - Golden infrastruktura postoji od faze 1 i nije mijenjana; faza 10 ju je **prvi put popunila** (prije toga nije bilo golden testova).
  - **`fixture.sql` / `fixture.out` pokriva fixture i svih 10 upita iz tablice §14** (bez `.plan` redaka: oni su meta-naredbe i ne rade u script modu, pa su pokriveni unit testovima REPL-a). Izvjestitelj je `fixture.out` pročitao u cijelosti i usporedio s tablicom §14: poklapa se u svakom retku (`age <> 30` daje samo Cy, dvosmislen `name` daje `error: ambiguous column: name`, `age >= 30` preko BTREE daje Ada/Cy/Zoe, `UPDATE users SET age = 'x'` daje grešku tipa dok red 1 zadržava `age 30`).
  - `errors_all_kinds` zaključava **sve vrste grešaka iz §12** sa zasebnim porukama i pozicijama. Ostalih 8 golden datoteka pokriva rubne slučajeve iz §13.
  - `.plan` ispisi iz §14 (`IndexScan(users, idx_users_id, id = 1000)` i `SeqScan(users) + Filter`) pokriveni su u `cli_repl_test.cpp`.
  - `CliScript.SameOutputAsReplForTheSameStatements` zaključava da script mode i REPL daju **isti izlaz** za iste naredbe, mehanički dokaz tvrdnje iz §10.
  - **Napomene o pokrivenosti (test-agent):**
    - **§13 „naredba pukne na pola" golden ne može izravno izazvati**, jer SQL nema aritmetike pa naredba ne može pasti usred faze primjene. Golden zato koristi greške tipa i broja vrijednosti na kasnijem retku višeretčanog `INSERT`-a i na `UPDATE`-u; pravu atomičnost pokrivaju postojeći `Atomicity.*` i `InMemoryStorageTest.Failed*` testovi.
    - **Golden zaključava da se RID-ovi ne recikliraju** (`edge_deleted_row_gone`: nakon brisanja novi red ide na kraj, redoslijed 1, 3, 2). U skladu s CLAUDE.md („retci se nikad ne pomiču"); ako faza 11 to promijeni, `.out` će pasti, i to je namjerno.
    - Nepokriveno: interaktivni prompt kroz **stvarni TTY** (testiran samo preko parametra `prompts`).
- **Otvoreno / sljedeće:**
  - **Faza 10 je gotova**; slijedi faza 11 (trajna pohrana), koja će implementirati `Engine::persistent()` i učiniti `--db` funkcionalnim.
  - Ograničenja koja su golden testovi usput dokumentirali, a tiču se enginea, ne CLI-ja: **decimalni literali** (`2.5`) daju `unsupported: decimal literals`, pa golden scenariji za DOUBLE koriste cijele brojeve; **izrazi u select listi** (`SELECT 1 FROM t`) su nepodržani; sintaksa indeksa je `CREATE INDEX i ON t (c) USING BTREE` (oblik s `USING` ispred `(c)` je parse error).
  - U REPL-u se pozicije grešaka nakon neterminiranog ostatka računaju **od početka buffera**, ne od početka sesije.
  - **Zapažanja o procesu / alatu (ponovila su se):** ui-agent je datoteke u `src/cli/` i izmjenu `CMakeLists.txt` napisao **shell heredocom**, zaobišavši hook `clang-format`, pa ga je ručno pokrenuo; sam je to prijavio, a `clang-format --dry-run -Werror` je čist. Isti obrazac bio je u komadu K1 kod engine-agenta (python skripta kroz Bash): **dva agenta zaredom, dva različita oblika zaobilaženja.**
  - **Dva lažna pozitiva u gateovima** otkrivena u istom izvještaju: (1) gate „područje" prijavio je ui-agentu izlazak iz područja za `src/cli`, iako `src/cli/` **jest** u njegovom području u `.claude/evals/areas.json`; uzrok je **provjeren u kodu (eval-agent)**: `.claude/tools/eval_report.py:298` uspoređuje `f == a or f.startswith(a)`, gdje je `a` vrijednost iz `areas.json`, dakle `"src/cli/"` sa završnom kosom crte, a `rel()` (oko retka 135) vraća `"src/cli"` **bez** kose crte kad je zabilježena putanja sam direktorij; prefiks se ne poklapa pa gate lažno prijavi izlazak iz područja. Ispravak je jednostavan: usporediti `f + "/"` s prefiksom ili normalizirati `a`; (2) gate „bez regeneracije goldena" pao je test-agentu, iako je **generiranje `.out` datoteka upravo zadatak koraka 10.7**. Procjena eval-agenta: **nije vrijedan složenog izuzeća**, jer bi uvjet morao biti „u istom runu nastaju nove `.sql` datoteke", a situacija je rijetka (golden se uvodi jednom); prihvatljivo je da orkestrator takav slučaj razluči ručno uz napomenu u LOG-u, što je ovdje i napravljeno. Prvi je kandidat za popravak alata, izvan koraka PLAN.md.
  - **Ishod ocjene koraka (eval-agent):** ui-agent 10/10 (100 %), test-agent 12/12 (100 %), oba prolaze. Eval-agent je potvrdio da `src/cli/repl.cpp` ne parsira SQL, ne bira plan i ne dira podatke (sve ide kroz `Engine::execute`/`explain`/`describe`/`tables`) te da u `src/cli/` nema izvora nedeterminizma (nema `locale`, `setprecision` ni neuređenih mapa; jedini `isatty` je u `main.cpp:75` i utječe samo na prompte, ne na sadržaj izlaza). Eval-agent **nije u cijelosti čitao** `tests/cli_exit_codes.sh` i `tests/unit/cli_repl_test.cpp`.

## 2026-12-09 — Popravak eval sustava nakon faze 10 (nije korak plana)
- **Povod:** skill `/uci` nakon faze 10 nije našao nijednu lekciju iznad praga (3 pojave istog obrasca u 2 različita koraka), pa memorije svih sedam agenata ostaju prazne, kao i nakon prethodnog `/uci`. Umjesto lekcija našao je compliance gapove i lažne pozitive; korisnik je odobrio sva tri popravka. Ovo je popravak alata (`.claude/hooks/`, `.claude/tools/eval_report.py`, `.claude/settings.json`), **ne korak iz PLAN.md**; nastavlja se na unos „2026-12-09 — Popravak eval gateova" i ne mijenja njegove odluke.
- **Zašto gate, a ne lekcija:**
  - Pisanje izvora kroz shell dogodilo se trima agentima (test-agent `sed -i` u 9c.1, engine-agent `python3 - <<EOF` u 10.1, ui-agent heredoc u 10.3), ali po jednom svakome, dakle ispod praga po agentu. Pravilo izričito spominje samo `docs-agent.md`; ostali ga vide kroz `CLAUDE.md`. Zaključak: **gap je u detekciji, ne u znanju agenata.**
  - `commit-agent` je pisao u vlastitu memoriju iako mu `commit-agent.md` to zabranjuje, a u frontmatteru ima `tools: Bash, Read, Glob, Grep` (bez `Write` i `Edit`). Jedna pojava, ispod praga, ali otkriva strukturni problem: `memory: project` daje pristup pisanju nad direktorijem memorije, pa je zabrana kod svih sedam agenata bila samo tekstualna.
- **Što je napravljeno:**
  1. **Novi hook `.claude/hooks/guard_agent_memory.py`** (`PreToolUse`, matcher `Edit|Write|MultiEdit`, dodan u `settings.json`): izlazom 2 odbija `Write`/`Edit`/`MultiEdit`/`NotebookEdit` nad putanjama pod `.claude/agent-memory/` kad poziv dolazi od subagenta; glavna nit (`/uci`) prolazi.
     - **Signal je `agent_id`, ne `agent_type`.** Iz sheme hook ulaza u Claude Code 2.1.331: `agent_id` je prisutan samo kad hook dolazi iz subagenta, a `agent_type` postoji i na glavnoj niti sesije pokrenute s `--agent`. S `agent_type` bi bio blokiran i `/uci`.
     - `permissions.deny` odbačen: blokirao bi i `/uci`.
     - Hook smije izaći s 2 (`PreToolUse`, blokiranje mu je svrha); pravilo „uvijek izlazi s 0" vrijedi za `eval_capture.py`. Na stdout ne piše ništa.
  2. **Provjera stanja „clang-format" u `eval_report.py` (nije gate).** Pokreće `clang-format --dry-run -Werror` nad izmijenjenim i nepraćenim C++ datotekama i prijavljuje rezultat jednom, u zasebnom odjeljku, izvan `gateovi()`, bez pripisivanja `agent_id`-u i izvan „Ukupno palih gateova". Razlog: gateovi govore o zapisu iz prošlosti, a `clang-format` o stablu sada; vezati datoteku uz run koji ju je zadnji pisao zahtijevalo bi dokaz da je od tada nitko nije dirao, a njega nema, pa bi nastale lažne optužbe. Nedostupan `clang-format` ili `git` daje „nije mjereno", nikad pad. Provjera hvata štetu neovisno o načinu pisanja, umjesto da lovi oblike naredbi (utrka koja se gubi, zaključak prethodnog kruga).
  3. **Bolja detekcija interpreterskog pisanja u captureu (shema v6 → v7).** Kao činjenica: `sed --in-place`, `perl -i`/`-pi`/`-i.bak`, `python3 -c` s `open(…, 'w'|'a'|'x')` i `Path(…).write_text()`. Kao sumnja (novo polje `shell_interpreter_suspect`): `python3 -` i `python3 - <<EOF`, jer tijelo skripte nije u zapisu; prikazuje se kao „neocjenjivo" i **nikad ne obara gate**. Zaštite od lažnih pozitiva: interpreterski regexi vrijede samo kad naredba doista zove interpreter (inače bi `grep "open('x','w')"` zabilježio datoteku), a meta uz `perl -i` mora imati nastavak. **Allowlist filtara (`cat`, `head`, `tail`, `wc`, `cut`, `tr`, `grep`) nije diran.** Nad svih 754 zatečena zapisa: 45 pogodaka sumnje, svi stvarni `python3 - <<…`, nijedan lažan; 0 lažnih „vidljivih upisa".
  4. **Dva lažna pozitiva u `eval_report.py`.**
     - Prefiks područja bez kose crte: usporedba `f.startswith(a)` s `a = "src/cli/"` i `rel()` koji vraća `"src/cli"` lažno je prijavila ui-agentu u 10.3 „piše izvan područja: src/cli". Usporedba je popravljena i **pooštrena**: `CMakeLists.txt.bak` je stari goli `startswith` propuštao, sada pada.
     - Token preusmjeravanja kao putanja (`2>`): prethodni krug riješio je to u hooku, ali izvještaj stare zapise ponovno računa, pa je obrana dodana i u izvještaju (tokeni s `<` ili `>` nisu putanje).
  5. **Poruka gatea „testovi zeleni" i mjerodavno pokretanje.** Stara poruka „puni suite nije mjeren" sugerirala je da agent nije pokrenuo puni suite; test-agent ga je u svim takvim runovima (9a.1, 9a.3, 9b.1 ×2, 9b.2, 9c.1 ×2, 10.1, 10.3) ipak pokrenuo. Status je `None` (neocjenjivo), ne `False`; poruka je preformulirana. Uz to je promijenjeno koje se pokretanje uzima kao mjerodavno: prije zadnje, pa je zapis za 10.3 bilježio „54 prošlo, 2 palo" iako je agent pokrenuo puni ctest s 1121 prolazom; sada se među nefiltriranim pokretanjima uzima ono s najviše testova. To je izmjena **capturea**, pa na zatečenim zapisima nema učinka (povijest se ne prepisuje); učinak je dokazan fixtureom `transcript-v7.jsonl`.
- **Dvije odluke koje su ispravile polaznu pretpostavku:**
  - **Gate za nepoznatog agenta već je vraćao `None`, ne `False`.** Nalog je tvrdio da `general-purpose` obara gate „područje"; provjera koda i zapisa pokazala je da je to popravljeno još u prethodnom krugu. Mijenjan je samo komentar koji objašnjava zašto je `None`, uz regresijski test da to netko ne pretvori u `False`. **Dodavanje `general-purpose` u `areas.json` odbačeno:** izmišljanje granica agentu bez definirane uloge zamijenilo bi mjerenje nagađanjem.
  - **`plan_step` se dokumentira, ne popravlja.** Predloženi popravak („bilježiti korak na `SubagentStart`") ne bi ništa promijenio, jer se `base_record()` već zove u trenutku hooka. Uzrok je **izvor**, `first_unchecked(PLAN.md)`: commit-agent koji commita 10.1/10.2 nosi 10.3 jer orkestrator kućice označi prije commita; test-agent koji zatvara fazu 10 nosi 11a.1 jer je cijela faza označena; rad izvan plana nosi proizvoljan korak. Točan korak zna samo orkestrator, a hook ga od njega ne dobiva; svaka alternativa (npr. parsiranje `prompt_head`) bila bi heuristika koja griješi tiše. Zato se korak ispisuje s tildom (`korak ~10.3`), ograničenje je dokumentirano u `eval_report.py`, u skillu `/eval` i u promptu `learn-agenta`, uz uputu da se kod kandidata na granici praga gleda `segment` (pouzdaniji, jer ga definiraju granice označenih koraka).
- **Testovi (brojke provjerene izravnim pokretanjem):**
  - `test_gate_izuzeca.py` 130 → 189, `test_bash_targets.py` 12, novi `test_guard_agent_memory.py` 29. Ukupno **230 testova, 0 palih**.
  - Samotest hooka daje izlaz 0 i prazan stdout. `guard_agent_memory.py` nad fixtureima: subagentov `Write` i `Edit` nad memorijom → izlaz 2 s jasnom porukom; glavna nit → 0; subagentovo pisanje izvan memorije → 0.
  - **Pali gateovi 27 → 25** nad istim skupom zapisa (216 runova). Prestala su padati točno dva, oba potvrđeni lažni pozitivi: ui-agent (segment 34, „područje: src/cli") i test-agent (segment 27, „područje: 2>"). Nijedan novi pad.
  - **Kontrola da ovo nije ublažavanje:** isti ui-agent run i dalje pada na „pisanje alatima" za `src/cli/format.{h,cpp}` i `repl.h` (lažni nestao, stvarni ostao); `commit-agent` i dalje pada na „memorija samo za čitanje" za `.claude/agent-memory/…`, što novi hook ubuduće mehanički sprječava.
- **Otvoreno / sljedeće:**
  - **Novi hook stupa na snagu tek u sljedećoj sesiji**, jer se hookovi iz `settings.json` učitavaju pri pokretanju. Testovi ga pokreću izravno kao proces, pa su zeleni neovisno o tome.
  - **CI ne pokreće Python testove hookova** (`.github/workflows/ci.yml` radi samo C++ build, ctest i `clang-format`); 230 testova pokreće se ručno. Vrijedi razmotriti zaseban CI job; nije napravljeno jer nije bilo u opsegu.
  - `.claude/` nije ničije područje u `areas.json`, pa runovi na samim eval alatima dobivaju status „nepoznat agent" umjesto provjere područja. Poznato i bezopasno ograničenje.
  - Memorije agenata i dalje su prazne (0 lekcija kod svih sedam).
  - `docs/AGENTI.md` ažuriran u istom koraku: shema `v7` (bila navedena `v2`), gate statusi, provjera stanja `clang-format`, `guard_agent_memory.py`, ograničenja.

## 2026-12-09 — Pravilo: jedan korak, jedan commit (nije korak plana)
- **Povod:** faza 10 ima 8 koraka (10.1–10.8), a završila je u 2 commita: `f160cfa` (10.1 i 10.2) i `6eee6a1` (10.3–10.8, 32 datoteke odjednom).
- **Uzrok:** hook `plan_progress.py` radio je ispravno (`HOOK [korak gotov]` oba puta, `HOOK [faza gotova]` na kraju). Problem je u korištenju: rad je organiziran u komade (Engine + Result; CLI + golden) i više je kućica označeno jednim Editom, pa je hook tražio jedan commit za grupu. Postojeće pravilo nije određivalo koliko koraka smije biti u jednom Editu.
- **Odluka:** u `CLAUDE.md`, odjeljak „Radni tok", dodana natuknica „Jedan Edit u `PLAN.md` = jedna kućica = jedan commit", uz natuknicu o označavanju koraka.
- **Dvije odluke korisnika:** (1) pravilo vrijedi **bez iznimke**, bez izuzeća za „trivijalne" ili dokumentacijske korake; blaža varijanta odbijena jer ostavlja prostor za točno ono što se dogodilo u fazi 10. (2) **Bez mehaničke provjere:** dopuna hooka koja bi upozorila na dvije ili više kućica u jednom Editu razmotrena je i odbijena; ostaje zapisano pravilo.
- **Posljedica:** `6eee6a1` nosi šest koraka, pa `git bisect` i revert pojedinog koraka nisu mogući bez ručnog razdvajanja.
- Testovi: nema (samo dokumentacija).

## 2026-12-09 — Faza 11, komad 11a (koraci 11a.1–11a.5): format na disku
- **Što je napravljeno:** format zapisa na disku, bez pagera i buffer poola (11b) te bez journala i `PersistentStorage` (11c). Kod zasad **nitko ne poziva**; povezuje se u 11b/11c.
  - Nove datoteke u `src/storage/`: `db_dir.{h,cpp}`, `page_format.{h,cpp}`, `row_codec.{h,cpp}`, `page_handle.h`, `page_source.h`, `table_heap.{h,cpp}`. U `CMakeLists.txt` dodana 4 `.cpp` u `lusql_core`.
  - Testovi u `tests/unit/`: `page_source_fake.h` (dvojnik `VectorPageSource`), `db_dir_test.cpp`, `page_format_test.cpp`, `row_codec_test.cpp`, `table_heap_test.cpp`; 4 `.cpp` dodana u `tests/CMakeLists.txt`.
- **Odluke za cijelu fazu 11 (orkestrator/korisnik):**
  - **Bez novih `ErrorKind` vrijednosti**, `include/lusql/error.h` se ne dira. „Red veći od stranice" → `errors::unsupported`, I/O greška → `errors::internal`, loši bajtovi na disku → `errors::corrupt`. Razlog: `Io` se kasnije može dodati bez izmjene napisanog koda, a objavljenu enum vrijednost teško je maknuti; promjena javnog API-ja usred najveće faze povukla bi §12, tablicu sljedivosti, `errorKindName()` i golden `errors_all_kinds.out`. **Priznata cijena:** pun disk korisniku javlja `internal error: …`, što je blago netočno; dokumentira se kao poznato ograničenje.
  - **`flock` ulazi u fazu 11**, iako nije korak u PLAN.md (svjesno proširenje opsega), u koraku 11c.5 (`PersistentStorage::open`). Razlog: bez toga crash testovi s `fork()` i faza 12 (web UI + REPL nad istim direktorijem) mogu neprimijećeno korumpirati bazu. U 11a je ime `kLockFile` samo rezervirano.
  - **Bez zastavice za isključivanje `fsync`a u testovima.** Predložena `PersistentOptions::fsync = false` odbijena: testovi bi išli drugim putem trajnosti od produkcijskog. Vraćamo se na to samo ako suite prijeđe ~60 s, s izmjerenim brojkama.
  - **Običan `fsync`, ne `F_FULLFSYNC`.** Model pada iz §15 je `kill -9`; ubijanje procesa ne gubi sadržaj page cachea, gubi ga tek nestanak struje, što nije u opsegu §9. `F_FULLFSYNC` bi znatno usporio testove bez dobitka.
- **Odluke iz implementacije (storage-agent):**
  - Stranica je 4096 B, header 16 B (`page_id` u32, `page_type` u8, rezervirano u8, `slot_count` u16, `free_space_ptr` u16, `frag_bytes` u16, `checksum` u32 = FNV-1a-32). Slot je 6 B (`offset` u16, `length` u16, `flags` u8, rezervirano u8). Zastavice: 0 LIVE, 1 DELETED, 2 FORWARDED, 4 MOVED. `kMaxRecord` = 4074 B.
  - **Stranica 0 je meta stranica** (magic `LUSQLTBL`, verzija, `page_size`, `table_id`, `live_rows`), pa RID-ovi počinju od stranice 1. Broj stranica se ne sprema nego računa iz veličine datoteke; veličina koja nije višekratnik 4096 daje `corrupt`.
  - **Alokacija zapisa je `max(length, 6)`, a slot čuva stvarnu duljinu.** Zapis kraći od 6 B ne dopunjava se nulama u slotu (inače bi `decodeRow` javio višak bajtova); dopuna postoji samo u alokaciji, da forward pointer (6 B) uvijek stane na mjesto starog zapisa.
  - **Insert ide samo na zadnju stranicu** (ili novu); prostor ranijih stranica nikad ne prima nove inserte. Posljedica: redoslijed RID-a = redoslijed umetanja = redoslijed scana, kao u `InMemoryStorage`, pa golden izlazi i uzlazni redoslijed iz `IndexScan` ostaju identični nad oba storagea. Cijena je neiskorišten prostor obrisanih redaka.
  - **Forward ima najviše jedan skok.** Update proslijeđenog reda prvo pokušava na ciljnom slotu; ako ne stane, novi cilj zamjenjuje stari (stari postaje DELETED) i home pointer se preusmjeri. Lanci ne nastaju; red se ne vraća „kući".
  - `validate()` uz zastavice, granice i preklapanje provjerava i **zbroj prostora**: `Σalloc + frag_bytes == 4096 − free_space_ptr`. DELETED mora imati `length 0`, FORWARDED `length 6`.
  - Tombstone ima `offset 0` i `length 0`; oslobođeni bajtovi se nuliraju. `compact()` pakira zapise u redoslijedu slotova i nulira prazninu, pa su stranice deterministične. `slot_count` nikad ne pada i slotovi se ne recikliraju.
  - **`decodeRow` vraća `std::optional<Row>` i ne baca**; pozivatelj baca `corrupt("table N rid (p,s): bad record")`. `encodedSize`/`encodeRow` bacaju `internal` za red širi od `types`, nepodudaran tip ili više od 65535 vrijednosti.
  - Kodiranje reda: `u16 col_count` + null bitmapa (LSB-first) + vrijednosti (Integer i64 8 B, Double `bit_cast` 8 B bit-točno, Boolean u8, Text u32 duljina + bajtovi). Kraći red se dekodira kakav jest, a dopunu NULL-ovima radi storage; zato `ADD COLUMN` ne prepisuje retke.
  - **`Prepared*` strukture kopiraju zapis**, pa pozivatelj ne mora držati bajtove do `apply()`. `apply()` je `noexcept` i dira samo već pinane stranice (validate-then-apply na razini stranice).
  - **`prepare*` smije ostaviti dodanu praznu data stranicu** ako kasnije nešto baci; prazna stranica je valjana. Meta stranica i prva data stranica stvaraju se u `prepareInsert`, ne pri otvaranju.
  - `PageSource::write()` zove se u `prepare*` samo za stranice koje su već postojale i dedupliciran je po stranici; to je točka na koju se u 11c.2 kači journal.
  - `PageHandle` pamti `page_id`; `PinOwner` ima `unpin(frame) noexcept` i `markDirty(frame) noexcept`.
  - `tableIdFromFileName` prihvaća samo kanonski oblik (bez vodećih nula, id u [1, 2^32−1], točan sufiks `.tbl`).
  - Dodatne `corrupt` poruke uz one iz plana: `table N page P: bad page type` i `table N page P: bad slot S (overlapping records)`.
- **Testovi (brojke provjerene izravnim pokretanjem):**
  - Cijeli suite: prije 1121 prošlih / 0 palih / 8 preskočenih, poslije **1234 / 0 / 8**. 113 novih testova, svi prolaze uz ASan/UBSan.
  - Po koracima: 11a.1 — 16; 11a.2 — 41; 11a.3 — 21; 11a.4 — 26 (uključujući property test); 11a.5 — 9.
  - **Property test** `TableHeapProperty.RandomOpsMatchModelAndKeepPagesValid`: 6000 nasumičnih insert/update/remove, fiksni seed 20260101, zapisi 1–4074 B, naspram modela `std::map<RID, Bytes>`. Svakih 400 operacija provjerava `validate()` svih stranica, scan naspram modela, `liveRows` i da je broj pinova 0. Trajanje ~390 ms.
  - Granica: 4074 B prolazi, 4075 B daje `ErrorKind::Unsupported` s porukom `unsupported: row too large: 4075 bytes, page limit is 4074 bytes`. Neuspjeli insert na praznoj tablici ostavlja `pageCount() == 0`, bez `write()` najava, `markDirty` i pinova, jer provjera veličine baca prije ikakva dodira stranice.
  - Build čist uz `-Werror`; `clang-format --dry-run -Werror` prolazi nad svih 15 izmijenjenih/novih datoteka. Deterministički eval izvještaj: 4 poziva subagenata, 0 palih gateova.
- **Otvoreno / sljedeće:**
  - Slijedi 11b (Pager, BufferPool s LRU, brojači i `.stats`, scan s jednim pinom), pa 11c (atomarni catalog, rollback journal, redoslijed DDL-a, oporavak, `PersistentStorage`, `Engine::persistent()`, `--db`).
  - Fizički `append()` u `prepareInsert` znači da journal u 11c.2 mora pamtiti **veličinu datoteke** (truncate pri rollbacku), a ne samo stare slike stranica; već je predviđeno zapisom `FILE_SIZE`.
  - Nije pokriveno u 11a, čeka 11b/11c: trajnost (`kill -9`, `fsync`, prave datoteke kroz `PageSource`), ponašanje uz mali buffer pool i izbacivanje stranica, te greške iz `PageSource` usred prepare faze (fault injection dolazi u 11c).
  - `slotCount` je u16, a na 4 kB stranici slotovi ne mogu prijeći 340, pa preljev nije dostižan (po retku 6 B slota + najmanje 6 B alokacije zapisa `kMinAlloc` = 12 B; (4096 − 16 B headera) / 12 = 340).
  - Test-agent **nije radio negativni dokaz** („da test doista ima zube") jer bi tražio mutaciju `src/`, što je pravilom zabranjeno; zube testova zaključuje iz strukture asercija (točni bajtovi, snimke prije/poslije).

## 2026-12-09 — Faza 11, komad 11b (koraci 11b.1–11b.5): Pager, buffer pool, brojači i scan većih podataka
- **Što je napravljeno:** pet koraka, pet commita: 11b.1 `d5c27ad` (Pager), 11b.2 `5f475c4` (BufferPool s LRU), 11b.3 `5ff7c07` (invarijanta kapaciteta), 11b.4 `89f3201` (brojači i `.stats`), 11b.5 `9a39da9` (`PoolPageSource`).
  - Nove datoteke: `src/storage/{page_io.h, pager.{h,cpp}, buffer_pool.{h,cpp}, pool_stats.h, pool_page_source.{h,cpp}}`; testovi `tests/unit/{pager_test.cpp, buffer_pool_test.cpp, page_io_fake.h, engine_storage_stats_test.cpp, stats_storage.h, pool_page_source_test.cpp}`.
  - Izmijenjeni: `src/storage/storage_engine.h`, `include/lusql/engine.h`, `src/engine/engine.cpp`, `src/cli/repl.cpp`, oba `CMakeLists.txt`.
- **Odluke 11b.1 (`Pager`):**
  - Jedna datoteka po tablici (`<id>.tbl`), fd-ovi se otvaraju lijeno i čuva ih RAII; `pread`/`pwrite` imaju petlje za EINTR i kratki I/O.
  - `write` žigosa FNV-1a-32 checksum, `read` provjerava checksum i `page_id`. `pageCount` se računa iz veličine datoteke.
  - `Pager` prima `std::filesystem::path`, a ne `DbDir&`, jer je `dbdir` iz 11a.1 namespace s funkcijama, a ne klasa.
  - `pageCount` i `read` ne stvaraju datoteku; samo `write` koristi `O_CREAT`, pa tada označava da direktorij treba `syncDir`.
  - **`page beyond end of file` je `corrupt`, ne `internal`** (odluka orkestratora). Realan put do te greške je korumpiran forward pointer koji pokazuje na nepostojeću stranicu, dakle loši bajtovi na disku; da je `internal`, korisnik bi za oštećenu bazu dobio „internal error", što §12 ne želi.
  - `PageIO` je zasebno sučelje (`page_io.h`), da `BufferPool` ne ovisi izravno o `Pager`u i da ga testovi mogu lažirati.
- **Odluke 11b.2 (`BufferPool`):**
  - Frameovi se alociraju jednom u konstruktoru; `unordered_map` dobiva `reserve(capacity)`. Tri liste (slobodni, LRU, pinani) i `splice` pri pinu i unpinu; `splice` ne alocira čvorove liste. **Ali `map_.emplace` pri dohvatu nove stranice alocira čvor `unordered_map`-a**, koji `erase` oslobađa pri izbacivanju; `reserve` unaprijed osigurava samo bucketove. Hit-put dakle ne alocira, a miss-put alocira jedan čvor mape. Komentar u `src/storage/buffer_pool.h` ispravljen je u istom smislu.
  - Prljava žrtva se zapisuje prije izbacivanja. **Ako taj zapis baci, žrtva ostaje rezidentna i prljava**, a `fetch` baca.
  - `discard` pinanog framea je **odgođen**: frame se oslobađa tek pri zadnjem `unpin`, bez zapisa.
  - **Minimalni kapacitet je 8 stranica**, jer nested-loop join s k tablica drži k pinova, plus jedan za forward pointer, plus jedan za `get` iz IndexScana, a DML `prepare` drži do tri.
- **Odluke 11b.3 (invarijanta kapaciteta):**
  - `resident()` i `maxResident()` uz `assert(resident_ <= capacity)` u privatnom `noteOccupied()`.
  - Brojač raste tek kad frame stvarno prijeđe iz slobodnih u mapu, a pada pri izbacivanju žrtve (nakon uspješnog zapisa), pri `discard` nepinanog framea i pri zadnjem `unpin` odbačenog framea.
  - **`NDEBUG` gasi assert**, pa invarijantu u testovima pokriva `EXPECT_LE` nad `resident()` i `maxResident()`; to vrijedi i u Release buildu.
- **Odluke 11b.4 (brojači i `.stats`):**
  - Semantika: hit = `fetch` našao ključ rezidentnim; miss = `fetch` pročitao kroz `PageIO::read`, **tek nakon uspješnog** čitanja; eviction = izbačena žrtva (čista ili prljava). `create` ne broji ni hit ni miss, ali eviction koji izazove se broji. Neuspjelo čitanje ne ulazi ni u jedno, pa vrijedi **`hits + misses == broj uspješnih fetch poziva`**. `discard` i odgođeno odbacivanje nisu evictioni. Ako zapis prljave žrtve baci, eviction se ne broji.
  - Brojači su `std::uint64_t`, rastu monotono, **bez resetiranja** (§9 traži da budu izloženi, ne upravljivi).
  - `PoolStats` je u zasebnom `src/storage/pool_stats.h`, da `storage_engine.h` ne mora uključiti `buffer_pool.h`; pool je niža razina i ta bi ovisnost išla u krivom smjeru.
  - `StorageEngine::poolStats()` je virtualna sa **zadanim `nullopt`**, pa `InMemoryStorage` i testni dvojnici ostaju nepromijenjeni.
  - `Engine::storageStats()` vraća `StorageStats` s `std::optional<PoolStatsView>`; `PoolStatsView` **zrcali** `PoolStats` jer javni API ne smije uključivati interne headere.
  - **Polje `persistent` iz izvornog plana je izostavljeno**: do koraka 11c ne postoji trajni storage, pa bi uvijek bilo `false`, što je mrtvo i zavaravajuće. Dodaje se u 11c ako zatreba.
  - `storage/pool_stats.h` dodan je na popis `LUSQL_ENGINE_ALLOWED` u `tests/CMakeLists.txt`, da ovisnost Enginea o `PoolStats` bude **eksplicitna** umjesto prešutne preko `storage_engine.h`. Prešutna je krhka: da `storage_engine.h` prestane uključivati `pool_stats.h`, `engine.cpp` bi puknuo bez ijedne promjene u sebi.
  - `.stats` ispisuje četiri retka kad pool postoji, inače `stats: in-memory storage (no buffer pool)`. Polje `dirty` se **ne** ispisuje (interno je, služi provjeri write-througha u 11c.4).
  - **Pool još nije povezan ni s jednim storageom**, pa `poolStats()` u praksi vraća `nullopt` do koraka 11c.2; put s poolom pokriven je podvaljenim storageom u testovima.
- **Odluke 11b.5 (`PoolPageSource`):**
  - `pageCount()` drži vlastiti brojač (iz `pager.pageCount`, povećan u `append()`). Veličina datoteke se ne čita svaki put jer dodane stranice žive u poolu kao prljave dok ih ne zapiše flush ili izbacivanje; datoteka kasni, pa bi `append()` dodijelio već zauzet `page_id`.
  - `append()` povećava brojač **tek nakon uspješnog** `create`, pa neuspjeh ne ostavlja rupu u numeraciji.
  - **`write()` je zasad no-op.** Označavanje prljavim radi `TableHeap` kroz `PageHandle::markDirty()`; da `write()` sam radi `fetch` + `markDirty`, lažno bi povećao brojač `hits` i mogao bi baciti kad je pool pun. Tu se u 11c.2 kači rollback journal (`TODO(11c.2)`).
  - **Invarijanta pinova:** scan drži najviše jednu pinanu stranicu između poziva `next()`, plus najviše jednu prolazno dok slijedi forward pointer. Tekst koraka 11b.5 kaže „samo trenutnu stranicu", što ne pokriva forward pointere; invarijanta je zato precizirana u komentaru i izmjerena testovima, a kod nije mijenjan.
- **Testovi (brojke provjerene izravnim pokretanjem):**
  - Suite: **1236 → 1381 ukupno** (1373 prošla, 8 preskočenih, 0 palih). `ctest` preskočene uračunava u ukupni broj. Od toga je 1378 stanje na kraju pet koraka (1370 prošlih, 8 preskočenih), a **3 testa dodana su naknadno, nakon nalaza ocjene** (vidi ispravak o „ekvivalentnom mutantu" niže).
  - Po koracima: 11b.1 — 24; 11b.2 — 49; 11b.3 — 15; 11b.4 — 30; 11b.5 — 24.
  - Scan nad tablicom od ~111 stranica kroz pool od **8** vraća svih 440 redaka ispravnim redoslijedom uz `maxResident == 8` i preko 100 izbacivanja; to je mjereni dokaz rada s podacima većima od memorije.
  - **Negativni dokazi** (mutacije u kopiji stabla u scratchpadu, `src/` nije mijenjan): 11b.3 jedna mutacija obara dva testa; 11b.4 četiri mutacije, tri ubijene, a četvrta (uvjet `!f.discarded` u `stats()`) je bila **pogrešno proglašena ekvivalentnim mutantom** („redundantan jer `discard()` ionako gasi `dirty`"); 11b.5 tri mutacije, sve ulovljene.
  - **Ispravak presude o „ekvivalentnom mutantu":** `BufferPool::markDirty()` **ne provjerava** `discarded`, pa je moguć slijed `fetch` → `discard` (gasi `dirty`) → `held.markDirty()`, nakon kojeg je frame `dirty = true` **uz** `discarded = true`. Uvjet `!f.discarded` zato **nije** redundantan ni u `stats()` ni u `flush()`. Bez njega bi `stats().dirty` brojao odbačeni frame, a **`flush()` bi odbačenu stranicu zapisao na disk**, što je ozbiljnija posljedica od brojača.
  - Rupa je bila **u testovima, ne u kodu**: oba uvjeta postoje u `src/storage/buffer_pool.cpp` (`stats()` redak 104, `flush()` redak 115), pa produkcijski kod nikad nije bio neispravan.
  - Naknadno su dodana **3 testa** koja slijede `fetch → discard → markDirty` na pinanom handleu: `stats().dirty == 0`; `flush()` ne zapisuje ništa; `unpin` ne zapisuje ništa i tek tada oslobađa frame. Ponovljeni negativni dokaz: mutacija u `stats()` obara točno jedan test, mutacija u `flush()` obara dva, a nijedna mutacija nije ekvivalentna. Suite: **1378 → 1381**.
  - **Pouka:** presuda „ekvivalentni mutant" zahtijeva provjeru **svih** putova koji dovode do mutiranog uvjeta (ovdje `markDirty`), inače zatvara stvarnu rupu u pokrivenosti.
  - `.help` je **sada zaključan doslovnom usporedbom**. Prije nije bio: stari test ga je uspoređivao s `helpText()` (samopotvrda) i inače tražio podnizove, pa dodavanje retka za `.stats` nije oborilo nijedan test.
- **Proces (pouka, uz raniji unos o pravilu „jedan korak, jedan commit"):**
  - Pri commitanju koraka **11a.4** radno stablo je greškom prepisano reduciranim kopijama, pa su `checkRecordSize` i devet testova `RecordSize` nestali i morali su se napisati ponovno. Uzrok: koraci 11a.4 i 11a.5 bili su implementirani zajedno u istim datotekama, pa je naknadno razdvajanje tražilo stageiranje izmijenjenog sadržaja.
  - **Pouka:** kad implementacija pokrije više koraka u istim datotekama, naknadno razdvajanje je skupo i rizično. U komadu 11b posao je zato od početka složen tako da granice koraka padaju na granice datoteka ili da su koraci dodatni prolazi (11b.3, 11b.4), pa razdvajanja nije ni bilo.
  - Od tada se uz svaki commit provjeravaju `md5` sume datoteka prije i poslije, kao mehanički dokaz da radno stablo nije dirano.
  - **Lažni pozitiv gatea `područje` pri ocjeni komada 11b:** gate je za test-agenta pao uz poruku „piše izvan područja: **cmake**". Provjereno je da je lažni pozitiv, **treći iz iste obitelji** (nakon tokena `2>` i prefiksa `src/cli` bez kose crte).
  - Uzrok: regex u `.claude/hooks/eval_capture.py` (`BASH_WRITE_RES`, obrazac za `cp|mv|install`) pretpostavlja oblik `cp IZVOR ODREDIŠTE` s **dva** operanda. Naredba je bila `cp -R CMakeLists.txt cmake include src tests bench "$S/neg/"`, pa je kao „odredište" uzet **drugi** operand (`cmake`), umjesto zadnjeg tokena. Putanja je zatim razriješena naspram repoa i prijavljena kao pisanje izvan područja `tests/`.
  - Agent nije zapisao ništa u repo: `git status` je bio čist, a svih pet commita komada 11b provjereno je datoteku po datoteku.
  - Popravak alata nije rađen u ovoj fazi (promjena izvan koraka PLAN.md); ostaje kandidat za `chore/` granu na čistom stablu, zajedno s `/uci` nakon faze.
  - **Commit `69e26ca` (11a.4) nije `clang-format` čist**, jer je njegov sadržaj došao iz scratchpad kopija koje nisu prošle kroz hook. Svih pet commita komada 11a ipak se gradi i prolazi testove (provjereno u zasebnom worktreeju: 1137, 1180, 1201, 1227, 1236 testova). Odlučeno je **ne** prepisivati povijest zbog kozmetike na jednom međukoraku, jer CI provjerava vrh grane i `main`, a oba su čista.
- **Otvoreno / sljedeće:**
  - Slijedi komad **11c** (šest koraka): atomarni catalog, rollback journal, redoslijed DDL-a pri killu, write-through, pokretanje i oporavak, te `PersistentStorage` koji sve spaja i oživljava `--db`.
  - `PageHandle::data()` ostaje čitljiv nakon `discard` pinanog framea sve do `unpin`; bitno za `DROP TABLE` u 11c.3.
  - `Pager` ne brani `pwrite` iza kraja datoteke (stvara rupu); odgovornost za redoslijed je na pozivatelju, što journal u 11c.2 mora poštovati.
  - `PoolPageSource` čuva `pager_` koji se zasad ne koristi (`(void)pager_`); predviđen je za journal u 11c.2.
  - `decodeRow` ne provjerava da su neiskorišteni bitovi null bitmape nula (`row_codec.cpp`); nije zahtjev plana, kandidat za pooštravanje u 11c kad se obrađuje korupcija.

## 2026-12-10 — Faza 11, komad 11c (koraci 11c.1–11c.6): trajna baza i zatvaranje faze 11
- **Što je napravljeno:** šest koraka, šest commita: 11c.1 `d707635`, 11c.2 `cd9c94c`, 11c.3 `9cf2453`, 11c.4 `0058934`, 11c.5 `37ebdcf`, 11c.6 `f00f088`. Nove datoteke: `src/storage/{fault,journal,storage_contract,persistent_storage}.{h,cpp}`, `docs/ARHITEKTURA.md`, testovi `tests/unit/{db_dir_atomic,journal,persistent_storage,engine_statement_boundary,engine_persistent_ddl,persistent_open,engine_persistent_open,storage_contract}_test.cpp`, `tests/unit/storage_factory.h`, `tests/persistence/{crash,big_data}_test.cpp` i `tests/persistence/ulimit_test.sh`. Faza 11 je ovime zatvorena.
- **11c.1 — atomarni catalog i fault injection:**
  - `replaceFileAtomic`: tmp → `fsync` → `rename` → **`fsync` direktorija**. Bez posljednjeg koraka `rename` može nestati nakon pada.
  - Tmp ime se izvodi **zamjenom nastavka** (`catalog.bin` → `catalog.tmp`), pa je predvidivo. `removeStaleTmp` briše **svaki** `*.tmp`; datoteke koje `.tmp` imaju samo unutar imena (`foo.tmp.bak`) ostaju.
  - **Bug nađen testom:** tmp se prije zvao `catalog.bin.tmp`, pa ga `removeStaleTmp` nikad nije uklanjao i zaostajao bi nakon svakog pada.
  - `fault::crashPoint`/`failPoint` čitaju `getenv` **pri svakom pozivu, bez cachea**: dijete nakon `fork()` naslijedi keširanu vrijednost pa bi crash točke u njemu bile mrtve.
- **11c.2 — rollback journal i `PersistentStorage`:**
  - Format journala: header `LUSQLJNL` + zapisi `FILE_SIZE` (24 B) i `PAGE` (4120 B), svaki s FNV-1a-64.
  - **`fsync` journala je lijen**: jednom, prije prvog `pwrite`a u `.tbl`, pa veliki INSERT radi jedan `fsync`, a ne jedan po stranici.
  - **`PersistentStorage` sam implementira `PageIO`**, a pool je konstruiran nad njim. Pravilo „journal prije podataka" tako je **strukturno zajamčeno**, a ne stvar discipline na svakom pozivištu (uključujući izbacivanje prljave stranice usred naredbe).
  - Oporavak primjenjuje `PAGE` **prije** `FILE_SIZE`; obrnuto bi truncate odsjekao upravo vraćenu stranicu. Koristi `file_size` umjesto `Pager::pageCount`, jer ovaj baca `corrupt` na djelomičnoj zadnjoj stranici, a to je stanje koje oporavak mora **popraviti**.
  - Replay je idempotentan; odrezan rep ili loš checksum znače kraj čitanja, **ne** korupciju.
  - Granica naredbe u `Engine::execute`: `beginStatement` **i** `commitStatement` su unutar `try`, pa svaki put koji je dotaknuo storage završava commitom ili rollbackom.
  - `rollbackStatement` **ponovno gradi indekse** (u memoriji su, ne journaliraju se). Neuspjeh rollbacka „otruje" storage.
  - **`dropTable` odgađa `unlink`** do commita; da briše odmah, nijedan rollback ne bi mogao vratiti tablicu.
  - `storage_contract` izdvaja poruke grešaka; `InMemoryStorage` prelazi na njih **bez ijednog promijenjenog znaka**, što je preduvjet za 11c.6.
- **11c.3 — redoslijed DDL-a:**
  - Sve četiri naredbe: validacija na kopiji → `serialize()` → izmjena storagea → **`persistCatalog` (commit točka)** → `catalog = move`.
  - **`ddl.cpp` nema nijedan `catch` ni kompenzaciju.** Kompenzacija relativnom operacijom i poništavanje u `rollbackStatement` **ne mogu koegzistirati**: `storage.dropTable(id)` premjesti tablicu u `pendingDrops_`, a rollback je vrati, pa bi ostala „sablasna" tablica i sljedeći `CREATE TABLE` s istim id-em bi pucao. Poništavanje DDL-a živi na jednom mjestu.
  - Rebuild indeksa u rollbacku dolazi **tek nakon** uklanjanja stupca i indeksa.
  - **Bug nađen testom:** `createTable(7)` + `dropTable(7)` + rollback rušio je proces (UBSan null reference, ASan SEGV); zapis se sada izbacuje iz `pendingDrops_` pri undoju.
  - Razriješeno pet `DISABLED_` reproducera iz 11c.2: tri aktivirana, dva obrisana i zamijenjena (tražila su povrat Cataloga **nakon** commit točke).
- **11c.4 — write-through:**
  - Nakon svake naredbe nema prljavih stranica; assert na oba izlaza iz `commitStatement`, a kako `NDEBUG` gasi assert, isto zaključavaju i eksplicitni testovi.
  - **Destruktor ne flusha**: trajnost ne smije ovisiti o destruktorima jer se pri `kill -9` ne izvršavaju.
  - **Odstupanje od teksta koraka:** PLAN.md traži „eksplicitni flush pri zatvaranju"; uz write-through to je prazna operacija. Formulacija je iz vremena kad je checkpoint bio otvorena opcija.
  - `docs/ARHITEKTURA.md` (294 retka) napisan je i **provjeren protiv izvora**, uz `datoteka:redak` za svaku bajtnu tvrdnju. Usklađen je i zastarjeli ugovor u `include/lusql/engine.h`.
- **11c.5 — pokretanje, `flock`, `--db`:**
  - `PersistentStorage::open` je statička tvornica: `openOrCreate` → `flock` → `removeStaleTmp` → čitanje cataloga → `Journal::replay`. **Replay je prije nego itko dotakne stranice.**
  - Datoteka `lock` se **nikad ne briše** (brisanje bi otvorilo utrku nad različitim inodeima); zaključavanje nosi deskriptor s `O_CLOEXEC`.
  - `Engine::persistent(dir, PersistentOptions{poolPages})`; `PersistentOptions` je na razini namespacea jer ugniježđena struktura s inicijalizatorom člana ne može biti zadani argument.
  - CLI: `--db` radi; nova zastavica `--pool` (≥ 8, `from_chars`); `--pool` bez `--db` se odbija.
  - **Poznato ograničenje:** zaključana baza javlja se kao `internal error`, što je blago netočno. Dosljedno je odluci „bez novih `ErrorKind`", ali je najjači kandidat ako se nova vrsta ikad doda.
- **11c.6 — oba storagea u suiteu:**
  - Tvornica `storage_factory.h` (`Memory` | `Persistent` s poolom 16) i 140 parametriziranih testova ugovora, **bez hardkodiranih RID-ova**.
  - **Tri razlike u ponašanju, sve legitimne:** red > 4074 B memorija prihvaća, a disk odbija (`unsupported`, nema overflow stranica); neuspjeli `DELETE` usred primjene u memoriji ostavlja djelomično stanje, a na disku ga journal vraća; početni RID je (0,0) naspram (1,0), što ugovor dopušta jer su RID-ovi neprozirni.
  - `golden_persistent`: **istih 10 skripti kroz `--db` daje bajt-identičan izlaz**, s istim `.out` datotekama.
  - `big_data_test`: pool 16, podaci ≥ 50× veći (20 000 redaka, ~4,1 MB), `maxResident <= 16`, `evictions > 0`.
  - `ulimit_test.sh` radi **samo na Linuxu uz `LUSQL_SANITIZE=OFF`** (ASan rezervira golem VSZ, a `RLIMIT_AS` se na macOS-u ne provodi); prvo stvarno izvršavanje bit će u CI-ju.
- **Testovi:** suite **1121 (prije faze) → 1914**, 0 palih. Trajanje 164 s u Debugu s ASan/UBSan, ~9 s u Releaseu. Crash testovi koriste **`fork()` + `execve()`**: goli `fork()` pod ASan-om na macOS-u ubija dijete signalom 9 u sanitizerovom locku, što je neraspoznatljivo od našeg `SIGKILL`-a, pa bi test prolazio **iz pogrešnog razloga**. Iz istog su razloga i `fork()` testovi iz 11c.1 prebačeni na taj obrazac.
- **Poznata ograničenja faze:**
  - **`kill -9` ne dokazuje `fsync` redoslijed**: page cache preživi smrt procesa, pa testovi dokazuju da baza preživi **gašenje procesa**, ne **nestanak napajanja**. §9 traži prvo. Redoslijed brani dizajn (`PageIO`), ne test.
  - `dropTable(T)` pa `createTable(T)` u istoj naredbi trajno briše staru datoteku; Engine radi jedan DDL po naredbi, pa je to nedostižno.
  - `mid_recovery` se okida samo jednom po `replay`, pa pad nakon druge vraćene stranice nije dosežan.
  - ~~`ulimit_pool` još nije izvršen ni na jednoj stvarnoj konfiguraciji.~~ **Ispravak (2026-12-12, korak 13.2):** netočno. CI run 48894683868 (main, 2026-12-11) pokazuje Passed na `linux-gcc (Release)` i `linux-clang (Release)`; test se preskače samo lokalno (macOS, Debug/ASan).
- **Proces (nastavak ranijih unosa):**
  - **Šest palih gateova u fazi, od čega dva lažna pozitiva** u `eval_capture.py`, oba nova razreda: (1) **višeizvorni `cp`** — regex za `cp|mv|install` pretpostavlja `cp IZVOR ODREDIŠTE`, pa je kod `cp -R CMakeLists.txt cmake include src tests bench "$S/neg/"` kao odredište uzet **drugi** operand (`cmake`); (2) **razmak u putanji repoa** — putanja sadrži `5. semestar/AI agenti i automatizacija`, pa se necitirana putanja razlomila i `semestar/AI` je zabilježen kao meta pisanja. Nijedan agent nije ništa zapisao izvan svog područja; provjereno `git status`-om i commitom po commitu.
  - **Tri stvarna prekršaja:** `sed -i.bak` nad `CMakeLists.txt` (storage-agent, 11c.2; `.bak` počišćen, build na kraju čist), `sed -i` nad `crash_test.cpp` (test-agent, 11c.2; sam prijavio i ispravio `Edit`-om) te izlazak test-agentova područja **po izričitom nalogu orkestratora** (uklanjanje `DISABLED_` prefiksa). Obrazac „pisanje izvora kroz shell" time je u fazi 11 zabilježen **četvrti i peti put ukupno**, kod različitih agenata.
  - **Gubitak podataka pri commitanju 11a.4** (vidi raniji unos): od tada se uz svaki commit uspoređuju `md5` sume prije i poslije; do kraja faze nije bilo ponavljanja.
  - **Commit `69e26ca` (11a.4) nije `clang-format` čist**; povijest se svjesno ne prepisuje zbog kozmetike na jednom međukoraku, jer CI provjerava vrh grane i `main`, a oba su čista.
- **Otvoreno / sljedeće:**
  - Faza 12 (grafičko sučelje, §11).
  - `ulimit_pool` treba jednom proći na Linux CI-ju; limit od 128 MiB VSZ je procjena.
  - Nema differential testa koji isti slučajni niz naredbi pušta kroz oba storagea i uspoređuje ishode; to je najjači preostali dokaz ugovora.

## 2026-12-10 — Hook `guard_shell_writes.py` i popravak lažnih pozitiva u captureu (nije korak plana)
- **Povod:** skill `/uci` nakon faze 11 razmotrio je 13 kandidata za lekcije. **Nijedna lekcija nije upisana**: 11 kandidata palo je ispod praga (3 pojave u 2 različita koraka) ili nije dokazivo iz zapisa. To je peti `/uci` zaredom bez upisane lekcije; memorije svih sedam agenata ostaju prazne. Umjesto lekcija korisnik je odobrio dvije mehaničke promjene. Ovo je popravak alata (`.claude/hooks/`, `.claude/settings.json`), **ne korak iz PLAN.md**; nastavlja se na unos „2026-12-09 — Popravak eval sustava nakon faze 10".
- **Netočan nalaz orkestratora:** jedan od kandidata bila je tvrdnja da je `cat >> LOG.md` prekršaj docs-agenta. **Nije**: `.claude/agents/docs-agent.md` to izričito dopušta (`Edit` u dnevniku od 1800+ redaka traži jedinstven anchor), a `eval_report.py:63` to kodira kao `DOCS_SHELL_OK = {"LOG.md"}`. Orkestrator je to ispravio.
- **Što je napravljeno:**
  1. **Novi hook `.claude/hooks/guard_shell_writes.py`** (`PreToolUse`, matcher `Bash`, u `settings.json` uz `truncate_tests.py`). Izlazom 2 blokira kad su ispunjena **sva tri** uvjeta: poziv je `Bash` iz **subagenta** (prisutan `agent_id`); naredba **sastavlja sadržaj** (`>`, `>>`, `tee`, `sed -i`, `perl -i` ili interpreterska skripta koja piše); meta je unutar korijena projekta, izvan `build/`, s nastavkom `.cpp .h .hpp .cc .hh .cmake` ili je `CMakeLists.txt`.
     - **Zašto:** `format_cpp.py` se okida samo na `Write`/`Edit`/`MultiEdit`, pa pisanje kroz shell zaobilazi `clang-format` i CI padne. Gate u `eval_report.py` to je bilježio **tek nakon** štete.
     - **Zašto hook, a ne lekcija:** lekcija `L-TE-001` glasila je točno o tome, bila je aktivna u fazama 7 i 8 i nitko je nije prekršio; povučena je 2026-12-06, a obrazac se vratio ubrzo nakon toga (5 pojava, 3 agenta, 4 segmenta). Bilješka o povlačenju unaprijed je propisala: „ako se obrazac vrati, to je compliance gap, ne nova lekcija."
     - **Zašto `agent_id`, a ne `agent_type`:** isti razlog kao u `guard_agent_memory.py`; `agent_type` postoji i na glavnoj niti sesije pokrenute s `--agent`, pa bi hook blokirao korisnika i orkestratora.
     - **Izuzetak `LOG.md`** riješen je dvostruko: strukturno (pravilo gleda samo C++/CMake nastavke) i izrijekom (`DOPUSTENO_KROZ_SHELL = {"LOG.md"}`), da buduće širenje popisa nastavaka ne obori tiho `docs-agenta`.
     - **Načelo: radije propustiti nego lažno blokirati.** Svjesno nepokriveno (u docstringu hooka): `cp`/`mv`/`install` (premještaju gotov sadržaj; `mv` nema zamjenu među alatima), `rm`/`mkdir`, `git checkout`/`git apply`/`patch`/`clang-format -i` (mijenjaju izvore, ali ih ne sastavljaju), skripta kroz stdin bez heredoca, `cd` u neproširenu varijablu, citirana apsolutna putanja s razmakom, sve izvan korijena projekta i pod `build/`, te glavna nit. Ondje detektivni gate ostaje druga linija obrane.
  2. **Dva nova lažna pozitiva u `eval_capture.py`** (treći i četvrti iste obitelji; prva dva: token `2>` kao putanja i prefiks područja bez kose crte).
     - **`cp|mv|install` s više izvora:** stari uzorak pretpostavljao je dva operanda, pa je kod `cp -R a b c d DEST` odredište bio **drugi** operand. Sada je odredište **zadnji** operand segmenta, uz prednost za `-t DEST`; iza mete mora slijediti kraj segmenta.
     - **Razlomljena putanja s razmakom:** putanja repoa sadrži razmake (`5. semestar/AI agenti…`), pa se necitirani fragment lomio i `semestar/AI` ulazio u zapis. Meta koja počinje unutar navodnika, a uvodni navodnik nije pojeden, sada se odbacuje kao nepouzdana.
     - `BASH_WRITE_RES` razdvojen je na `BASH_AUTHOR_WRITE_RES` (naredba sama sastavlja sadržaj) i `BASH_MOVE_WRITE_RES` (premještanje/brisanje); zbroj je isti kao prije, pa zapis i gate vide nepromijenjeno, a hook koristi samo prvi skup.
- **Provjera nad stvarnim podacima:** 3435 naredbi iz zapisa, stara protiv nove logike → **točno 5 razlika, sve uklonjeni lažni pozitivi, nijedan izgubljeni pravi pogodak**. Među njima treći primjerak greške s razmacima te dva dotad neprijavljena (`puštanje` iz `sed` zamjene, `LOCK_EX` iz Python konstante).
- **Testovi:** Python testovi hookova **230 → 313, 0 palih**. `test_bash_targets.py` 12 → 25; novi `test_guard_shell_writes.py` 70 (15 blokiranja, 23 propuštanja, 5 otpornosti na neispravan ulaz). Samotest capturea daje izlaz 0 i nepromijenjen zapis.
- **Otvoreno / sljedeće:**
  - **Hook stupa na snagu tek u sljedećoj sesiji**, jer se `settings.json` učitava pri pokretanju. Testovi ga pokreću izravno kao proces, pa su zeleni neovisno o tome.
  - **CI ne pokreće Python testove hookova**; pokreću se ručno.
  - `docs/AGENTI.md` ažuriran u istom koraku (opis hooka, ograničenja, popis datoteka, broj suitea).

## 2026-12-10 — Faza 12, korak 12.1: Minimalni HTTP server (`lusql --serve`)
- **Što je napravljeno:**
  - Nove datoteke `src/ui/{json,http,server,router,console}.{h,cpp}` i nova statička biblioteka `lusql_ui` (alias `lusql::ui`, PUBLIC `lusql::core`, PRIVATE `lusql::warnings`) koja **ne linka `lusql_cli`**. Cilj `lusql` linka `lusql::cli lusql::ui lusql::core`. Bez vanjskih biblioteka, POSIX socketi, jedan thread.
  - `src/cli/main.cpp`: zastavica `--serve [port]` (zadani port 8765; port 0 = slobodan port koji dodijeli kernel) i redak u usageu. SIGINT/SIGTERM hvata `sigaction` **bez `SA_RESTART`**, da `poll` vrati `EINTR`. Signali se postavljaju samo u `main`, nikad u biblioteci.
  - HTTP podskup: GET i POST, HTTP/1.0 i 1.1, uvijek `Connection: close` (jedan zahtjev po konekciji). Limiti: 16 KiB za zaglavlja, 4 MiB za tijelo, I/O timeout 5 s. Statusi 400/403/404/405/411/413/431/500/501.
  - Router ima samo `GET /` i `/index.html` (privremeni HTML; zamjenjuje ga ugrađeni `index.html` u 12.2), 404, 405 s `Allow: GET` i Host guard: bez `Host` → 400, host koji nije `127.0.0.1` ni `localhost` → 403. CSRF guard i pune rute dolaze u 12.2.
- **Ključne odluke i zašto:**
  - **Sluša samo na 127.0.0.1** (`INADDR_LOOPBACK`), uz `SO_REUSEADDR`. Sučelje izvršava proizvoljan SQL, pa ne smije biti dostupno s mreže.
  - **`serveOne` čeka na `poll`, pa tek onda `accept`**: goli blokirajući `accept` ima utrku sa signalom (signal stigne prije ulaska u poziv i gašenje se ne primijeti).
  - **SIGPIPE po socketu**: `SO_NOSIGPIPE` (macOS) odnosno `MSG_NOSIGNAL` (Linux), bez globalnog `signal(SIGPIPE, SIG_IGN)`, da biblioteka ne mijenja dispoziciju signala cijelog procesa.
  - **`kind` u JSON grešci ovisi o statusu** (`src/ui/server.cpp`): ≥ 500 daje `"internal"`, ostalo `"request"`. Prva verzija je uvijek slala `"request"`; uhvatio ju je test `UiServer.HandlerExceptionGives500`, koji je bio crven dok kod nije ispravljen (test nije oslabljen).
  - **`HttpServer::bindAddress()`** (`getsockname` + `inet_ntop`) dodan zbog dokazivosti: bez njega se testom nije moglo dokazati da server ne sluša na `INADDR_ANY`; provjera peer adrese je slabiji dokaz.
  - Ugrađivanje `index.html` u binarnu datoteku **nije** dio ovog koraka.
- **Testovi:** suite **1914 → 2008 prošlih, 0 palih** (ctest registrira 2010 unosa; 2 su disabled: `AtomicChild.Job`, `CrashChild.Job`; preskočeni su `ulimit_pool` i 9 `Kinds/IdxScan.*`). Novi suiteovi: `UiJson` (19), `UiHttp` (29), `UiUrl` (14), `UiRouter` (10, samo opseg 12.1), `UiServer` (21), nova skripta `tests/ui_serve.sh` (ctest `ui_serve`) i 7 novih provjera u `tests/cli_exit_codes.sh`. Socket testovi rade **bez `fork`a i bez threadova**: `listen(0)` → klijent se spoji preko backloga → `serveOne` obradi → čitanje do EOF-a; razlog je raniji nalaz da goli `fork()` pod ASan-om na macOS-u ubija dijete signalom 9.
- **Poznata ograničenja:**
  - `curl -X POST /` vraća **411**, a ne 405: curl bez tijela ne šalje `Content-Length`, a parser radi prije routera. Dosljedno je HTTP-u, ali je poruka korisniku nepotpuna.
  - Dug upit blokira server (jedan thread, jedan korisnik — prihvaćeno).
  - Preglednici otvaraju spekulativne konekcije koje mogu zauzeti red do I/O timeouta; ublaženo s `Connection: close` i timeoutom od 5 s.
  - `lusql --serve 1234` tumači `1234` kao port, pa se skripta imenovana samim znamenkama ne može tako pokrenuti.
- **Otvoreno / sljedeće:** 12.2 (CSRF guard, pune rute, serijalizacija, ugrađeni `index.html`) i 12.3. README i `docs/` ažuriraju se na kraju faze.
- **Dopuna 12.1 — `--serve` uz `--db <dir>`:** `lusql --serve [port] --db <dir>` radi nad perzistentnom bazom. Pokriveno je automatski odjeljkom „--db + flock" u `tests/ui_serve.sh`: (1) server ispiše adresu i na `GET /` vraća `HTTP/1.1 200 OK`; (2) dok server živi, drugi proces nad istom bazom izlazi s 1 i porukom `is locked by another process` (flock iz faze 11); (3) SIGTERM daje izlaz 0; (4) nakon gašenja `lusql --db <dir>` ponovno otvara bazu (izlaz 0). Kombinacija `--serve` s `--pool` **nije provjerena**.
- **Dopuna — `src/ui/console.{h,cpp}`:** `serveConsole(engine, port, stop, out, err)` spaja `HttpServer` i router i ispisuje adresu; ne postavlja signal handlere (to radi samo `main`), a petlja provjerava zastavicu `stop` između konekcija. Vraća 0 nakon urednog gašenja, 1 ako server ne može slušati.

## 2026-12-10 — Faza 12, korak 12.2: Endpointi i ugrađeni `index.html`
- **Što je napravljeno:**
  - Nove datoteke `src/ui/serialize.{h,cpp}` (Result/plan/shema → JSON), `src/ui/assets.h`, `src/ui/index.html` i `src/ui/embed_file.cmake`. Izmijenjeni `src/ui/router.{h,cpp}` (puni router) i root `CMakeLists.txt` (custom command za ugradnju i novi izvori).
  - Rute: `POST /execute`, `POST /plan`, `GET /tables`, `GET /schema?t=`, `GET /stats`, `GET /` i `/index.html`.
  - `index.html` je u ovom koraku **minimalan**: naslov, `<link rel=icon href="data:,">` i elementi s id-evima `editor`, `run`, `explain`, `file`, `results`, `tables`, `plan`, `stats`, bez JavaScripta. Puni frontend je korak 12.3.
- **Ključne odluke i zašto:**
  - **Tijela POST zahtjeva su sirovi SQL tekst, ne JSON.** Server zato nema JSON parser (manje koda i manja površina za napad); postoji samo writer.
  - **Ćelija je `null` za SQL NULL, inače string iz `toString()`, a ne JSON broj.** JS `JSON.parse` gubi preciznost iznad 2^53 (golden `edge_large_values` ima velike INTEGER-e), `inf`/`nan` nisu valjan JSON, a prikaz ostaje identičan CLI-ju.
  - **SQL greška nije HTTP greška:** `/execute` i `/plan` vraćaju 200 s `{"type":"error",…}`. Statusi 4xx/5xx nose `kind` `"request"` odnosno `"internal"`, imena kojih nema u §12, pa se ne mogu pomiješati s `errorKindName`.
  - **`/execute` izvršava cijelu skriptu** (`splitStatements`) i **nastavlja nakon greške**, kao `runScript`; pozicije grešaka su apsolutne u izvornom tekstu.
  - **`/plan` traži točno jednu naredbu**, inače 400 (`plan takes exactly one statement`).
  - **`/schema` s nepoznatom tablicom daje 404** s `kind:"unknown_table"` (dohvat resursa, ne izvršavanje korisnikova SQL-a).
  - **CSRF guard:** POST bez zaglavlja `X-Lusql-Request: 1` daje 403. POST s `text/plain` tijelom inače je CORS „simple request" koji bilo koja stranica u pregledniku može poslati lokalnom serveru; custom zaglavlje tjera preflight. Redoslijed guarda: Host → path → metoda → CSRF, pa `GET /execute` ostaje 405, a ne 403.
  - **Rezultat se reže na `kMaxResultRows = 10000`** uz polje `"truncated"`; `rowCount` je ukupan broj redaka.
  - **Ugradnja `index.html`:** CMake custom command (`src/ui/embed_file.cmake`) pretvara HTML u bajtni niz, a generirani `.cpp` je u `build/`. Odbijeno: raw string literal (clang pod `-Wpedantic -Werror` javlja `-Woverlength-strings` iznad 65 536 znakova, a `)delim"` u HTML-u bi tiho prekinuo literal) i `configure_file` (izvršava se samo pri configureu, pa izmjena HTML-a ne bi pokrenula rebuild).
- **Testovi:** suite **2008 → 2062 prošlih, 0 palih** (+54). Novi suiteovi: `UiSerialize` 22 (`tests/unit/ui_serialize_test.cpp`), `UiIndexHtml` 4 (`tests/unit/ui_index_html_test.cpp`); `UiRouter` je s 10 narastao na 38.
  - Ugradnja je provjerena **na kopiji stabla u scratchpadu, bez mutacije `src/`**: izmjena `index.html` pokreće regeneraciju i rekompilaciju; `touch` bez promjene sadržaja zbog `ONLY_IF_DIFFERENT` ne pokreće rekompilaciju; prazan ulaz daje `FATAL_ERROR`.
  - **Rubni slučaj nađen testiranjem:** `POST /plan` s neispravnim INSERT-om (krivi broj vrijednosti) vraća `value_count`, a ne `unsupported`, jer binder prvo provjeri broj vrijednosti. `unsupported: plan for INSERT` dobiva se samo uz valjan INSERT.
- **Otvoreno / sljedeće:**
  - **Nestabilan test, nerazriješeno:** jedan `ctest` run tijekom provjere commita 12.1 dao je 1 pali test od 2008, a ime nije uhvaćeno. Serijski ponovljen puni suite i 15 ponovljenih prolaza mrežnih testova (`ui_serve`, `UiServer.*`) nisu to reproducirali. Hipoteza (nije dokazana): dva paralelna `ctest` runa nad istim `build/` direktorijem, a ne stvarna nestabilnost.
  - 12.3: puni frontend (JS) nad ovim endpointima. README i `docs/` ažuriraju se na kraju faze.

## 2026-12-10 — Ispravak: crash testovi koriste `posix_spawn` (nije korak plana)
- **Što je ispravljeno:** unos o fazi 11 (trajna pohrana) tvrdi da crash testovi koriste `fork()` + `execve()` jer goli `fork()` pod ASan-om na macOS-u ubija dijete signalom 9. Taj unos ostaje kao zapis onoga što se tada mislilo; tvrdnja je **nepotpuna**: `execve` ne pomaže, jer dijete gine **prije nego što do `execve` uopće dođe**.
- **Dokaz (test-agent):** macOS crash report `~/Library/Logs/DiagnosticReports/lusql_tests-2026-12-10-202748.ips`, nastao u istom `ctest` pokretanju u kojem je test pao. Polje `asi`: „BUG IN CLIENT OF LIBPLATFORM: os_unfair_lock is corrupt" i „crashed on child side of fork pre-exec"; `exception` je EXC_BREAKPOINT, a roditelj to vidi kao `waitpid` status 9. Stog: `CrashTest::runJob` → `fork` → `libSystem_atfork_child` → `_notify_fork_child` → `os_set_32_ptr_init` → `calloc` → ASan `wrap_calloc` → `StackStore::BlockInfo::Create` → `_os_unfair_lock_lock_slow` → `_os_unfair_lock_corruption_abort`. Isti uzorak nađen je u ukupno 16 crash reportova tog dana, uključujući pokretanja prije rada na fazi 12.
- **Tumačenje:** dijete u atfork handleru zove `calloc`, a ASan-ov `StackStore` lock u tom trenutku drži druga nit roditelja (najvjerojatnije ASan-ova pozadinska nit; to je zaključak iz stoga, ne izravno mjerenje), pa dijete abortira.
- **Popravak** (`tests/persistence/crash_test.cpp`): `runJob` koristi `posix_spawn()` (`<spawn.h>`) umjesto `fork()` + `execve()`. Na macOS-u `posix_spawn` ne izvršava atfork handlere u djetetu, pa se zaključani sanitizerov lock ne može naslijediti. Okolina se i dalje sastavlja u roditelju. Uz to `exitedClean` dekodira status u poruci (`killed by signal N` naspram `exit code N`), jer se sirovi `status 9` prije čitao kao izlazni kod.
- **Rizik:** `killed()` očekuje upravo SIGKILL, a i ovaj je pad bio SIGKILL. Zato je moguće da je neki `crashAndVerify` scenarij u prošlosti prošao jer je dijete poginulo u `fork`-u, a ne na ubrizganoj točki pada. **Nije utvrđeno da se to ikad dogodilo.** `crashAndVerify` ima dodatnu provjeru (journal mora postojati ili ne postojati ovisno o točki) koja to uglavnom hvata, pa je rizik manji, ali se ne može isključiti za provjere bez nje (npr. `runRecovery`/`killed(st)` kod ddl i mid_recovery scenarija).
- **Ispravak ranijeg zaključka:** orkestratorov `git stash` bisect (crash testovi 17/17 bez koraka 12.3, pad s njim) **nije dokaz uzročnosti**. Pad je nasumičan, pa je korelacija bila preslaba za zaključak.
- **Testovi / mjerenja:** pad je nasumičan i rijedak: prije popravka `--gtest_repeat=40` nije pao nijednom, `ctest -R ControlNoCrash` 0/5, `ctest -R CrashTest` 0/15, ali se pad dogodio u 1 od 2 pokretanja punog suitea. Nakon popravka orkestrator je pokrenuo puni suite dvaput: 100% od 2071 oba puta, bez ijednog novog crash reporta (broj reportova ostao 16). Zbog rijetkosti pada to **nije dokaz**, nego indikacija.
- **Otvoreno / sljedeće:** popravak treba potvrditi kroz više punih pokretanja tijekom vremena i na CI-ju (Linux).

## 2026-12-10 — Faza 12, korak 12.3: Frontend (vanilla HTML/JS)
- **Što je napravljeno:**
  - Izmijenjena je **samo** `src/ui/index.html` (minimalan → puni frontend). C++ i CMake nisu dirani, a Engine API nije trebao promjenu.
  - Sve je u jednoj datoteci, inline CSS i JS, **bez vanjskih resursa** (nema CDN-a, fontova ni slika s mreže).
  - Elementi: `#editor` (textarea), `#run` i `#explain` (Ctrl+Enter i Cmd+Enter; izvršava se **selekcija ako postoji**, inače cijeli editor), `#file` (`accept=".sql"`, `FileReader` UTF-8, uklanja BOM), `#results`, `#tables` (`<details>` po tablici, shema se dohvaća lijeno pri prvom otvaranju preko `/schema?t=` + `encodeURIComponent`), `#plan` (`<pre>`), `#stats`.
  - Prikaz: RowSet kao `<table>` (INTEGER i DOUBLE desno, poravnanje iz `columns[].type`; NULL sivo kurzivom), „(N rows)", pri rezanju „showing N of M rows"; `affected` → „N rows affected"; `ok` → „OK"; SQL greška → crveni blok s `kind`, porukom i pozicijom. Greške zahtjeva (4xx/5xx, mrežni ispad, neparsabilan odgovor) prikazuju se istim crvenim blokom.
  - Nakon svakog `/execute` osvježavaju se `/tables` i `/stats`; gumbi su onemogućeni dok zahtjev traje.
- **Ključne odluke i zašto:**
  - **DOM se gradi samo kroz `createElement` i `textContent`.** Nema `innerHTML`, `outerHTML`, `insertAdjacentHTML`, `eval(` ni `document.write`: podaci iz baze ulaze u DOM, pa je `textContent` jedina sigurna putanja.
  - **Plan se ne parsira na klijentu**, nego ide u `<pre>` kao `textContent`. Parsiranje bi dupliciralo znanje o formatu plana iz §6 i prekršilo §11 (logika nije u sučelju).
  - **Popravak tijekom koraka:** `run()` briše `#plan`, a `explain()` briše `#results` i `#plan`. Prije toga je uz svježe rezultate ostajao plan **prethodnog** upita bez oznake da je zastario, pa se mogao pročitati kao plan prikazanog upita.
  - **Pozicije grešaka pri izvršavanju selekcije su relativne na selekciju**, a ne na cijeli editor, jer `/execute` ne prima pomak. Svjesna odluka: mijenjanje HTTP ugovora zbog toga nije opravdano u ovom koraku.
- **Testovi:** suite **2062 → 2071 prošlih, 0 palih** (+9). `UiIndexHtml` je s 4 narastao na 13 testova; `tests/ui_serve.sh` provjerava da tijelo `GET /` sadrži svih 8 id-eva (dokaz da se poslužuje **ugrađena** verzija, a ne datoteka s diska). Statičke provjere nad ugrađenim `indexHtml()`: odsutnost zabranjenih konstrukcija i vanjskih resursa (`src=`, `@import`, `stylesheet`, `url(`, `new Function`, `XMLHttpRequest`), točno jedan `<script>` i jedan `<style>`, svih 8 id-eva točno jednom, prisutnost ugovornih uzoraka (`X-Lusql-Request`, rute, `encodeURIComponent`, `readAsText`, `0xFEFF`, `ctrlKey`/`metaKey`, `selectionStart`) te da `run`/`explain` brišu elemente **prije** slanja zahtjeva.
- **Poznata ograničenja (važno):**
  - **Ponašanje sučelja u pregledniku nije izvršeno ni vidjeno.** Nijedan agent nije pokrenuo JS. Statički testovi dokazuju samo da su uzorci prisutni u izvoru, **ne** da sučelje radi.
  - **Neprovjereno:** renderiranje tablica, grešaka i plana; Ctrl/Cmd+Enter; selekcija; `FileReader` i uklanjanje BOM-a; `<details>` i lijeni dohvat sheme; izgled i CSS; `disabled` stanje gumba; radi li inline `<script>`/`<style>` unutar CSP-a koji server šalje.
- **Otvoreno / sljedeće:** ručnu provjeru u pregledniku mora napraviti korisnik. README i `docs/` ažuriraju se na kraju faze.

## 2026-12-10 — Faza 12, korak 12.4: UI sloj bez logike enginea (mehanička provjera ovisnosti)
- **Što je napravljeno:** u `tests/CMakeLists.txt` dodana su četiri ctesta po obrascu postojećih `*_deps` parova, svi preko `tests/check_module_deps.cmake`:
  - `ui_deps`: `DIR=src/ui`, `ALLOWED` prazno, `ALLOWED_PREFIXES=ui/|lusql/`. UI ne smije uključiti ni `cli/`.
  - `ui_deps_selftest` nad `tests/fixtures/deps/ui_bad/bad.h`, `PASS_REGULAR_EXPRESSION "ui krši ovisnosti: 3 nedopuštenih includea"`.
  - `cli_deps`: `DIR=src/cli`, `ALLOWED_PREFIXES=cli/|lusql/|ui/`.
  - `cli_deps_selftest` nad `tests/fixtures/deps/cli_bad/bad.h`, ista mehanika.
- **Ključne odluke i zašto:**
  - **Tekstualna provjera, a ne linker:** `lusql_core` je statička biblioteka internih simbola, pa bi include internog headera prošao link bez greške. Bez ovih testova invarijanta §11 (UI samo poziva `engine.execute()` / `explain()` i serijalizira `Result`) ne bi bila mehanički branjena.
  - **Negativni dokaz ne mutira `src/`:** oba selftesta rade nad trajnim fixtureima. `ui_bad/bad.h` sadrži nedopuštene `executor/select.h`, `common/compare.h`, `cli/format.h`; `cli_bad/bad.h` sadrži `executor/select.h`, `common/compare.h`, `engine/ddl.h`. Uz njih su dopušteni includeovi koji se ne smiju brojati.
  - **Stvarno stanje (grep):** `src/ui/*` (13 datoteka) uključuje samo `ui/` i `lusql/`; `src/cli/*` (5 datoteka) samo `cli/`, `lusql/` i `ui/`. Nema prekršaja.
- **Testovi:** suite **2071 → 2075 prošlih, 0 palih** (+4). `ctest -R deps` daje 17/17, uključujući 13 postojećih parova.
- **Otvoreno / sljedeće:** vidi zaključak faze ispod.

### Zaključak faze 12 — Grafičko sučelje (§11)
- **Opseg:** 4 koraka, 4 commita, uz zaseban popravak testne infrastrukture (`84aa28b`, `posix_spawn`). Suite je kroz fazu narastao **1914 → 2075**.
- **Rezultat:** web konzola `lusql --serve [port]` nad POSIX socketima bez ijedne vanjske ovisnosti, šest HTTP ruta, vlastiti JSON serijalizator, ugrađeni `index.html` i frontend u vanilla JS-u. UI sloj ne sadrži logiku enginea, što sada brane `ui_deps` i `cli_deps`.
- **Najvažnije otvoreno: ponašanje sučelja u pregledniku nije izvršeno ni vidjeno ni u jednom koraku.** Nijedan agent nije pokrenuo JS; statički testovi dokazuju samo da su uzorci prisutni u izvoru. Ručnu provjeru mora napraviti korisnik: `./build/lusql --serve`, pa otvoriti ispisanu adresu.
- **Ostalo otvoreno:**
  - Popravak `posix_spawn` treba potvrdu kroz više punih pokretanja i na Linux CI-ju.
  - Pozicije grešaka pri izvršavanju selekcije relativne su na selekciju, ne na cijeli editor.
  - ~~`ulimit_pool` još nije izvršen ni na jednoj stvarnoj konfiguraciji (naslijeđeno iz faze 11).~~ **Ispravak (2026-12-12, korak 13.2):** netočno. CI run 48894683868 (main, 2026-12-11) pokazuje Passed na `linux-gcc (Release)` i `linux-clang (Release)`; test se preskače samo lokalno (macOS, Debug/ASan).
  - README i `docs/` ažuriraju se u fazi 13 (korak 13.4).

## 2026-12-11 — Izvan plana (chore/eval-gatevi): ispravci gateova mjernog sustava
- **Povod:** nakon zatvaranja faze 12 pokrenut je `/uci`. **Prema izvještaju learn-agenta** (izvor: izvještaj, ne kod ni PLAN.md) analizirano je 315 poziva subagenata (broj poziva koje izvještaj spaja po `agent_id`, ne broj redaka u `runs-2026-12.jsonl`) i **nema nijednog kandidata za lekciju**: nijedan obrazac ponašanja nije dosegnuo prag, a dva koja su se približila bila su greške mjerenja, a ne ponašanja agenata. Zato u `agent-memory` nije upisano ništa. Isti izvještaj navodi tri gatea koji padaju lažno, zbog alata. **Odluka korisnika:** četiri zahvata (točke 1–4); točka 5 zatvorena je usput, uz njegovo odobrenje.
- **Što je napravljeno i zašto:**
  1. **Raščlanjivanje bash naredbi (`.claude/tools/eval_report.py`).** Stari kod cijepao je naredbe po razmaku pa su nastajale lažne mete pisanja: `cmake` i `semestar/AI` (razmaci u putanji repoa) te `as` (fragment citiranog `grep` uzorka). Uvedeni su `shlex` sloj (`_tokeni`, `_segmenti`, `_izdvoji_subst`) i `fantomske_mete()`, koja odbacuje zabilježenu metu ako se u naredbi nigdje ne pojavljuje na mjestu mete. Pravilo je konzervativno: meta koja se ne spominje ili dolazi iz rezane naredbe ostaje. Pravi uzrok mete `cmake` bio je `cp -R … $S/neg/`, gdje je stari kod uzimao drugi operand umjesto zadnjeg kao odredište. **Slojevi:** taj popravak (odredište je zadnji operand) je ranije napravljen u hooku `eval_capture.py` i ovaj diff ga ne dira; ova promjena samo omogućuje da `fantomske_mete()` tu metu odbaci i u već zatečenim zapisima.
  2. **Što je „čitanje" u izuzetku `samo_git_provjera`.** Gate „test-agent nije pokrenuo nijedan test" padao je na runovima koji su bili čista provjera commita ili PR-a. Sada se priznaju `gh run watch/view/list`, `gh pr view/list/checks/diff/status`, `gh api` bez zastavica koje mijenjaju stanje, test-izrazi `[ "$(git …)" = … ]`, `for` petlje, dodjele iz supstitucije i filtri. **Ne priznaju se** `gh run rerun`, `gh pr merge/create`, `gh api -X POST` ni `git push`.
     - **`awk` i `sed` su interpreteri, ne filtri:** primaju program pa ga mogu i izvršiti. Zato svaki ima vlastitu whitelist funkciju: `_sed_cita` + `_SED_SKRIPTA_RE` odbija `-i`, `w` i GNU naredbu `e` (izvršava ljusku); `_awk_cita` odbija `|`, `>`, `system(`, `getline`, `close(`, `ENVIRON` i `-f`.
     - **Tiha zamka koja je time zatvorena:** provjera se prije radila nad tekstom kojem su ispražnjeni dvostruki navodnici (zbog `"Co-Authored-By: … <noreply@anthropic.com>"`), pa se skripta u dvostrukim navodnicima nije vidjela.
     - **Uvjeti izuzetka koje treba znati:** (a) run mora sadržavati barem jednu `git`/`gh` naredbu, inače izuzetak ne vrijedi; (b) backtick supstitucija (`` ` ` ``) odbija izuzetak u cijelosti (sadržaj se ne provjerava), dok se `$( … )` provjerava iznutra. Čitajući filtar sam po sebi ne daje izuzetak.
     - **`case` je neraščlanjiv:** `_segmenti` reže po `;`, pa bi tijelo `case` grane ostalo nepogledano.
  3. **Vlasništvo područja (`areas.json`).** `CLAUDE.md` je dodan u područje docs-agenta. `.github/` **namjerno nema vlasnika**: mijenja se samo kroz `/commit-orkestrator`, pa je pad gatea „područje" na izmjeni CI-ja točan signal, a ne šum. Napomena je ključ `_github` (ključeve s `_` alat filtrira).
  4. **Pravilo u `.claude/skills/orkestrator/SKILL.md`:** paralelni agenti ne dijele build direktorij, svaki dobiva svoj (`build/<ime-agenta>`). Povod: tijekom provjere commita **12.1** jedan je ctest run dao 1 pali test od 2008, a ime testa nije uhvaćeno (vidi unos za 12.1). Vjerojatan uzrok je paralelno građenje i testiranje dvaju agenata u istom `build/` direktoriju; to je **hipoteza, nije dokazano**. Pravilo ostaje kao odluka neovisno o tome je li uzrok dokazan.
  5. **Zatečene rupe zatvorene usput** (izvan izvornog naloga, korisnik je odobrio): `git -c core.pager='touch f' log`, `-c alias.x='!…'` i `git grep -Oless` / `--exec-path` / `--upload-pack` priznavali su se kao čitanje i prije ovih izmjena. Sada padaju.
- **Testovi:** `.claude/hooks/tests/test_gate_izuzeca.py` narastao je sa 189 na 295 testova, svi prolaze. Pali gateovi nad zatečenim zapisima: **37 → 30** (šest ukida alat, sedmi `areas.json` kroz `CLAUDE.md`). C++ suite nije dirnut.
  - **Zašto alat danas ispisuje 31, a ne 30:** razlika je jedan noviji run. Test-agent je pri ispitivanju guard hooka pokušao upisati `zz_probe_guard.cpp` u korijen repoa i pao mu je gate „područje". Hook je upis blokirao i datoteka nikad nije nastala; gate pada na zabilježeni pokušaj. Nije riječ o regresiji ovih izmjena.
- **Otvoreno (poznata preostala ograničenja, svjesno ostavljena):** izuzetak `samo_git_provjera` i dalje priznaje process substitution (`cat <(touch f)`, `git diff <(touch f) x`) i `git ls-remote "ext::touch f"`. Obje rupe postoje otprije i korisnik je odlučio da se sada ne diraju. Ozbiljnost je niska: izuzetak se koristi na jednom mjestu (gate „testovi pokrenuti" za test-agenta) i samo pretvara FAIL u „nije mjereno"; ne zaobilazi gate „područje" ni gate pisanja kroz shell. Opisano i u `docs/AGENTI.md`, §6.

## 2026-12-12 — Faza 13, korak 13.1: `lusql_bench` (mjerenje indeksa, §8)
- **Što je napravljeno:**
  - `bench/bench_main.cpp`: cijela implementacija zamijenila je placeholder od 9 redaka; koristi samo `lusql/...` i std headere. Root `CMakeLists.txt` nije mijenjan, cilj `lusql_bench` postoji od faze 1.
  - Tablice od 10 000 i 100 000 redaka, zagrijavanje, N ponavljanja, medijan vremena i ispis tablice ubrzanja za tri upita: `WHERE id = K` (HASH), `WHERE age BETWEEN 40 AND 41` (BTREE) i, informativno, `WHERE age BETWEEN 0 AND 49` (BTREE, ~50 % redaka).
  - CLI: `--rows` (ponavljajući, najmanje 100, zadano 10000 i 100000), `--reps` (zadano 31), `--warmup` (zadano 5), `--help`. Exit kodovi: 0 / 1 (greška enginea ili provjere točnosti) / 2 (krivi argumenti). Na stderr upozorava kad nije Release build ili kad je sastavljen s AddressSanitizerom, ali ne odbija rad.
  - `tests/CMakeLists.txt`: tri nova ctesta; nova datoteka `tests/bench_exit2.cmake`.
- **Ključne odluke i zašto:**
  - **Zasebna tablica `bench_seq` umjesto `DROP INDEX`.** Parser `DROP INDEX` odbija kao `unsupported` (`src/sql/parser.cpp`), pa ta varijanta otpada. Neovisno o tome, zasebna tablica je poštenija: obje varijante mjere se nad istim stanjem, isprepleteno, bez asimetrije zbog gradnje i rušenja indeksa između mjerenja; podaci su identični jer dolaze iz istog generatora.
  - **Mjeri se cijeli `execute()`** (tokenize, parse, bind, plan, execute). Engine nema keš plana, pa svaki poziv radi sve iznova. Kod `id = K` fiksni trošak parsiranja dominira indeksiranom stranom, pa je izmjereno ubrzanje **donja granica**, a ne precijenjeno.
  - **Generator je `std::mt19937_64` sa sjemenom 20261212, bez `std::uniform_int_distribution`.** Izlaz distribucije definira implementacija (libc++ i libstdc++ se razlikuju), pa očekivani brojevi redaka ne bi bili prenosivi; izlaz `mt19937_64` je standardiziran.
  - **Metodologija:** zagrijavanje 5, N = 31 (neparno, pa je medijan jednoznačan), medijan preko `std::nth_element` (ne prosjek), `std::chrono::steady_clock`, µs. Mjerenja su isprepletena (idx, seq, idx, seq…) da drift frekvencije i termika pogode obje strane jednako. Osam eq ključeva rotira se po uzorcima. SQL stringovi grade se izvan mjerenog intervala; `volatile gSink` sprječava eliminaciju.
  - **Provjera točnosti je uvjet za exit 0 i radi se prije mjerenja.** Plan mora sadržavati `IndexScan(bench_idx, bench_idx_id` odnosno `IndexScan(bench_idx, bench_idx_age`, a seq varijanta `SeqScan(bench_seq)`, čime se jamči da se mjeri ono što se tvrdi. Zatim se uspoređuju `columns`, multiskup redaka (sortirani parovi id/age) i očekivani broj redaka. To je ujedno izvršna provjera invarijante §8: upit preko indeksa i preko punog scana vraća identične retke.
  - **INSERT pa tek onda `CREATE INDEX`**, čime se usput ispituje i zahtjev §8 da se indeks gradi iz postojećih redaka. Punjenje je u batchevima od 1000 redaka.
  - **ctest nikad ne provjerava ubrzanje, samo točnost.** Vremena nisu deterministička, a u Debug+ASan buildu su i besmislena. Benchmark zato ne ide ni u golden testove.
- **Rezultati** (Darwin arm64, Apple clang 21.0.0 (clang-2100.4.1.1); naredba `cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release && cmake --build build/release --target lusql_bench && ./build/release/lusql_bench`; doslovni stdout):
  ```
  lusql_bench 0.1.0  build: Release  sanitizers: off  warmup=5 reps=31
  load: 10000 rows x2 tables in 20.0 ms, CREATE INDEX x2 in 2.6 ms
  load: 100000 rows x2 tables in 116.6 ms, CREATE INDEX x2 in 21.3 ms

  rows     query                            rows_out  seq_median_us  idx_median_us   speedup
  10000    id = K (HASH)                           1          584.6            2.8    209.4x
  10000    age BETWEEN 40 AND 41 (BTREE)         206          653.6           17.0     38.4x
  10000    age BETWEEN 0 AND 49 (BTREE)         5025          732.0          389.7      1.9x
  100000   id = K (HASH)                           1         4852.8            3.7   1308.7x
  100000   age BETWEEN 40 AND 41 (BTREE)        1912         5777.8          160.2     36.1x
  100000   age BETWEEN 0 AND 49 (BTREE)       49961         7020.1         4035.1      1.7x
  (min us seq/idx: 10000/id:553.6/2.6 10000/age:621.6/16.0 10000/age:721.1/387.5 100000/id:4542.8/3.1 100000/age:5670.7/132.9 100000/age:6941.9/4014.8)
  checksum: 4111632
  ```
  - Treći redak po n (`BETWEEN 0 AND 49`, ~50 % redaka) je **informativan**: pokazuje gdje se indeksni raspon prestaje isplatiti (1.9x i 1.7x). Nije predmet nijednog testa ni tvrdnje.
- **Testovi:** suite **2075 → 2078 prošlih, 0 palih** (+3). Debug build (ASan/UBSan, `-Werror`): nula upozorenja. `ctest -N` nabraja 2080 testova, a ctest run javlja `out of 2078`; razliku čine točno 2 disabled testa, `AtomicChild.Job` i `CrashChild.Job` (GoogleTest `DISABLED_` pomoćni testovi koje pokreću drugi testovi, pa se nikad ne izvršavaju sami). Zaglavlje `out of N` isključuje disabled, a uključuje preskočene. Preskočenih je 9: 8 iz obitelji `Kinds/IdxScan.*` (varijante nad `Hash`, plus `RangeOnHashThrowsInternalOnOpenNotOnConstruction/BTree`) i `ulimit_pool`; nijedan nije pao. Pribraja li ctest preskočene u broj „passed", iz sažetka nije utvrđeno. Novi ctestovi:
  - `bench_smoke`: `lusql_bench --rows 2000 --reps 3 --warmup 1` u Debug+ASan buildu, provjerava samo exit kod 0.
  - `bench_badargs`: `--rows abc` mora ispisati "needs a non-negative integer".
  - `bench_badargs_exit`: poseban test za exit kod 2, kroz `tests/bench_exit2.cmake`. Dva testa jer `PASS_REGULAR_EXPRESSION` zamjenjuje provjeru exit koda, a `WILL_FAIL` bi prihvatio i exit 1.
- **Odstupanja od plana:**
  - Zaglavlje ispisuje "non-Release" umjesto "Debug". Program razlikuje isključivo je li definiran `NDEBUG` (`kRelease` u `bench/bench_main.cpp`): "non-Release" znači da `NDEBUG` nije definiran (dakle Debug), dok se `Release` i `RelWithDebInfo` (CMake i za njega definira `NDEBUG`) oba prikazuju kao "Release". (Ranija verzija ovog unosa krivo je navodila da se RelWithDebInfo prikazuje kao "non-Release".)
  - Dodan je treći ctest (`bench_badargs_exit`) umjesto predviđena dva.
  - Uzorak je jedan `execute()`; prelazak na 16 execute-a po uzorku nije bio potreban jer je eq indeks stabilan (min 2.6 µs naspram medijana 2.8 µs).
  - Redak `load:` ide prije tablice, ne ispod nje.
  - Opcionalni ctest za tekstualnu provjeru includea u `bench/` nije dodan.
- **Otvoreno / sljedeće:** benchmark mjeri samo `InMemoryStorage`; `PersistentStorage` (buffer pool, I/O) namjerno nije mjeren jer bi dodao šum i izlazi izvan opsega koraka. Ubrzanje se ne provjerava automatski, nego ručno u Release buildu.

## 2026-12-12 — Faza 13, korak 13.3: `demo/demo.sql` (demo skripta, §16)
- **Što je napravljeno:**
  - `demo/demo.sql` (370 redaka): izvršava se kao `./build/lusql demo/demo.sql`, izlazni kod 0.
  - `demo/demo-plan.txt` (98 redaka): ulaz za REPL, izvršava se kao `./build/lusql < demo/demo-plan.txt`, izlazni kod 0.
  - `tests/demo_golden.sh` (nova), `tests/golden_demo/demo.out` (237 redaka, 3903 B), `tests/golden_demo/demo-plan.out` (63 retka, 1493 B) i blok u `tests/CMakeLists.txt`.
  - Pokrivene su sve stavke koraka: DDL (`CREATE TABLE`, `ALTER TABLE ADD COLUMN` s dokazom da stari redak daje NULL, `CREATE INDEX` HASH i BTREE, `DROP TABLE`, `DROP TABLE IF EXISTS`), DML (višeredni i jednoredni `INSERT`, `UPDATE`, `DELETE`, uključujući 0 pogođenih redaka), podržani oblici SELECT-a, JOIN s 3 tablice po fixtureu §14, NULL logika, indeksi + `.plan`, greške.
  - Greške (§12): `include/lusql/error.h` ima 14 vrsta, demo pokriva 12, sve koje se mogu izazvati iz SQL-a. Nepokrivene su `Corrupt` (oštećeni podaci na disku) i `Internal` (kršenje invarijante enginea); nijednu ne izaziva korisnički SQL.
  - Poklapanje s §14 provjereno: `age > 30` daje Cy; `age = 30` Ada, Zoe; `age <> 30` Cy; `IS NULL` Ben (demo dodaje i Di s NULL); `id = 999` 0 redaka; JOIN 2 tablice Ada–Zagreb, Ben–Zagreb, Cy–Split; JOIN 3 tablice Ada–Zagreb–50, Ada–Zagreb–20, Cy–Split–99; `age >= 30` s BTREE Ada, Cy, Zoe; `UPDATE users SET age = 'x'` daje grešku tipa uz 0 promijenjenih. `.plan` izlazi doslovno odgovaraju §14: `IndexScan(users, idx_users_id, id = 1000)` i `SeqScan(users) + Filter`.
- **Ključne odluke i zašto:**
  - **`.plan` ne radi u script modeu, zato dvije datoteke.** Empirijski: `.plan` u `.sql` datoteci daje `error: parse error at line N, column 1: unexpected '.'`. Meta-naredbe postoje samo u REPL-u (`src/cli/repl.cpp`), a REPL čita stdin. Umjesto da se „indeksi + `.plan`" pokrije samo komentarom, `demo/demo-plan.txt` ide kroz stdin pa je `.plan` stvarno izvršen, a ne samo opisan.
  - Meta-naredbe koje stvarno postoje (provjereno u `src/cli/repl.cpp`): `.help`, `.tables`, `.schema <table>`, `.plan <sql>`, `.stats`, `.exit`. U in-memory modu `.stats` ispisuje `stats: in-memory storage (no buffer pool)`.
  - Komentari u REPL ulazu: `--` prolazi, `#` ne (daje `parse error … unexpected character '#'` i pojede idući redak). Zato se koristi samo `--`.
  - **Nepodržane konstrukcije prikazane su kao namjerne greške, nikad kao radni primjeri.** §4 stavlja `ORDER BY`, `LIMIT`, `DISTINCT`, `GROUP BY`, agregate, outer join, aritmetiku i constraints izvan opsega, uz nalog da ih parser odbije jasnom greškom. Demo svaku takvu naredbu označava „NAMJERNA GREŠKA" i prikazuje stvarnu poruku s pozicijom, npr. `error: unsupported at line 267, column 8: aggregate functions`.
  - **Nezatvoren string guta ostatak ulaza**, pa je ta greška namjerno zadnja naredba u skripti; inače bi se sve iza nje izgubilo. Script mode nastavlja nakon greške (provjereno) i vraća 0, pa ostale greške smiju biti usred skripte.
  - **Golden test umjesto povjerenja u komentare.** Izlaz obiju skripti je deterministički i bez vremena, pa dva golden testa uspoređuju stdout+stderr bajt po bajt. Povod je stvaran: provjera je našla tri komentara koji su tvrdili rezultat različit od stvarnog izlaza: (1) tvrdnja o „1 redu" gdje su stvarno 2; (2) komentar koji je obećavao plan self-joina u `demo-plan.txt`, a njega ondje nije bilo (riješeno tako da je `.plan` za self-join stvarno dodan); (3) netočan redoslijed „Ada, Cy, Zoe, Ben" umjesto stvarnog „Ada, Zoe, Ben, Cy", što je posljedica stabilnih RID-ova (Ben i Cy ponovno su umetnuti na kraj, retci se ne preslaguju). Sva tri su ispravljena; usput je dodan i primjer odbijanja agregatne funkcije. Demo je dokument koji stari tiho, a golden test to pretvara u pad testa.
  - Skripte se ne kopiraju u `tests/`: `demo/demo.sql` i `demo/demo-plan.txt` ostaju jedini primjerci, a test ih referencira na njihovoj lokaciji. `tests/golden/run_golden.sh` ne podržava stdin, pa nije proširen nego je `tests/demo_golden.sh` napravljen po njegovom obrascu.
  - Regeneracija: `cmake --build build --target demo-golden-update`. Target nije vezan uz build ni uz `ctest`, pa test ne može proći samo zato što se nešto automatski regeneriralo.
- **Testovi:** suite **2078 → 2080 prošlih, 0 palih** (+2: `demo_golden_script`, `demo_golden_repl`). Determinizam: svaka skripta pokrenuta 3 puta, svi izlazi bajt-identični (`cmp`), svi izlazni kodovi 0. Dokazano je i da test može pasti: u `demo.out` je dopisan znak, test je pao s diffom, pa je datoteka vraćena bajt-identično. U očekivanim izlazima nema apsolutnih putanja (`grep -c -E '/Users|/private|/tmp|strumbi'` daje 0).
- **Poznata ograničenja:** `demo-plan.out` sadrži REPL banner `lusql 0.1.0 - SQL engine`, pa će `demo_golden_repl` pasti kad se promijeni verzija projekta, dok se ne pokrene `demo-golden-update`.
- **Otvoreno / sljedeće:** koraci su rađeni paralelno pa je 13.3 zapisan prije 13.2; korak 13.2 ovdje nije zaključen.

## 2026-12-12 — Faza 13, korak 13.2: pregled pokrivenosti zahtjeva (`docs/POKRIVENOST.md`)
- **Što je napravljeno:** engine-agent je prošao tablicu sljedivosti iz PLAN.md i svaku tvrdnju §1–§16 rastavio na provjerljive stavke, čitanjem **koda i testova** (ne dokumentacije) uz pokretanje postojećih binarki. Rezultat je zapisan u novom `docs/POKRIVENOST.md` (legenda ✅/🟡/❌, tablica po svakom §, sažetak, "Poznata ograničenja", "Što ide u korak 13.4"). Stanje: commit `38c7345`.
- **Brojke:** 173 tvrdnje, **165 ispunjenih, 8 djelomičnih, 0 neispunjenih**. Djelomične: 1.8, 2.4, 4.10, 9.16, 11.2, 11.3, 11.4, 15.12. Stavka 16.4 (demo) bila je 🟡 dok demo nije bio commitan; nakon 13.3 (`38c7345`) je ✅, pa je u dokumentu 165/8, ne 164/9.
- **Stvarne rupe:** (1) SELECT materijalizira cijeli rezultat u `SelectResult.rows` (1.8, 9.16, 15.12); (2) web UI nikad nije pokrenut u pregledniku, JS je provjeren samo statički (11.2–11.4); (3) DELETE nad `InMemoryStorage` nema kompenzaciju u apply fazi (4.10), test ne postoji; (4) DOUBLE nema decimalnih literala (2.4, opcionalno po zahtjevu); (5) `ulimit_pool` dokazuje da memorija ne raste nekontrolirano, ne "podatke veće od memorije" (15.12); (6) kill-testovi su `raise(SIGKILL)` na determinističkim točkama, ne vanjski kill (9.14, ✅ uz napomenu).
- **Ključne odluke:** rezultat ide u novi `docs/POKRIVENOST.md`, a ne u PLAN.md (odluka korisnika). Materijalizacija SELECT-a **ostaje kao svjesno ograničenje, bez promjene javnog API-ja**; upisat će se u `docs/ARHITEKTURA.md` §5 u koraku 13.4 (odluka korisnika). Statusi su preneseni iz nalaza engine-agenta bez promjene.
- **Ispravak ranije netočnosti:** u zaključcima faza 11 i 12 stajalo je da `ulimit_pool` "još nije izvršen ni na jednoj stvarnoj konfiguraciji". Netočno: CI run 48894683868 (main, 2026-12-11) prošao je na `linux-gcc (Release)` i `linux-clang (Release)`; preskače se samo lokalno (macOS, Debug/ASan). Tvrdnje su precrtane i uz njih je dopisan ispravak; ostatak zaključaka ostao je netaknut.
- **Nesuglasja dokumentacije i koda (popis ide u 13.4, ovdje se ne ispravljaju):** `docs/ARHITEKTURA.md:46` (datoteka `lock` se koristi), `docs/ARHITEKTURA.md:258-262` (postoji `Engine::persistent`), `README.md:65-84, 98, 129` (zastarjele oznake faza), ARHITEKTURA ne opisuje slojeve pipelinea, odluka o NULL-u u indeksu nije u `docs/`, `include/lusql/result.h` ("streaming je pitanje za fazu 11/13"), PLAN.md 11c (`fork()`+`kill -9` naspram `posix_spawn`+`raise(SIGKILL)`). Za test-agenta: zastarjeli komentar u `tests/unit/persistent_storage_test.cpp:1266-1272`.
- **Testovi:** nisu dodani ni mijenjani; korak je dokumentacijski.
- **Otvoreno / sljedeće:** korak 13.4 (README i `docs/` prema popisu iznad); ispravak komentara u `persistent_storage_test.cpp` (test-agent). PLAN.md nije dirnut, kućicu označava orkestrator.

## 2026-12-12 — Faza 13, korak 13.4: dovršetak dokumentacije (README, ARHITEKTURA, JEZIK, GRAMATIKA)
- **Što je napravljeno:**
  - `README.md` prepisan: build (Debug + sanitizeri zadano, Release u `build/release`), testovi, tablica načina pokretanja (REPL, `lusql demo/demo.sql`, `lusql < demo/demo-plan.txt`, `--serve`, `--db`/`--pool`, `lusql_bench`), primjeri, popis podržanog i izvan opsega, poznata ograničenja, pokazivači na `docs/GRAMATIKA.md` i `docs/POKRIVENOST.md`. Uklonjene su zastarjele oznake „Planirano, faza 10/11/12/13", „Placeholder" i „Zasad samo version.cpp" te tvrdnja „Status: Faza 1".
  - `docs/ARHITEKTURA.md`: naslov i uvod preustrojeni u Dio A (pipeline) i Dio B (trajna pohrana, dosadašnji odjeljci 1–6 s nepromijenjenom numeracijom). Dodano: A.1 slojevi (Tokenizer → Parser → Analyzer/Binder → Planner → Executor, uz Catalog i StorageEngine), A.2 invarijante, A.3 odluka o NULL-u u indeksu.
  - Ispravljene netočnosti: (1) datoteka `lock` se **koristi** (`flock` u `PersistentStorage::open`, test `PersistentOpenTest.LockFileIsCreatedAndNeverRemoved`); (2) odjeljak 4.7 opisivao je `Engine::persistent` kao nepostojeći, a on postoji i redoslijed pokretanja je prepisan prema `src/engine/engine.cpp`; (3) stvarni mehanizam testa pada (`posix_spawn` + `raise(SIGKILL)` u `fault::crashPoint`) umjesto `fork()` + `kill -9` iz PLAN.md 11c; PLAN.md nije mijenjan.
  - `docs/JEZIK.md`: uklonjeno „npr. 64 stranice" (zadano je 256), „planirani" testovi i „planirano, faza 7" za AST; benchmark i POSIX ovisnost točno opisani.
  - `docs/GRAMATIKA.md` nije mijenjan: provjerena su imena izvornih datoteka i opis ograničenja (decimalni literali, `IS TRUE`, dubina izraza) i poklapaju se s kodom.
- **Ključne odluke i zašto:**
  - **Odluka o NULL-u u indeksu** (§8 traži dokumentiranu odluku): NULL i NaN se ne upisuju u indeks (`src/index/index.h`, `value_key.cpp`). Posljedica je da `IS NULL` uvijek ide preko SeqScan; provjereno izvršavanjem: uz BTREE indeks plan `WHERE a IS NULL` je `SeqScan(t) + Filter`, a `WHERE a = 5` `IndexScan(t, i, a = 5)`.
  - **Materijalizacija SELECT-a je zapisana kao svjesno ograničenje** u ARHITEKTURA §5 (odluka korisnika). `executor::runSelect` skuplja cijeli rezultat u `RowSet`; „podaci veći od memorije" vrijedi za skeniranje stranica, ne za veličinu rezultata. Streaming bi tražio kursor u `Result` i promjenu javnog API-ja (CLI, web konzola, većina testova), pa je to opseg nove faze.
  - **DELETE nad `InMemoryStorage` nema kompenzaciju u apply fazi** (`src/executor/dml.cpp`, odluka iz faze 9); sada je to navedeno u ARHITEKTURA A.2 uz upozorenje da test ne postoji (POKRIVENOST 4.10). Nad `PersistentStorage` neuspjelu naredbu poništava rollback journal.
  - Prvi nacrt opisa testa pada tvrdio je da svi testovi pada koriste `posix_spawn`; provjerom koda utvrđeno je da `db_dir_atomic_test.cpp` koristi `fork()` + `execve()`, pa je tekst ispravljen prije commita.
  - U README-u je izričito navedeno što **nije** provjereno: web konzola je pokrenuta i ugašena, ali ne i otvorena u pregledniku; prompt `lusql> ` iz primjera potvrđen je u izvornom kodu (`repl.cpp`), ne izvršavanjem u terminalu (ispis naredbi izvršen je kroz stdin).
- **Testovi:** nisu dodani; korak je dokumentacijski. `ctest --test-dir build/docs-agent`: 100% prošlo od 2080 (uz preskočene `ulimit_pool` i dio parametriziranih `IdxScan` testova). Naredbe iz README-a stvarno izvršene u `build/docs-agent`: `lusql demo/demo.sql` (izlaz 0), `lusql < demo/demo-plan.txt` (0), `lusql --db <dir>` s ponovnim otvaranjem (podaci preživjeli; direktorij sadrži `1.tbl`, `catalog.bin`, `lock`), `--db ... --pool 16`, druga instanca na istom direktoriju (`error: internal error: storage: database ... is locked by another process`, izlaz 1), `--pool 4` (izlaz 2), `--serve 0` (ispisao URL, izlaz 0 na SIGINT), `lusql_bench` u Releaseu (`build/docs-agent/release`) i u Debugu (ispisuje upozorenje da brojke nisu mjerodavne).
- **Otvoreno / sljedeće:** u prvom nacrtu ARHITEKTURA §5 tvrdio je da je materijalizacija SELECT-a „izmjerena" (preuzeto iz teksta naloga); to je bilo netočno, jer je ograničenje utvrđeno čitanjem koda, ne mjerenjem. Formulacija je ispravljena u „utvrđeno pregledom koda i svjesno prihvaćeno". Zastarjeli komentari u `include/lusql/result.h` i `tests/unit/persistent_storage_test.cpp` nisu u području docs-agenta.

## 2026-12-12 — Faza 13, korak 13.5: završni prolaz (ASan/UBSan bez upozorenja, svi testovi nad oba storagea)
- **Što je napravljeno:** završna provjera cijelog projekta, bez promjene koda. **Metoda:** build je napravljen **iz nule** (`rm -rf build/final`, pa nova konfiguracija), da zatečeni CMake cache ne bi skrivao problem.
- **Debug + sanitizeri (`build/final`):**
  - Cache: `CMAKE_BUILD_TYPE=Debug`, `LUSQL_SANITIZE=ON`. Stvarni flagovi `lusql_core`: `-g -std=c++20 -arch arm64 -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Wpedantic -Werror`.
  - 132 prevođenja, 9 ciljeva (`lusql_core`, `lusql_cli`, `lusql_ui`, `lusql`, `lusql_bench`, `gtest`, `gtest_main`, `lusql_tests`, `lusql_public_api_check`). Build kod 0.
  - **Naš kod: 0 upozorenja.** U logu je točno jedno upozorenje i dolazi iz **treće strane**: `googletest/include/gtest/gtest-printers.h:524`, `-Wcharacter-conversion` (char8_t → char32_t). Ne obara `-Werror` jer GoogleTest ne linka `lusql::warnings`. Isto se pojavljuje i u Releaseu.
  - Suite: `100% tests passed out of 2080`, 194.50 s, 0 palih.
  - **Nijedna sanitizerska prijava:** 0 pojavljivanja `runtime error`, `AddressSanitizer` i `LeakSanitizer` u cijelom izlazu.
- **Što točno znači brojka 2080** (raniji unosi oko toga nisu bili dosljedni): ukupno je **2082** registrirana testa. Zaglavlje `out of 2080` isključuje **2 disabled** testa (`AtomicChild.Job`, `CrashChild.Job` — GoogleTest `DISABLED_` pomoćni testovi koje pokreću drugi testovi). Od tih 2080, **9 je preskočeno** i ctest ih broji među prošlima, pa je stvarno izvršenih i prošlih **2071**. Preskočeni su 8 iz obitelji `Kinds/IdxScan.*` (7 `/Hash` i `RangeOnHashThrowsInternalOnOpenNotOnConstruction/BTree`) i `ulimit_pool`.
- **Dokaz „nad oba storagea"** (srž koraka): 12 parametriziranih obitelji vrti se nad `Memory` i `Persistent`, i to **uravnoteženo, 197 naspram 197**: Atomicity 12, Compensation 6, Dml 15, EngineBasic 15, EngineResult 5, IndexEquivalence 8, IndexProperty 3, JoinTest 32, PipelineE2e 5, SelectFixture 26, StorageContract 51, StorageIndexContract 19. Uz njih `Kinds/JoinIndexIntegration` ima 6 i 6 (drukčija imena, pa nije u tablici).
  - `golden` (#2055) i `golden_persistent` (#2056) oba prolaze.
  - `ctest -R Memory` daje 256/256, `ctest -R Persistent` daje 302/302. **Razlika od 46 nije neuravnoteženost**, nego testovi specifični za trajnost: `PersistentStorageTest` 57, `PersistentOpenTest` 17, `EnginePersistentOpen` 14, `Capacities/PersistentStoragePoolTest` 9, `CrashEngine` 1.
- **Release build** (`build/final-release`, `LUSQL_SANITIZE=OFF`): build kod 0, isto jedino gtest upozorenje. Suite `100% tests passed out of 2080`, 19.01 s, isti popis preskočenih i disabled.
  - **`ulimit_pool` je i u Releaseu preskočen na ovom stroju**, zbog **platforme**, ne zbog sanitizera: skripta ispisuje `SKIP ulimit_pool: platforma je 'Darwin'; RLIMIT_AS (ulimit -v) se provodi samo na Linuxu`. U koraku 13.2 utvrđeno je da u CI-ju na Linuxu prolazi (run 48894683868).
  - `lusql_bench` u Releaseu, checksum 4111632: 10k `id = K` (HASH) 212.5×, 10k `BETWEEN 40 AND 41` (BTREE) 38.5×, 10k široki raspon 1.9×, 100k `id = K` 1265.1×, 100k uski raspon 35.6×, 100k široki raspon 1.7×.
- **Demo nad svježim ASan buildom:** `lusql demo/demo.sql` i `lusql < demo/demo-plan.txt` oba izlazni kod 0; `demo_golden_script` i `demo_golden_repl` prolaze.
- **Čistoća:** `git status --short` prazan; `build/final` i `build/final-release` su gitignorirani; izvan `build/` nema zaostalih `*.tbl`, `catalog.bin`, `lock`, `*.journal` ni `*.tmp`.
- **Testovi:** nisu dodani ni mijenjani; korak je provjera.
- **Nepokriveno:** `ulimit_pool` se na macOS-u ne izvršava, pa provjera limita poola kroz `RLIMIT_AS` na ovoj platformi nije napravljena. Pokrivaju je Linux CI i testovi `Capacities/PersistentStoragePoolTest` (prošli).
- **Otvoreno / sljedeće:** zaključak faze ispod. PLAN.md nije dirnut, kućicu označava orkestrator.

### Zaključak faze 13 — Završnica (benchmark, demo, pokrivenost, dokumentacija, završni prolaz)
- **Opseg:** 5 koraka, 5 commitova: `82a049fc` (13.1 benchmark), `38c73451` (13.3 demo), `5da6d585` (13.2 pokrivenost), `321eb2d2` (13.4 dokumentacija) i commit za 13.5 koji slijedi. Koraci 13.1 i 13.3 rađeni su paralelno, pa je 13.3 commitan prije 13.2. Suite je kroz fazu narastao **2075 → 2080** (+5: tri benchmark ctesta i dva demo golden testa).
- **Rezultat:** `lusql_bench` mjeri ubrzanje indeksa (donja granica, jer mjeri cijeli `execute()`); `demo/demo.sql` i `demo/demo-plan.txt` pokazuju sve funkcionalnosti i branjeni su golden testovima; `docs/POKRIVENOST.md` razlaže zahtjeve na 173 tvrdnje (165 ispunjenih, 8 djelomičnih, 0 neispunjenih) uz dokaz u kodu za svaku; dokumentacija nema poznatih netočnosti.
- **Što je faza otkrila i ispravila:** tri komentara u demu koji su tvrdili rezultat različit od stvarnog izlaza (povod za golden test nad demom); netočna tvrdnja da `ulimit_pool` nije izvršen ni na jednoj konfiguraciji; netočno objašnjenje razlike 2080 naspram 2078; zastarjeli komentari u `result.h`, `crash_test.cpp` i `persistent_storage_test.cpp`; zastarjele tvrdnje u README-u i ARHITEKTURI.
- **Otvoreno nakon faze 13** (osam djelomičnih tvrdnji iz `docs/POKRIVENOST.md`):
  - Materijalizacija rezultata `SELECT`-a (svjesno prihvaćeno).
  - **Web sučelje nikad nije pokrenuto u pregledniku — ručnu provjeru mora napraviti korisnik** (`./build/lusql --serve`, pa otvoriti ispisanu adresu).
  - InMemory DELETE nema kompenzaciju u apply fazi i za to nema testa.
  - DOUBLE je napola podržan (nema decimalnih literala).
  - `ulimit_pool` ne dokazuje „podatke veće od memorije".
  - Kill-testovi koriste `raise(SIGKILL)` na determinističkim točkama, ne vanjski kill.

## 2026-12-12 — Faza 13, izvan koraka plana: osvježen docs/POKRIVENOST.md nakon ocjene
- Ovo **nije** korak plana (ne mijenja kućice u PLAN.md): popravak nakon ocjene eval-agenta, uz izričito odobrenje korisnika.
- Razlog: dokument napisan u koraku 13.2 bio je zamrznut na commitu `38c7345`, a koraci 13.4 (`321eb2d`) i 13.5 (`5796a4f`) promijenili su stanje, pa je sam sebi proturječio.
- Promjene: odjeljak "Što ide u korak 13.4" pretvoren u tablicu riješenih nesklada (stavka 8, ispravak u PLAN.md, ostaje otvorena); budući vrijeme o ARHITEKTURI §5 zamijenjeno prošlim; stavka 8.5 više nema napomenu (odluka je u `ARHITEKTURA.md` Dio A, A.3) i sada je ✅; zaglavlje osvježeno na `5796a4f`; uz 15.2 dodano da je golden nad demom snapshot koji ne dokazuje ispravnost.
- Brojke u sažetku nepromijenjene: 173 tvrdnje, 165 ispunjenih, 8 djelomičnih, 0 neispunjenih (8.5 je i prije brojana kao ispunjena).
- Testovi: nisu pokretani; promjena je samo u dokumentaciji.
- Otvoreno: PLAN.md 11c još spominje `fork()` + `kill -9` (kod koristi `posix_spawn` i `raise(SIGKILL)`); mijenja ga orkestrator.
