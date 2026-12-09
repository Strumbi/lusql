-- Svaka vrsta greške iz §12 sa zasebnom porukom.
CREATE TABLE t (a INTEGER, b TEXT);
CREATE TABLE u (a INTEGER, c TEXT);
INSERT INTO t VALUES (1, 'x');
INSERT INTO u VALUES (1, 'y');

-- parse greška s pozicijom (redak / stupac)
SELET * FROM t;
-- parse greška u drugom retku naredbe: pozicija je apsolutna u datoteci
SELECT *
  FROM;
-- nepoznata tablica
SELECT * FROM x;
-- nepoznat stupac
SELECT z FROM t;
-- dvosmislen stupac
SELECT a FROM t JOIN u ON t.a = u.a;
-- tablica već postoji
CREATE TABLE t (q INTEGER);
-- dupli stupac u CREATE TABLE
CREATE TABLE d (a INTEGER, a TEXT);
-- nepoznat tip
CREATE TABLE f (a FOO);
-- greška tipa u usporedbi
SELECT * FROM t WHERE a > 'x';
-- greška tipa u INSERT-u
INSERT INTO t VALUES ('s', 'x');
-- krivi broj vrijednosti u INSERT-u (premalo i previše)
INSERT INTO t VALUES (1);
INSERT INTO t VALUES (1, 'x', 3);
-- nepodržana sintaksa (izvan opsega)
SELECT COUNT(*) FROM t;
SELECT * FROM t GROUP BY a;
SELECT * FROM t WHERE a != 1;
DROP INDEX i;
-- poslije svih grešaka tablica je nepromijenjena
SELECT * FROM t;
