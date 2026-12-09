-- §13: stupac koji je u svim redovima NULL.
CREATE TABLE t (id INTEGER, x INTEGER, s TEXT);
INSERT INTO t VALUES (1, NULL, NULL), (2, NULL, NULL), (3, NULL, NULL);
SELECT * FROM t;
-- NULL = NULL je UNKNOWN: nijedan red
SELECT id FROM t WHERE x = 1;
SELECT id FROM t WHERE x = x;
SELECT id FROM t WHERE x <> 1;
SELECT id FROM t WHERE x > 0;
-- IS NULL / IS NOT NULL
SELECT id FROM t WHERE x IS NULL;
SELECT id FROM t WHERE x IS NOT NULL;
-- isto s indeksima (NULL se ne upisuje u indeks)
CREATE INDEX idx_x_hash ON t(x) USING HASH;
CREATE INDEX idx_x_btree ON t(x) USING BTREE;
SELECT id FROM t WHERE x = 1;
SELECT id FROM t WHERE x >= 0;
SELECT id FROM t WHERE x IS NULL;
SELECT s FROM t WHERE s = 'a';
