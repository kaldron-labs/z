-- Run against each storage mode with psql -X -v ON_ERROR_STOP=1.
-- Pass -v portable=on for built-in types or -v portable=off for PGXS types.

\if :portable
  \set shard_type bytea
  \set un_type bytea
  \set sn_type bytea
  \set vec_type 'bytea[]'
  \set shard_expr 'decode(lpad(to_hex(i % 8), 2, ''0''), ''hex'')'
  \set un_expr 'int8send(i)'
  \set sn_expr 'int8send(0) || int8send(i * 2)'
  \set group_expr 'int8send(i % 100)'
  \set elem_expr 'int8send(i % 1000)'
  \set shard_key 'decode(''02'', ''hex'')'
  \set group_key 'int8send(42)'
  \set vector_key 'ARRAY[int8send(542)]'
\else
  \set shard_type uint1
  \set un_type uint8
  \set sn_type uint16
  \set vec_type 'uint8[]'
  \set shard_expr '(i % 8)::text::uint1'
  \set un_expr 'i::text::uint8'
  \set sn_expr '(i * 2)::text::uint16'
  \set group_expr '(i % 100)::text::uint8'
  \set elem_expr '(i % 1000)::text::uint8'
  \set shard_key '''2''::uint1'
  \set group_key '''42''::uint8'
  \set vector_key 'ARRAY[''542''::uint8]'
\endif

SELECT current_setting('server_version') AS server_version,
  current_setting('block_size') AS block_size,
  current_setting('shared_buffers') AS shared_buffers,
  current_setting('temp_buffers') AS temp_buffers,
  current_setting('random_page_cost') AS random_page_cost;

CREATE TEMP TABLE pq_key_probe (
  "_shard" :shard_type NOT NULL,
  "_un" :un_type NOT NULL,
  "_sn" :sn_type NOT NULL,
  grp :un_type NOT NULL,
  vec :vec_type NOT NULL,
  id integer NOT NULL,
  PRIMARY KEY ("_shard", "_un")
);
INSERT INTO pq_key_probe
SELECT :shard_expr, :un_expr, :sn_expr, :group_expr,
  CASE WHEN i % 3 = 0 THEN ARRAY[:elem_expr, :elem_expr] ELSE ARRAY[:elem_expr] END, i
FROM generate_series(1, 100000) AS ids(i);

CREATE INDEX pq_key_probe_cont ON pq_key_probe (grp, vec DESC, id);
VACUUM ANALYZE pq_key_probe;

SELECT pg_relation_size('pq_key_probe') AS heap_bytes,
  pg_relation_size('pq_key_probe_pkey') AS recovery_index_bytes,
  pg_relation_size('pq_key_probe_cont') AS continuation_index_bytes;

EXPLAIN (ANALYZE, BUFFERS)
SELECT grp, vec, id FROM pq_key_probe
WHERE grp = :group_key AND (vec < :vector_key OR (vec = :vector_key AND id > 50542))
ORDER BY grp, vec DESC, id LIMIT 25;

EXPLAIN (ANALYZE, BUFFERS)
SELECT "_un", "_sn" FROM pq_key_probe
WHERE "_shard" = :shard_key ORDER BY "_un" DESC LIMIT 1;

-- Verify identical cursor results across the two representations.
SELECT array_agg(id ORDER BY vec DESC, id) AS continuation_ids FROM (
  SELECT vec, id FROM pq_key_probe
  WHERE grp = :group_key AND (vec < :vector_key OR (vec = :vector_key AND id > 50542))
  ORDER BY vec DESC, id LIMIT 25
) AS continuation;
SELECT id AS recovered_id FROM pq_key_probe
WHERE "_shard" = :shard_key ORDER BY "_un" DESC LIMIT 1;
