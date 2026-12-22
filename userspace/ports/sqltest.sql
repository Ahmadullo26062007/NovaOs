-- sqltest.sql: run by the SQLite 3 shell (sqlite3.exe, mingw-w64 build) on
-- NovaOS with a database on the FAT disk. Phase 9.8.
.bail on
.log stderr
SELECT 'sqlite: version ' || sqlite_version();
CREATE TABLE IF NOT EXISTS t(id INTEGER PRIMARY KEY, name TEXT NOT NULL, score REAL);
INSERT INTO t(name, score) VALUES ('nova', 9.5), ('wine', 8.25), ('lua', 7.0);
CREATE TABLE IF NOT EXISTS big(x INTEGER PRIMARY KEY, y INTEGER);
WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM c WHERE x < 5000)
INSERT INTO big SELECT x, x * x FROM c;
CREATE INDEX IF NOT EXISTS big_y ON big(y);
SELECT 'sqlite: rows ' || count(*) || ', sum ' || sum(y) FROM big;
BEGIN;
DELETE FROM big WHERE x > 10;
SELECT 'sqlite: in transaction ' || count(*) FROM big;
ROLLBACK;
SELECT 'sqlite: after rollback ' || count(*) FROM big;
SELECT 'sqlite: best ' || name || ' ' || printf('%.2f', score) FROM t ORDER BY score DESC LIMIT 1;
SELECT 'sqlite: avg ' || printf('%.4f', avg(score)) FROM t;
SELECT 'sqlite: json ' || json_object('n', count(*), 'max', max(x)) FROM big;
SELECT 'sqlite: integrity ' || integrity_check FROM pragma_integrity_check;
SELECT 'sqlite: done';
