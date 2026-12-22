-- Phase 9.10: after both concurrent writers: nothing lost, nothing broken,
-- (writer switches: how often the row order changes from A to B; SQLite's
-- busy handler polls, so one writer may get all its turns first).
.timeout 600000
select 'conc: total ' || count(*) || ', A ' || sum(who = 'A') || ', B ' || sum(who = 'B') || ', sum ' || sum(n) from c;
select 'conc: writer switches ' || count(*) from c x join c y on y.rowid = x.rowid + 1 where x.who <> y.who;
select 'conc: integrity ' || integrity_check from pragma_integrity_check;
