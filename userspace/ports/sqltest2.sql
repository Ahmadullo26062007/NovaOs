-- sqltest2.sql: the second run of sqlite3.exe opens the database written by
-- the first (sqltest.sql), then switches it to WAL mode. Phase 9.8.
.bail on
.log stderr
SELECT 'sqlite: reopened, t has ' || count(*) || ' rows' FROM t;
SELECT 'sqlite: big sum ' || sum(y) FROM big;
PRAGMA journal_mode = WAL;
INSERT INTO t(name, score) VALUES ('wal', 6.5);
SELECT 'sqlite: wal rows ' || count(*) FROM t;
PRAGMA wal_checkpoint(TRUNCATE);
PRAGMA journal_mode = DELETE;
SELECT 'sqlite: second run done';
