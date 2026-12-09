-- §13: vrijednosti veće od 127 (id = 1000) i veće od 255, 32767, 2^31 se ispravno uspoređuju i nalaze.
CREATE TABLE t (id INTEGER, label TEXT);
INSERT INTO t VALUES (1, 'one'), (127, 'm127'), (128, 'p128'), (255, 'p255'), (256, 'p256'), (1000, 'k'), (32768, 'big'), (2147483648, 'huge'), (-1000, 'neg');
SELECT * FROM t WHERE id = 1000;
SELECT label FROM t WHERE id > 127;
SELECT label FROM t WHERE id >= 1000;
SELECT label FROM t WHERE id < 0;
SELECT label FROM t WHERE id = 2147483648;
CREATE INDEX idx_h ON t(id) USING HASH;
SELECT label FROM t WHERE id = 1000;
SELECT label FROM t WHERE id = 2147483648;
CREATE INDEX idx_b ON t(id) USING BTREE;
SELECT label FROM t WHERE id >= 128;
SELECT label FROM t WHERE id < 128;
