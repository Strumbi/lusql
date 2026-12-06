# SQL gramatika lusql-a

Opis SQL dialekta koji lusql engine podržava. Detaljan plan razvoja u `PLAN.md` (Faza 7).

---

## Uvod

_Popunjava se u fazi 7 (parser-subagent)._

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

**Razmaci**: razmak, `\t`, `\n`, `\r`, `\f` i `\v` odvajaju tokene i inače se preskaču.

**INTEGER literal**

- `[0-9]+`, pretvara se u 64-bitni cijeli broj s provjerom overflowa.
- Vodeće nule su dopuštene: `007` daje 7.
- Broj nakon kojeg odmah slijedi slovo, `_` ili bajt ≥ 0x80 je greška (pročita se cijeli takav niz): `1abc` i `1e5` daju
  `invalid number literal: 1abc` odnosno `invalid number literal: 1e5`.
- Decimalni zapis (`1.5`, točka iza koje slijedi znamenka) daje `unsupported: decimal literals`.
  Točka iza koje ne slijedi znamenka nije dio broja: `1.` je INTEGER pa `.`.
- Vrijednost veća od 9223372036854775807 daje `integer literal out of range: <znamenke>`.
- Poznato ograničenje: tokenizer ne vidi unarni minus (`-` je zaseban token), pa se **INT64_MIN ne može napisati
  kao literal**: `-9223372036854775808` daje overflow na `9223372036854775808`.

**STRING literal**

- U jednostrukim navodnicima. Navodnik unutar stringa piše se udvostručen: `'it''s'` daje `it's`.
- `''` je prazan string, a `''''` je string s jednim apostrofom.
- Newline unutar stringa je dopušten i postaje dio vrijednosti.
- `--` unutar stringa je sadržaj, a ne komentar.
- Nema drugih escape sekvenci: `\` je običan znak.

**Operatori**

- Usporedbe: `=`, `<>`, `<`, `<=`, `>`, `>=`. Vrijedi najduže podudaranje: `<=` je jedan token, a ne `<` pa `=`.
- `!=` se tokenizira kao zaseban token (`BangEq`), ali ga parser (faza 7) odbija greškom vrste `unsupported`.
  Podržan je samo `<>`. Samostalni `!` je nepoznat znak.
- `+`, `-` i `/` daju tokene samo zato da bi parser (faza 7) mogao javiti `unsupported: arithmetic`.
  Aritmetika u izrazima je izvan opsega (vidi [Izvan opsega](#izvan-opsega)). `*` je interpunkcija (`SELECT *`).

**Komentari**

- `-- ...` do kraja retka. Sam newline nije dio komentara. Komentar na kraju ulaza bez newlinea je u redu.
- Blok komentari `/* ... */` nisu podržani: `/*` daje parse grešku `block comments are not supported`.

**Pozicije**

- Svaki token nosi redak i stupac svog prvog bajta, oboje 1-based. `Eof` nosi poziciju odmah iza zadnjeg bajta.
- Stupac se broji **u bajtovima**: tab vrijedi 1 stupac, a UTF-8 znak onoliko stupaca koliko ima bajtova (`č` = 2).
- `\n` prelazi u novi red. `\r` ne pomiče stupac, pa je `\r\n` jedan prijelaz u novi red.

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

Rezervirane su da bi parser (faza 7) na njima dao jasnu grešku `unsupported: <konstrukcija>` umjesto zbunjujuće
sintaktičke greške (npr. da `SELECT * FROM t ORDER BY a` ne javi „unexpected identifier"). Tokenizer ih daje kao
token vrste `ReservedUnsupported`; tekst poruke je polje `feature` iz `kKeywords`. Popis konstrukcija koje nisu
podržane je u odjeljku [Izvan opsega](#izvan-opsega).

| Riječ | Poruka |
|---|---|
| `GROUP` | `unsupported: GROUP BY` |
| `HAVING` | `unsupported: HAVING` |
| `ORDER` | `unsupported: ORDER BY` |
| `LIMIT` | `unsupported: LIMIT` |
| `OFFSET` | `unsupported: OFFSET` |
| `DISTINCT` | `unsupported: DISTINCT` |
| `LEFT`, `RIGHT`, `FULL`, `OUTER` | `unsupported: outer join` |
| `CROSS` | `unsupported: CROSS JOIN` |
| `NATURAL` | `unsupported: NATURAL JOIN` |
| `UNION` | `unsupported: UNION` |
| `INTERSECT` | `unsupported: INTERSECT` |
| `EXCEPT` | `unsupported: EXCEPT` |
| `PRIMARY` | `unsupported: PRIMARY KEY` |
| `UNIQUE` | `unsupported: UNIQUE` |
| `FOREIGN`, `REFERENCES` | `unsupported: FOREIGN KEY` |
| `CHECK` | `unsupported: CHECK` |
| `CONSTRAINT` | `unsupported: constraints` |
| `DEFAULT` | `unsupported: DEFAULT` |
| `VIEW` | `unsupported: views` |
| `BEGIN`, `COMMIT`, `ROLLBACK`, `TRANSACTION` | `unsupported: transactions` |
| `IN` | `unsupported: IN` |
| `LIKE` | `unsupported: LIKE` |
| `CASE` | `unsupported: CASE` |

**Što namjerno nije rezervirano**

- Imena tipova (`INTEGER`, `BIGINT`, `TEXT`, `VARCHAR`, `BOOLEAN`, `DOUBLE`): parser (faza 7) na mjestu tipa prima
  bilo koji identifikator, pa `CREATE TABLE t (a FOO)` daje semantičku grešku `unknown type: FOO`, a ne parse grešku.
- `HASH` i `BTREE`: parser (faza 7) ih iza `USING` uspoređuje kao identifikatore.
- Agregati (`COUNT`, `SUM`, `AVG`, `MIN`, `MAX`): parser (faza 7) ih prepoznaje po uzorku `ime(`, pa `count` i `min`
  ostaju valjana imena stupaca.
- `BY`, `KEY` i `ALL`: riječ ispred njih (`GROUP`, `ORDER`, `PRIMARY`, `FOREIGN`, `UNION`) već je rezervirana i dovoljna
  je za grešku.

**Posljedica za korisnika**

Rezervirana riječ (podržana ili izvan opsega) ne može biti ime tablice, stupca, indeksa ni alias, npr. `index`, `set`,
`order`, `in` ili `check`. lusql nema identifikatore u dvostrukim navodnicima, pa takvo ime nije moguće ni citirati.

### Identifikatori

- Imena tablica, stupaca i indeksa uspoređuju se bez obzira na velika i mala slova: `Users`, `USERS` i `users` isto su ime.
- Pravilo je samo ASCII: slova A–Z izjednačuju se s a–z. Svi ostali bajtovi (uključujući UTF-8, npr. `Č` i `č`) uspoređuju se doslovno, pa `Č` i `č` nisu isto ime. Nema locale-a ni kolacije.
- Izvorni oblik imena predan Catalogu (`createTable`, `addColumn`, `createIndex`) se čuva i vraća pri ispisu (npr. `Catalog::listTables`).
- Plan: isto vrijedi za DDL naredbe (faza 7) i zaglavlja rezultata.
- Poruke o greškama navode ime onako kako ga je korisnik napisao u naredbi (npr. `no such table: USERS`).
- Imena tipova (`INTEGER`, `BIGINT`, `TEXT`, `VARCHAR`, `BOOLEAN`, `DOUBLE`) uspoređuju se po istom pravilu.
- Ključne riječi koriste isto ASCII pravilo (`identEquals` u `findKeyword()`, `src/sql/keywords.cpp`).
- Identifikator počinje slovom (A–Z, a–z), znakom `_` ili bajtom ≥ 0x80 (UTF-8), a dalje smije sadržavati i znamenke.
  Riječ koja je u tablici rezerviranih riječi nije identifikator (vidi [Rezervirane riječi](#rezervirane-riječi)).
- Identifikatori u dvostrukim navodnicima (`"ime"`) nisu podržani: `"` je nepoznat znak (`unexpected character '"'`).
- Implementacija: `src/common/ident.h` (`identKey`, `identEquals`), leksička pravila u `src/sql/tokenizer.cpp`.

---

## Gramatika (EBNF)

_Popunjava se u fazi 7 (parser-subagent)._

---

## Prioritet operatora

_Popunjava se u fazi 7 (parser-subagent)._

---

## Podržane naredbe

### DDL (Data Definition Language)

_Popunjava se u fazi 7 (parser-subagent)._

### DML (Data Manipulation Language)

_Popunjava se u fazi 7 (parser-subagent)._

### SELECT

_Popunjava se u fazi 7 (parser-subagent)._

---

## Izvan opsega

Sljedeće naredbe/konstrukcije nisu podržane:

- Subupiti
- `GROUP BY`, agregatne funkcije (`COUNT`, `SUM`…), `HAVING`
- `ORDER BY`, `LIMIT`, `DISTINCT`
- Outer joinovi (`LEFT`, `RIGHT`, `FULL`)
- `UNION`
- Transakcije
- Constraints (`PRIMARY KEY`, `UNIQUE`, `FOREIGN KEY`)
- View-ovi
- Aritmetika u izrazima

Parser ih odbija s jasnom greškom.

---

## Poruke o greškama

_Popunjava se u fazi 7 (parser-subagent)._

Vrste grešaka:

- Greške parsiranja — s pozicijom (redak/stupac)
- Nepoznata tablica — `no such table: x`
- Nepoznat stupac — `no such column: x`
- Dvosmislen stupac — `ambiguous column: x`
- Tablica već postoji
- Dupli stupac
- Nepoznat tip
- Greška tipa
- Krivi broj vrijednosti
- Nepodržana sintaksa
