-- §13: UPDATE / DELETE bez podudaranja mijenja 0 redaka i ne dira tablicu.
CREATE TABLE t (id INTEGER, v TEXT);
INSERT INTO t VALUES (1, 'a'), (2, 'b'), (3, NULL);
UPDATE t SET v = 'z' WHERE id = 999;
DELETE FROM t WHERE id = 999;
-- NULL u uvjetu: nikad TRUE
UPDATE t SET v = 'z' WHERE v = NULL;
DELETE FROM t WHERE v = NULL;
SELECT * FROM t;
CREATE INDEX idx_id ON t(id) USING HASH;
UPDATE t SET v = 'z' WHERE id = 999;
DELETE FROM t WHERE id = 999;
SELECT * FROM t WHERE id = 1;
SELECT * FROM t;
