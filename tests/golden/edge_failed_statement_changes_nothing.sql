-- §13: naredba koja pukne na kasnijem retku ne ostavlja tablicu djelomično promijenjenu.
-- (Aritmetike nema, pa se greške izazivaju krivim tipom/brojem vrijednosti u kasnijem retku.
--  Greške usred primjene pokriva unit test dml_atomicity_test.)
CREATE TABLE t (id INTEGER, v TEXT);
INSERT INTO t VALUES (1, 'a'), (2, 'b'), (3, 'c');
CREATE INDEX idx_id ON t(id) USING HASH;
-- INSERT: drugi red ima krivi tip, prvi se ne smije upisati
INSERT INTO t VALUES (10, 'x'), ('bad', 'y'), (12, 'z');
-- INSERT: treći red ima krivi broj vrijednosti
INSERT INTO t VALUES (20, 'x'), (21, 'y'), (22);
-- INSERT: zadnji red je krivog tipa u drugom stupcu
INSERT INTO t VALUES (30, 'x'), (31, 'y'), (32, 5);
SELECT * FROM t;
SELECT * FROM t WHERE id = 10;
SELECT * FROM t WHERE id = 20;
SELECT * FROM t WHERE id = 30;
-- UPDATE s greškom tipa nad svim redovima
UPDATE t SET id = 'x' WHERE id >= 1;
SELECT * FROM t;
SELECT * FROM t WHERE id = 1;
-- UPDATE: nepoznat stupac i greška tipa u uvjetu
UPDATE t SET nope = 1;
UPDATE t SET id = 5 WHERE v > 3;
SELECT * FROM t;
-- DELETE s greškom tipa u uvjetu
DELETE FROM t WHERE v > 3;
SELECT * FROM t;
SELECT * FROM t WHERE id = 1;
