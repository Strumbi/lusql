# SQL gramatika lusql-a

Opis SQL dialekta koji lusql engine podržava. Detaljan plan razvoja u `PLAN.md` (Faza 7).

---

## Uvod

lusql podržava mali, strogo zadani podskup SQL-a iz §4 zahtjeva: `CREATE TABLE`, `DROP TABLE [IF EXISTS]`,
`ALTER TABLE … ADD COLUMN`, `CREATE INDEX … USING HASH|BTREE`, `INSERT`, `UPDATE`, `DELETE` te `SELECT` nad jednom
tablicom ili N-way `INNER JOIN`-om, s `WHERE` uvjetima od usporedbi, `IS [NOT] NULL`, `[NOT] BETWEEN`, `AND`, `OR`,
`NOT` i zagrada.

- Tokenizer i parser su **ručno pisani**, bez generatora parsera (ANTLR, Bison, Flex…) i bez vanjskih biblioteka.
  Naredbe se parsiraju rekurzivnim spustom (recursive descent), a izrazi precedence climbingom.
- Implementacija: `src/sql/tokenizer.{h,cpp}`, `src/sql/keywords.{h,cpp}`, `src/sql/parser.{h,cpp}`,
  `src/sql/script.{h,cpp}`; AST je u `src/sql/ast.h`, a njegov ispis (S-izraz) u `src/sql/ast_printer.{h,cpp}`.
- Rezultat parsiranja je **nepromjenjiv** AST (`const` članovi, `std::unique_ptr<const T>`, bez settera).
- Parser provjerava **samo sintaksu** i ne zna za Catalog. Postoje li tablice i stupci, kojeg su tipa i je li ime
  dvosmisleno, provjerava analyzer (faza 8). Zato je `CREATE TABLE t (a FOO)` sintaktički ispravan: ime tipa je za
  parser običan identifikator, a `unknown type: FOO` je semantička greška.
- Sve što je izvan podskupa parser odbija greškom `unsupported` s pozicijom (vidi [Izvan opsega](#izvan-opsega)).

---

## Leksička struktura

### Tokeni

Implementacija: `src/sql/token.h` (`TokenKind`, `Token`) i `src/sql/tokenizer.cpp` (`Tokenizer`, `tokenize()`).
Tokenizer je ručno pisan; `tokenize()` vraća cijeli ulaz kao niz tokena čiji je zadnji element uvijek `Eof`.

Svaki token nosi vrstu (`kind`), izvorni leksem točno kako je napisan (`text`), vrijednost (`value`) i poziciju (`pos`).

| Vrsta | Primjer | `value` |
|---|---|---|
| identifikator | `Users`, `_tmp`, `čaša` | NULL |
| INTEGER literal | `42`, `007` | `INTEGER` (int64) |
| STRING literal | `'it''s'` | `TEXT` bez navodnika i escapea (`it's`) |
| podržana ključna riječ | `SELECT`, `select`, `SeLeCt` | NULL; `TRUE`/`FALSE` nose `BOOLEAN` |
| rezervirana riječ izvan opsega | `GROUP`, `order` | NULL (vrsta `ReservedUnsupported`) |
| operator usporedbe | `=` `<>` `!=` `<` `<=` `>` `>=` | NULL |
| aritmetički znak | `+` `-` `/` | NULL |
| interpunkcija | `(` `)` `,` `;` `.` `*` | NULL |
| kraj ulaza | — | NULL (vrsta `Eof`) |

**Razmaci**: razmak, `\t`, `\n`, `\r`, `\f` i `\v` odvajaju tokene i inače se preskaču (`isSqlSpace` u
`src/sql/tokenizer.h`; isti skup koristi i [`parseScript`](#dijeljenje-skripte-parsescript)).

**INTEGER literal**

- `[0-9]+`, pretvara se u 64-bitni cijeli broj s provjerom overflowa.
- Vodeće nule su dopuštene: `007` daje 7.
- Broj nakon kojeg odmah slijedi slovo, `_` ili bajt ≥ 0x80 je greška (pročita se cijeli takav niz): `1abc` i `1e5` daju
  `invalid number literal: 1abc` odnosno `invalid number literal: 1e5`.
- Decimalni zapis (`1.5`, točka iza koje slijedi znamenka) daje grešku vrste `unsupported` s pozicijom prve znamenke,
  npr. `unsupported at line 1, column 1: decimal literals`. Točka iza koje ne slijedi znamenka nije dio broja: `1.` je
  INTEGER pa `.`.
- Vrijednost veća od 9223372036854775807 daje `integer literal out of range: <znamenke>`.
- Predznak nije dio tokena: `-5` su dva tokena, a parser ih spaja u literal (vidi [Gramatika](#gramatika-ebnf)).
  Zato se **INT64_MIN ne može napisati kao literal**: `-9223372036854775808` daje overflow na `9223372036854775808`
  (vidi [Poznata ograničenja](#poznata-ograničenja)).

**STRING literal**

- U jednostrukim navodnicima. Navodnik unutar stringa piše se udvostručen: `'it''s'` daje `it's`.
- `''` je prazan string, a `''''` je string s jednim apostrofom.
- Newline unutar stringa je dopušten i postaje dio vrijednosti.
- `--` unutar stringa je sadržaj, a ne komentar.
- Nema drugih escape sekvenci: `\` je običan znak.

**Operatori**

- Usporedbe: `=`, `<>`, `<`, `<=`, `>`, `>=`. Vrijedi najduže podudaranje: `<=` je jedan token, a ne `<` pa `=`.
- `!=` se tokenizira kao zaseban token (`BangEq`), ali ga parser odbija greškom `unsupported` s tekstom
  `operator != (use <>)`. Podržan je samo `<>`. Samostalni `!` je nepoznat znak.
- `+`, `-` i `/` daju tokene samo zato da bi parser mogao javiti `unsupported` s tekstom `arithmetic` (isto vrijedi
  za `*` iza operanda). Jedina iznimka je predznak neposredno ispred INTEGER literala. `*` je inače interpunkcija
  (`SELECT *`).

**Komentari**

- `-- ...` do kraja retka. Sam newline nije dio komentara. Komentar na kraju ulaza bez newlinea je u redu.
- Posljedica: `a = --5` nije dvostruki minus, nego `a =` iza kojeg slijedi komentar.
- Blok komentari `/* ... */` nisu podržani: `/*` daje parse grešku `block comments are not supported`.

**Pozicije**

- Svaki token nosi redak i stupac svog prvog bajta, oboje 1-based. `Eof` nosi poziciju odmah iza zadnjeg bajta.
- Stupac se broji **u bajtovima**: tab vrijedi 1 stupac, a UTF-8 znak onoliko stupaca koliko ima bajtova (`č` = 2).
- `\n` prelazi u novi red. `\r` ne pomiče stupac, pa je `\r\n` jedan prijelaz u novi red.
- Pravilo je na jednom mjestu (`advancePos` u `src/sql/tokenizer.h`) i dijele ga tokenizer i `parseScript`.

**Leksičke greške**

Sve osim decimalnog literala su `ParseError`, s tekstom `parse error at line L, column C: <detalj>`.

| Ulaz | Detalj | Pozicija |
|---|---|---|
| `'abc` (bez zatvarajućeg navodnika) | `unterminated string literal` | otvarajući navodnik, ne kraj ulaza |
| `@` | `unexpected character '@'` | taj znak |
| neispisiv bajt (npr. `\0`) | `unexpected character 0x00` (heksadecimalno, dvije znamenke) | taj bajt |
| `99999999999999999999` | `integer literal out of range: 99999999999999999999` | prva znamenka |
| `1abc` | `invalid number literal: 1abc` | prva znamenka |
| `/* x */` | `block comments are not supported` | `/` |
| `1.5` | `unsupported at line 1, column 1: decimal literals` (vrsta `unsupported`; pozicija je i u `pos()`) | prva znamenka |

### Rezervirane riječi

- Izvor istine je **jedna tablica u kodu**: `kKeywords` u `src/sql/keywords.cpp` (61 riječ; pristup kroz
  `findKeyword()` i `allKeywords()` iz `src/sql/keywords.h`).
- Pretraga koristi `identEquals`, isto ASCII case-insensitive pravilo kao imena (vidi [Identifikatori](#identifikatori)):
  `select`, `SELECT` i `SeLeCt` su ista ključna riječ, a token čuva izvorni oblik u `text`.

**Podržane ključne riječi (31)**

| | | | | | | | |
|---|---|---|---|---|---|---|---|
| `ADD` | `ALTER` | `AND` | `AS` | `BETWEEN` | `COLUMN` | `CREATE` | `DELETE` |
| `DROP` | `EXISTS` | `FALSE` | `FROM` | `IF` | `INDEX` | `INNER` | `INSERT` |
| `INTO` | `IS` | `JOIN` | `NOT` | `NULL` | `ON` | `OR` | `SELECT` |
| `SET` | `TABLE` | `TRUE` | `UPDATE` | `USING` | `VALUES` | `WHERE` | |

**Rezervirane riječi izvan opsega (30)**

Rezervirane su da bi parser na njima dao jasnu grešku `unsupported` umjesto zbunjujuće sintaktičke greške (npr. da
`SELECT * FROM t ORDER BY a` ne javi „unexpected identifier"). Tokenizer ih daje kao token vrste
`ReservedUnsupported`; tekst konstrukcije u poruci je polje `feature` iz `kKeywords`. Parser grešku uvijek javlja s
pozicijom riječi, npr. `SELECT * FROM t ORDER BY a` → `unsupported at line 1, column 17: ORDER BY`. Iznimka je mjesto
imena, gdje rezervirana riječ daje parse grešku (vidi [pravilo „ime ili konstrukcija"](#pravilo-ime-ili-konstrukcija)).

| Riječ | Konstrukcija u poruci |
|---|---|
| `GROUP` | `GROUP BY` |
| `HAVING` | `HAVING` |
| `ORDER` | `ORDER BY` |
| `LIMIT` | `LIMIT` |
| `OFFSET` | `OFFSET` |
| `DISTINCT` | `DISTINCT` |
| `LEFT`, `RIGHT`, `FULL`, `OUTER` | `outer join` |
| `CROSS` | `CROSS JOIN` |
| `NATURAL` | `NATURAL JOIN` |
| `UNION` | `UNION` |
| `INTERSECT` | `INTERSECT` |
| `EXCEPT` | `EXCEPT` |
| `PRIMARY` | `PRIMARY KEY` |
| `UNIQUE` | `UNIQUE` |
| `FOREIGN`, `REFERENCES` | `FOREIGN KEY` |
| `CHECK` | `CHECK` |
| `CONSTRAINT` | `constraints` |
| `DEFAULT` | `DEFAULT` |
| `VIEW` | `views` |
| `BEGIN`, `COMMIT`, `ROLLBACK`, `TRANSACTION` | `transactions` |
| `IN` | `IN` |
| `LIKE` | `LIKE` |
| `CASE` | `CASE` |

**Što namjerno nije rezervirano**

- Imena tipova (`INTEGER`, `BIGINT`, `TEXT`, `VARCHAR`, `BOOLEAN`, `DOUBLE`): parser na mjestu tipa prima bilo koji
  identifikator, pa `CREATE TABLE t (a FOO)` prolazi parser, a `unknown type: FOO` je semantička greška (analyzer,
  faza 8), ne parse greška.
- `HASH` i `BTREE`: parser ih iza `USING` uspoređuje kao identifikatore (case-insensitive).
- Agregati (`COUNT`, `SUM`, `AVG`, `MIN`, `MAX`): parser ih prepoznaje po uzorku `ime(`, pa `count` i `min` ostaju
  valjana imena stupaca (`WHERE a = count` je ispravno).
- `BY`, `KEY` i `ALL`: riječ ispred njih (`GROUP`, `ORDER`, `PRIMARY`, `FOREIGN`, `UNION`) već je rezervirana i dovoljna
  je za grešku.

**Posljedica za korisnika**

Rezervirana riječ (podržana ili izvan opsega) ne može biti ime tablice, stupca, indeksa ni alias, npr. `index`, `set`,
`order`, `in` ili `check`. lusql nema identifikatore u dvostrukim navodnicima, pa takvo ime nije moguće ni citirati.

### Identifikatori

- Imena tablica, stupaca i indeksa uspoređuju se bez obzira na velika i mala slova: `Users`, `USERS` i `users` isto su ime.
- Pravilo je samo ASCII: slova A–Z izjednačuju se s a–z. Svi ostali bajtovi (uključujući UTF-8, npr. `Č` i `č`) uspoređuju se doslovno, pa `Č` i `č` nisu isto ime. Nema locale-a ni kolacije.
- Izvorni oblik imena predan Catalogu (`createTable`, `addColumn`, `createIndex`) se čuva i vraća pri ispisu (npr. `Catalog::listTables`).
- AST čuva imena točno kako su napisana (bez case-foldinga), pa i DDL naredbe predaju Catalogu izvorni oblik.
- Poruke o greškama navode ime onako kako ga je korisnik napisao u naredbi (npr. `no such table: USERS`).
- Imena tipova (`INTEGER`, `BIGINT`, `TEXT`, `VARCHAR`, `BOOLEAN`, `DOUBLE`) uspoređuju se po istom pravilu.
- Ključne riječi koriste isto ASCII pravilo (`identEquals` u `findKeyword()`, `src/sql/keywords.cpp`).
- Identifikator počinje slovom (A–Z, a–z), znakom `_` ili bajtom ≥ 0x80 (UTF-8), a dalje smije sadržavati i znamenke.
  Riječ koja je u tablici rezerviranih riječi nije identifikator (vidi [Rezervirane riječi](#rezervirane-riječi)).
- Identifikatori u dvostrukim navodnicima (`"ime"`) nisu podržani: `"` je nepoznat znak (`unexpected character '"'`).
- Implementacija: `src/common/ident.h` (`identKey`, `identEquals`), leksička pravila u `src/sql/tokenizer.cpp`.

---

## Gramatika (EBNF)

Notacija: `[x]` je opcionalno, `{x}` je nula ili više ponavljanja, `|` je izbor, `( … )` grupira. Riječi velikim slovima
su ključne riječi (case-insensitive), a znakovi u navodnicima su tokeni. `"HASH"` i `"BTREE"` su identifikatori, ne
ključne riječi. `name` je identifikator (ne smije biti rezervirana riječ).

```ebnf
statement    = ( create_table | create_index | drop_table | alter_table
               | insert | update | delete | select ) [ ";" ] EOF ;

(* DDL *)
create_table = CREATE TABLE name "(" column_def { "," column_def } ")" ;
column_def   = name type_name ;
type_name    = name ;
create_index = CREATE INDEX name ON name "(" name ")" USING ( "HASH" | "BTREE" ) ;
drop_table   = DROP TABLE [ IF EXISTS ] name ;
alter_table  = ALTER TABLE name ADD COLUMN column_def ;

(* DML *)
insert       = INSERT INTO name [ "(" name { "," name } ")" ] VALUES row { "," row } ;
row          = "(" expr { "," expr } ")" ;
update       = UPDATE name SET assignment { "," assignment } [ WHERE expr ] ;
assignment   = name "=" expr ;
delete       = DELETE FROM name [ WHERE expr ] ;

(* SELECT *)
select       = SELECT ( "*" | column_ref { "," column_ref } )
               FROM table_ref { join } [ WHERE expr ] ;
join         = [ INNER ] JOIN table_ref ON expr ;
table_ref    = name [ [ AS ] name ] ;
column_ref   = name [ "." name ] ;

(* Izrazi — razine prioriteta 1 do 5 *)
expr         = or_expr ;
or_expr      = and_expr { OR and_expr } ;                       (* 1, lijeva *)
and_expr     = not_expr { AND not_expr } ;                      (* 2, lijeva *)
not_expr     = NOT not_expr | predicate ;                       (* 3, ponovljiv *)
predicate    = primary [ compare_op primary                     (* 4, neasocijativno *)
                       | IS [ NOT ] NULL
                       | [ NOT ] BETWEEN primary AND primary ] ;
compare_op   = "=" | "<>" | "<" | "<=" | ">" | ">=" ;
primary      = [ "+" | "-" ] INTEGER | STRING                   (* 5 *)
             | TRUE | FALSE | NULL
             | column_ref
             | "(" expr ")" ;
```

Napomene:

- **`;` je opcionalan** i smije biti samo jedan, na kraju. Iza njega mora slijediti kraj ulaza: `SELECT * FROM t;
  SELECT * FROM u` kao jedna naredba daje `unexpected keyword SELECT`. Više naredbi dijeli
  [`parseScript`](#dijeljenje-skripte-parsescript).
- **`USING` u `CREATE INDEX` je obavezan**, kao i **`COLUMN` u `ALTER TABLE … ADD COLUMN`** (strogo prema §4):
  `CREATE INDEX i ON t (a)` daje `expected USING, found end of input`, a `ALTER TABLE t ADD a INTEGER` daje
  `expected COLUMN, found identifier 'a'`. `HASH` i `BTREE` su case-insensitive (`USING btree` je ispravno); svaka
  druga riječ daje `expected HASH or BTREE, found …`.
- **Ime tipa je običan identifikator**; parser ga ne tumači (`CREATE TABLE t (a FOO)` je sintaktički ispravan).
  Iza imena tipa smiju doći samo `,` ili `)`.
- **`VALUES` i desna strana `SET` su opći izrazi** (`expr`), ne samo literali: `INSERT INTO t VALUES (a = 1)` i
  `UPDATE t SET a = b = 1` (= `a := (b = 1)`) su sintaktički ispravni. Što je u njima dopušteno, sužava analyzer
  (faza 8); u `VALUES` nema tablice u opsegu, pa se referenca na stupac ondje ne može razriješiti i analyzer daje
  `no such column: x` (`INSERT INTO users VALUES (id, 'a', 1, 1)` → `no such column: id`, a `… VALUES (u.id, …)` →
  `no such column: u.id`).
- **Projekcija je samo `*` ili popis stupaca** (`name` ili `kvalifikator.name`), bez izraza, literala i aliasa.
  `*` se ne može kombinirati sa stupcima: prva stavka je `*` ili stupac, a svaka iza zareza samo stupac
  (`SELECT a, * FROM t` daje `expected column name, found '*'`, a `SELECT * , a FROM t` daje
  `expected FROM, found ','`).
- **`JOIN` = `INNER JOIN`**. Uvjet `ON` je obavezan i može biti bilo koji `expr`. Ograničenje na jednakost nije ni
  sintaktičko ni semantičko (odluka u fazi 8): analyzer prihvaća bilo koji BOOLEAN izraz, npr. `ON u.city_id > c.id` i
  `ON u.city_id = c.id AND u.age > 30`.
- **Alias tablice** radi sa i bez `AS` (`FROM users u` i `FROM users AS u` daju isti AST).
- **Predznak** `+`/`-` dopušten je samo neposredno ispred INTEGER literala (razmak smije biti između: `- 5` je `-5`);
  `+5` daje literal 5. Bilo koji drugi `+ - * /` daje grešku `unsupported at line L, column C: arithmetic`.
- **Usporedba i `BETWEEN` imaju primarne operande.** Složeniji operand mora biti u zagradama:
  `(a = 1) = TRUE` je sintaktički ispravan, a `a = b IS NULL` nije (`unexpected keyword IS`).
- **Logički operandi nisu sintaktički ograničeni na predikate**: `WHERE a` i `WHERE a OR b` parsiraju se; da je izraz
  Boolean, provjerava analyzer (PLAN.md, faza 8, korak 3).
- Stupac ima najviše jedan kvalifikator: `x.y.z` daje `unexpected '.'`.

---

## Prioritet operatora

| Razina | Konstrukcija | Asocijativnost |
|---|---|---|
| 1 (najniža) | `OR` | lijeva |
| 2 | `AND` | lijeva |
| 3 | prefiks `NOT` | unarni, ponovljiv (`NOT NOT a`) |
| 4 | `= <> < <= > >=`, `IS [NOT] NULL`, `[NOT] BETWEEN x AND y` | **neasocijativno** |
| 5 (najviša) | primarni: literal, `±INTEGER`, `TRUE`/`FALSE`/`NULL`, stupac, `( expr )` | — |

Primjeri (AST u obliku S-izraza iz `ast::toString`):

| Ulaz | AST |
|---|---|
| `a OR b AND c` | `(OR a (AND b c))` |
| `(a OR b) AND c` | `(AND (OR a b) c)` |
| `a = 1 OR b = 2 OR c = 3` | `(OR (OR (= a 1) (= b 2)) (= c 3))` |
| `NOT a = 1 AND b` | `(AND (NOT (= a 1)) b)` |
| `NOT NOT a` | `(NOT (NOT a))` |
| `a NOT BETWEEN 1 AND 2` | `(NOT BETWEEN a 1 2)` |
| `a IS NOT NULL OR b IS NULL` | `(OR (IS NOT NULL a) (IS NULL b))` |
| `a BETWEEN 1 AND 10 AND b = 2` | `(AND (BETWEEN a 1 10) (= b 2))` |

**`AND` veže jače od `OR`.** `a OR b AND c` je `a OR (b AND c)`. `AND` i `OR` su binarni i lijevo asocijativni.

**Usporedbe su neasocijativne.** Na razini 4 stoji primarni izraz i najviše jedan operator te razine, pa
`a = b = c` daje parse grešku na drugom `=` (`unexpected '='`), kao i `a IS NULL IS NULL` (`unexpected keyword IS`).
Lanac se može napisati samo eksplicitno, zagradama: `(a = b) = c`.

**Kako se `AND` iz `BETWEEN` razdvaja od logičkog `AND`.** Granice `BETWEEN`-a parsiraju se na razini primarnog izraza
(razina 5), a ne kao cijeli `expr`. Donja granica zato ne može progutati `AND`: čim je pročitan primarni izraz, parser
eksplicitno očekuje `AND` koji pripada `BETWEEN`-u, a zatim čita gornju granicu, opet kao primarni izraz. Tek sljedeći
`AND` vidi razina 2 kao logički operator. Zato `a BETWEEN 1 AND 10 AND b = 2` daje
`(AND (BETWEEN a 1 10) (= b 2))`. Granica smije biti zagrađeni izraz (`a BETWEEN (1) AND (2)`), a aritmetika u granici
daje `unsupported at line L, column C: arithmetic`.

---

## Podržane naredbe

Primjeri su iz §4 zahtjeva; svi se parsiraju bez greške.

### DDL (Data Definition Language)

```sql
CREATE TABLE t (a INTEGER, b TEXT, c BOOLEAN);
DROP TABLE t;
DROP TABLE IF EXISTS t;
ALTER TABLE t ADD COLUMN d INTEGER;
CREATE INDEX idx_t_a ON t(a) USING HASH;
CREATE INDEX idx_t_b ON t(b) USING BTREE;
```

- `CREATE TABLE` prima popis `ime tip` parova; bez ograničenja, bez parametara tipa (`VARCHAR(10)`) i bez
  `IF NOT EXISTS`.
- `DROP TABLE IF EXISTS` je jedini oblik `IF EXISTS`; `DROP INDEX` nije podržan.
- `ALTER TABLE` podržava samo `ADD COLUMN` (§4: novi stupac se dodaje na kraj, a postojeći retci za njega vraćaju NULL).
- `CREATE INDEX` je nad točno jednim stupcem, a metoda (`HASH` ili `BTREE`) je obavezna.

### DML (Data Manipulation Language)

```sql
INSERT INTO t VALUES (1, 'a', TRUE);
INSERT INTO t VALUES (1, 'a', TRUE), (2, 'b', NULL);
INSERT INTO t (a, b) VALUES (3, 'c');          -- ostali stupci = NULL
UPDATE t SET a = 5 WHERE b = 'a';
UPDATE t SET a = 5, b = 'x' WHERE c = TRUE;
DELETE FROM t WHERE a = 1;
DELETE FROM t;                                  -- briše sve retke, tablica ostaje
```

- `INSERT` prima jedan ili više redaka; popis stupaca je opcionalan. Broj vrijednosti i tipove provjerava analyzer.
- `UPDATE` prima jedno ili više dodjeljivanja odvojenih zarezom; `WHERE` je opcionalan.
- `DELETE FROM t` bez `WHERE` je sintaktički ispravan i briše **sve** retke, a tablica ostaje (u bound strukturi
  analyzera `where == nullptr`).

### SELECT

```sql
SELECT * FROM t;
SELECT b, a FROM t;
SELECT a FROM t WHERE a > 1 AND (b = 'x' OR c = TRUE);
SELECT * FROM t WHERE a IS NULL;
SELECT * FROM t WHERE a IS NOT NULL;
SELECT * FROM t WHERE a BETWEEN 1 AND 10;

SELECT u.name, c.name
FROM users u
JOIN cities c ON u.city_id = c.id
WHERE u.age > 20;

SELECT u.name, c.name, o.total
FROM users u
JOIN cities c ON u.city_id = c.id
JOIN orders o ON o.user_id = u.id;
```

- `SELECT *` se širi po **redoslijedu deklaracije** stupaca, a u joinu po redoslijedu tablica u `FROM`/`JOIN`; popis
  stupaca određuje podskup i redoslijed.
- `JOIN` i `INNER JOIN` su isto. Alias tablice radi sa i bez `AS`. Broj `JOIN`-ova nije ograničen (N-way join).
- Stupac može biti kvalificiran imenom tablice ili aliasom (`u.name`); dvosmislenost provjerava analyzer.
- AST za prvi join primjer: `(SELECT (u.name c.name) (FROM users u) (JOIN cities c (= u.city_id c.id)) (WHERE (> u.age 20)))`.

---

## Izvan opsega

Sve konstrukcije u tablici parser odbija greškom vrste `unsupported`, oblika
`unsupported at line L, column C: <konstrukcija>`. Pozicija je token na kojem je konstrukcija prepoznata.
Stupac „Konstrukcija" je doslovni tekst poruke iza dvotočke (izvori: `src/sql/parser.cpp` i `feature` u
`src/sql/keywords.cpp`).

| Primjer ulaza | Konstrukcija | Prepoznaje se po |
|---|---|---|
| `SELECT * FROM t GROUP BY a` | `GROUP BY` | rezervirana riječ `GROUP` |
| `… WHERE a = 1 HAVING a` | `HAVING` | `HAVING` |
| `SELECT * FROM t ORDER BY a` | `ORDER BY` | `ORDER` |
| `SELECT * FROM t LIMIT 1` | `LIMIT` | `LIMIT` |
| `SELECT * FROM t OFFSET 1` | `OFFSET` | `OFFSET` |
| `SELECT DISTINCT a FROM t` | `DISTINCT` | `DISTINCT` |
| `SELECT * FROM a LEFT JOIN b ON …` | `outer join` | `LEFT`, `RIGHT`, `FULL`, `OUTER` |
| `SELECT * FROM a CROSS JOIN b` | `CROSS JOIN` | `CROSS` |
| `SELECT * FROM a NATURAL JOIN b` | `NATURAL JOIN` | `NATURAL` |
| `SELECT * FROM a UNION SELECT * FROM b` | `UNION` | `UNION` |
| `… INTERSECT …` | `INTERSECT` | `INTERSECT` |
| `… EXCEPT …` | `EXCEPT` | `EXCEPT` |
| `CREATE TABLE t (a INTEGER PRIMARY KEY)`, `… (a INTEGER, PRIMARY KEY (a))` | `PRIMARY KEY` | `PRIMARY` |
| `CREATE TABLE t (a INTEGER UNIQUE)` | `UNIQUE` | `UNIQUE` |
| `CREATE TABLE t (a INTEGER REFERENCES u)` | `FOREIGN KEY` | `FOREIGN`, `REFERENCES` |
| `CREATE TABLE t (a INTEGER CHECK (a > 0))` | `CHECK` | `CHECK` |
| `CREATE TABLE t (a INTEGER NOT NULL)`, `… (a INTEGER, CONSTRAINT c …)` | `constraints` | `NOT` iza tipa; `CONSTRAINT` |
| `CREATE TABLE t (a INTEGER DEFAULT 0)` | `DEFAULT` | `DEFAULT` |
| `CREATE VIEW v AS …` | `views` | `VIEW` |
| `BEGIN`, `COMMIT`, `ROLLBACK`, `… TRANSACTION` | `transactions` | te riječi |
| `… WHERE a IN (1, 2)`, `a NOT IN (…)` | `IN` | `IN` |
| `… WHERE a LIKE 'x%'` | `LIKE` | `LIKE` |
| `… WHERE CASE …` | `CASE` | `CASE` |
| `… WHERE a != 1` | `operator != (use <>)` | token `!=` |
| `… WHERE a - 1 = 0`, `a = 1 + 2`, `a * 2`, `a = -(1)` | `arithmetic` | `+ - * /` osim predznaka ispred INTEGER literala |
| `SELECT COUNT(*) FROM t` | `aggregate functions` | `COUNT(`, `SUM(`, `AVG(`, `MIN(`, `MAX(` (case-insensitive) |
| `… WHERE upper(a) = 'X'` | `functions` | bilo koji drugi `ime(` u izrazu ili projekciji |
| `… WHERE a = (SELECT 1)`, `… EXISTS (SELECT 1)`, `FROM (SELECT 1)`, `INSERT INTO t SELECT …` | `subqueries` | `(` iza kojeg slijedi `SELECT`; `EXISTS` u izrazu; `SELECT` umjesto `VALUES` |
| `SELECT * FROM a, b` | `comma joins (use JOIN ... ON)` | `,` iza tablice u `FROM` |
| `SELECT * FROM a JOIN b USING (x)` | `JOIN ... USING (use ON)` | `USING` iza tablice u `JOIN` |
| `SELECT t.* FROM t` | `qualified *` | `*` iza `.` u projekciji |
| `SELECT 1 FROM t`, `SELECT (a) FROM t` | `expressions in select list` | literal, `TRUE`/`FALSE`/`NULL` ili `(` na mjestu stupca |
| `SELECT a + 1 FROM t` | `arithmetic` | operator iza stupca u projekciji |
| `SELECT a AS b FROM t`, `SELECT a b FROM t` | `column aliases` | `AS` ili identifikator iza stupca |
| `CREATE TABLE t (a VARCHAR(10))` | `type parameters` | `(` iza imena tipa |
| `CREATE INDEX i ON t (a, b) USING HASH` | `multi-column indexes` | `,` iza prvog stupca |
| `CREATE TABLE IF NOT EXISTS t (…)` | `CREATE TABLE IF NOT EXISTS` | `IF` iza `CREATE TABLE` |
| `DROP INDEX i` | `DROP INDEX` | `INDEX` iza `DROP` |
| `ALTER TABLE t DROP COLUMN a` | `ALTER TABLE other than ADD COLUMN` | bilo što osim `ADD` (i osim kraja naredbe) |
| `… WHERE a = 1.5` | `decimal literals` | tokenizer: znamenka, `.`, znamenka |

Ostale konstrukcije koje nisu u podskupu (npr. `IS TRUE`, `RENAME`, `TRUNCATE`) nemaju posebnu poruku i daju običnu
parse grešku.

### Pravilo „ime ili konstrukcija"

Rezervirana riječ izvan opsega ne daje uvijek `unsupported`. Odlučuje mjesto na kojem se pojavi:

| Ulaz | Greška |
|---|---|
| `CREATE TABLE order (a INTEGER)` | `parse error at line 1, column 14: expected table name, found reserved word ORDER` |
| `SELECT * FROM t AS order` | `parse error at line 1, column 20: expected alias, found reserved word ORDER` |
| `CREATE TABLE t (order INTEGER)` | `unsupported at line 1, column 17: ORDER BY` |
| `SELECT * FROM t ORDER BY a` | `unsupported at line 1, column 17: ORDER BY` |

- **Na mjestu imena** (iza `TABLE`, `INDEX`, `ON`, `INTO`, `UPDATE`, `FROM`, `JOIN`, `AS`, `.` te u popisu stupaca
  `INSERT`-a i `SET`-a) korisnik je očito htio napisati ime. Poruka `unsupported at line L, column C: ORDER BY` bila bi ondje zbunjujuća,
  jer nitko nije pokušao sortirati; korisna je informacija da je `order` rezervirana riječ, pa se ne može koristiti
  kao ime. Zato se baca parse greška `expected <što>, found reserved word <RIJEČ>`.
- **Na početku definicije stupca** rezervirana riječ je najčešće ograničenje na razini tablice
  (`PRIMARY KEY (a)`, `CONSTRAINT c …`, `UNIQUE (a)`), pa je namjera vjerojatno konstrukcija, a ne ime. Parser zato
  ondje daje `unsupported` s tekstom te riječi; za `order` je to `ORDER BY`.
- Na svim ostalim mjestima (iza tablice u `FROM`, iza `WHERE` uvjeta, u izrazu, na početku naredbe) rezervirana riječ
  daje `unsupported`.

Napomena: alias se bez `AS` prepoznaje samo ako je identifikator, pa `FROM t ORDER BY a` nikad ne pokušava `ORDER`
pročitati kao alias.

---

## Poruke o greškama

Sve greške su iz zajedničke hijerarhije `LusqlError` (`include/lusql/error.h`). Greške parsera imaju poziciju i u
tekstu poruke i u `pos()`.

**Parse greška** (`ErrorKind::Parse`, klasa `ParseError`):

```
parse error at line L, column C: <detalj>
```

Detalj parsera ima dva oblika:

- `expected <X>, found <D>` — parser je točno znao što očekuje, npr. `expected table name, found reserved word ORDER`,
  `expected ',' or ')', found keyword NULL`, `expected ON, found end of input`, `expected expression, found end of input`.
- `unexpected <D>` — token ne pripada nijednoj produkciji na tom mjestu, npr. višak iza kraja naredbe.

Ostali detalji parse greške: leksičke greške iz [tablice](#leksička-struktura) i `expression nested too deeply`
(vidi [Poznata ograničenja](#poznata-ograničenja)).

Opis tokena `<D>`:

| Token | Opis |
|---|---|
| kraj ulaza | `end of input` |
| identifikator | `identifier 'x'` (izvorni oblik) |
| INTEGER literal | `integer literal 42` (izvorni zapis, npr. `007`) |
| STRING literal | `string literal 'a''b'` (izvorni zapis s navodnicima i escapeom) |
| podržana ključna riječ | `keyword FROM` (uvijek velikim slovima) |
| rezervirana riječ izvan opsega | `reserved word ORDER` (kanonski oblik, velikim slovima) |
| operator ili interpunkcija | `'('`, `'='`, `','`, `'.'`, `'*'` … |

Primjeri:

| Ulaz | Poruka |
|---|---|
| `SELET * FROM t` | `parse error at line 1, column 1: unexpected identifier 'SELET'` |
| `SELECT * FROM t WHERE a = b = c` | `parse error at line 1, column 29: unexpected '='` |
| `SELECT * FROM t JOIN u` | `parse error at line 1, column 23: expected ON, found end of input` |
| `CREATE x` | `parse error at line 1, column 8: expected TABLE or INDEX, found identifier 'x'` |
| `DROP t` | `parse error at line 1, column 6: expected TABLE, found identifier 't'` |
| `CREATE TABLE t (a INTEGER, )` | `parse error at line 1, column 28: expected column name, found ')'` |
| `SELECT FROM t` | `parse error at line 1, column 8: expected column name or '*', found keyword FROM` |
| `SELECT a, * FROM t` | `parse error at line 1, column 11: expected column name, found '*'` |
| `SELECT * FROM t WHERE (a` | `parse error at line 1, column 25: expected ')', found end of input` |

**Unsupported greška** (`ErrorKind::Unsupported`):

```
unsupported at line L, column C: <konstrukcija>
unsupported: <konstrukcija>          -- kad pozicija nije poznata
```

Parser i tokenizer uvijek daju oblik s pozicijom; oblik bez pozicije postoji u `errors::unsupported` za pozivatelje
koji je nemaju. Popis konstrukcija je u [Izvan opsega](#izvan-opsega).

**Semantičke greške** daje analyzer (faza 8), a ne parser. Sve otkriva **prije izvršavanja** i, za razliku od parse
grešaka, **nemaju poziciju**. Unutar jedne naredbe pobjeđuje **prva** greška, deterministički. Za `SELECT` je redoslijed:
tablice redom (za svaku postojanje, pa jedinstvenost kvalifikatora) → projekcije slijeva nadesno → `ON` uvjeti redom →
`WHERE`. Tekstovi su definirani u `src/common/error.cpp`:

| Vrsta | Poruka |
|---|---|
| nepoznata tablica | `no such table: x` |
| nepoznat stupac | `no such column: x` |
| dvosmislen stupac | `ambiguous column: x` |
| tablica već postoji | `table already exists: x` |
| dupli stupac | `duplicate column: x` |
| nepoznat tip | `unknown type: X` |
| greška tipa | `type mismatch: <detalj>` |
| krivi broj vrijednosti | `wrong number of values: expected N, got M` |
| indeks već postoji | `index already exists: x` |
| dupli kvalifikator tablice | `duplicate table alias: x` (vrsta `duplicate_alias`) |

`duplicate table alias` nastaje kad dva kvalifikatora u `FROM`/`JOIN` imaju isto ime neovisno o velikim i malim slovima
(`FROM users JOIN users`, `FROM users c JOIN cities c`). Self-join s različitim aliasima je dopušten.

---

## Dijeljenje skripte (`parseScript`)

Implementacija: `src/sql/script.{h,cpp}`. `parseScript(sql, origin)` dijeli ulaz s više naredbi na tekstove
pojedinih naredbi (`ScriptStatement { text, start, terminated }`). Ne tokenizira i ne parsira: dijeli na razini
znakova i **nikad ne baca grešku zbog sadržaja ulaza**. Svaki tekst se zatim zasebno parsira s
`parseStatement(text, start)`, pa greška u petoj naredbi ne obara prve četiri (§10).

Pravila:

- Granica je `;` **izvan string literala i izvan `--` komentara**.
- Udvostručeni navodnik ne zatvara string: `'it''s;'` je jedan string, a `;` u njemu nije granica.
- `--` unutar stringa je sadržaj stringa, a apostrof unutar `--` komentara ne otvara string.
- Prazne naredbe (`;;`, samo razmaci, samo komentar) se odbacuju.
- `;` nije dio teksta naredbe, a razmaci na kraju teksta se režu. Tekst počinje prvim značajnim bajtom (iza razmaka i
  `--` komentara ispred naredbe).
- Komentar unutar naredbe ili na njezinu kraju ostaje dio teksta (`DELETE FROM t -- c` bez `;` daje tekst s
  komentarom). Komentar iza zadnjeg `;` ne daje novu naredbu.
- Blok komentari `/* */` nisu podržani, pa pri dijeljenju nemaju posebno značenje: `;` unutar njih je obična granica.
  `@; /* ; */ x` daje tri naredbe, od kojih svaka u parseru daje svoju grešku.
- Nezatvoren string guta ostatak skripte: naredba ide do kraja ulaza s `terminated = false`, a parser prijavljuje
  `unterminated string literal` na **apsolutnoj** poziciji otvarajućeg navodnika u skripti.
- Svaka naredba nosi **apsolutnu početnu poziciju** (`start`) u izvornom tekstu; tokenizer kreće od nje, pa su sve
  pozicije u porukama o greškama pozicije u cijeloj skripti, a ne u izdvojenoj naredbi.
- `terminated` kaže je li naredba završila s `;` (zadnja naredba bez `;` nije terminirana).

---

## Poznata ograničenja

- **INT64_MIN se ne može napisati kao literal.** Tokenizer ne vidi unarni minus, pa `-9223372036854775808` daje
  `integer literal out of range: 9223372036854775808` (pozicija prve znamenke). Najmanji literal je
  `-9223372036854775807`.
- **Predznak samo ispred INTEGER literala.** `-5` i `+5` su literali, ali `a - 1` daje `unsupported at line L, column C: arithmetic`, kao i
  `-(1)` i `- -5`.
- **Najveća visina izraza je 200** (`kMaxExprDepth` u `src/sql/parser.h`); dublji izraz daje parse grešku
  `expression nested too deeply`. Visina se računa po stvarnom stablu (list = 1, čvor = 1 + najveća visina djeteta),
  pa lanac od 200 `a OR …` članova (199 `OR`-ova, visina 200) prolazi, a od 201 člana ne; isto tako prolazi 199
  uzastopnih `NOT`-ova, a 200 ne. Ista granica vrijedi i za rekurziju samog parsera: zbroj otvorenih zagrada i
  prefiksnih `NOT`-ova na putu do bilo kojeg podizraza je najviše 200, pa 200 zagrada oko `a` prolazi, a 201 ne
  (zagrade ne povećavaju visinu stabla, ali produbljuju stog parsera). To je **zaštita od prepunjenja stoga**: parser,
  ispis AST-a, a kasnije i analyzer i executor obilaze izraz rekurzivno, pa bi dovoljno dubok izraz srušio proces
  umjesto da da grešku.
- **`IS TRUE` / `IS FALSE` nisu podržani** i daju parse grešku `expected NULL, found keyword TRUE`, a ne `unsupported`.
- **`CREATE TABLE t (a INTEGER NULL)`** daje parse grešku `expected ',' or ')', found keyword NULL`, a ne
  `unsupported at line L, column C: constraints` (`constraints` daje samo `NOT` iza tipa i `CONSTRAINT`).
- **`FROM f(1)`** daje `unexpected '('`, a ne `unsupported at line L, column C: functions`, jer je `f` valjano ime tablice; `(` se vidi tek
  iza kraja `FROM` dijela.
- **Nema identifikatora u dvostrukim navodnicima**, pa rezervirana riječ nikako ne može biti ime.
- **Nema DOUBLE literala.** Parser odbija decimalne literale (`unsupported at line 1, column 33: decimal literals`), a
  `comparable()` ne dopušta INTEGER↔DOUBLE. DOUBLE stupac je u `WHERE`-u zato usporediv samo s drugim DOUBLE stupcem ili
  s NULL-om: `WHERE d > 1` daje `type mismatch: DOUBLE > INTEGER`. Posljedica je odluke iz faze 2; rješenje bi bilo
  samo u `comparable()` i `compare()`.
