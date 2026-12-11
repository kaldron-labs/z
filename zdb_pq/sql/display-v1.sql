-- This code is licensed by the MIT license (see LICENSE for details)
-- Inspection functions for the ZdbPQ portable storage format, version 1.

CREATE OR REPLACE FUNCTION zdb.display_v1_uint(value bytea, width integer)
RETURNS numeric
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$
  WITH RECURSIVE bytes(pos, coefficient) AS (
    SELECT 0, 0::numeric WHERE octet_length(value) = width
    UNION ALL
    SELECT pos + 1, coefficient * 256 + get_byte(value, pos)
    FROM bytes
    WHERE pos < width
  )
  SELECT coefficient FROM bytes WHERE pos = width
$$;

CREATE OR REPLACE FUNCTION zdb.uint8_text(value bytea)
RETURNS text
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$ SELECT zdb.display_v1_uint(value, 1)::text $$;

CREATE OR REPLACE FUNCTION zdb.uint16_text(value bytea)
RETURNS text
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$ SELECT zdb.display_v1_uint(value, 2)::text $$;

CREATE OR REPLACE FUNCTION zdb.uint32_text(value bytea)
RETURNS text
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$ SELECT zdb.display_v1_uint(value, 4)::text $$;

CREATE OR REPLACE FUNCTION zdb.uint64_text(value bytea)
RETURNS text
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$ SELECT zdb.display_v1_uint(value, 8)::text $$;

CREATE OR REPLACE FUNCTION zdb.uint128_text(value bytea)
RETURNS text
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$ SELECT zdb.display_v1_uint(value, 16)::text $$;

CREATE OR REPLACE FUNCTION zdb.int8_text(value bytea)
RETURNS text
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$ SELECT (zdb.display_v1_uint(value, 1) - 128)::text $$;

CREATE OR REPLACE FUNCTION zdb.int128_text(value bytea)
RETURNS text
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$
  SELECT (zdb.display_v1_uint(value, 16) - 170141183460469231731687303715884105728)::text
$$;

CREATE OR REPLACE FUNCTION zdb.decimal_text(value bytea)
RETURNS text
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$
  SELECT CASE WHEN coefficient = 0 THEN 'NaN'
    ELSE trim_scale(
      (coefficient - 170141183460469231731687303715884105728)
        * 0.000000000000000001)::text
    END
  FROM (SELECT zdb.display_v1_uint(value, 16) AS coefficient) AS decoded
$$;

CREATE OR REPLACE FUNCTION zdb.fixed_text(value bytea)
RETURNS text
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$ SELECT zdb.decimal_text(value) $$;

CREATE OR REPLACE FUNCTION zdb.time_text(value bytea)
RETURNS text
LANGUAGE SQL STABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$
  SELECT CASE
    WHEN seconds BETWEEN -62135596800 AND 253402300799
        AND nanoseconds BETWEEN 0 AND 999999999
    THEN to_char(
      date '1970-01-01' + (seconds / 86400)::integer
        + (seconds % 86400) * interval '1 second',
      'YYYY-MM-DD"T"HH24:MI:SS')
      || '.' || lpad(nanoseconds::text, 9, '0') || 'Z'
    ELSE '(' || seconds || ',' || nanoseconds || ')'
    END
  FROM (
    SELECT
      (zdb.display_v1_uint(substring(value, 1, 8), 8) - 9223372036854775808)::bigint AS seconds,
      (zdb.display_v1_uint(substring(value, 9, 8), 8) - 9223372036854775808)::bigint AS nanoseconds
    WHERE octet_length(value) = 16
  ) AS decoded
$$;

CREATE OR REPLACE FUNCTION zdb.datetime_text(value bytea)
RETURNS text
LANGUAGE SQL STABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$ SELECT zdb.time_text(value) $$;

CREATE OR REPLACE FUNCTION zdb.bitmap_text(value bytea)
RETURNS text
LANGUAGE SQL IMMUTABLE STRICT PARALLEL SAFE
SET search_path = pg_catalog
AS $$
  WITH set_bits AS (
    SELECT (byte / 8 * 8 + (7 - byte % 8)) * 8 + bit AS pos
    FROM generate_series(0, octet_length(value)::bigint - 1) AS bytes(byte)
    CROSS JOIN generate_series(0, 7) AS bits(bit)
    WHERE octet_length(value) % 8 = 0
      AND (get_byte(value, byte::integer) & (1 << bit)) <> 0
  ), runs AS (
    SELECT min(pos) AS first, max(pos) AS last
    FROM (SELECT pos, pos - row_number() OVER (ORDER BY pos) AS run FROM set_bits) AS numbered
    GROUP BY run
  )
  SELECT CASE WHEN octet_length(value) % 8 = 0 THEN coalesce(
    string_agg(CASE WHEN first = last THEN first::text ELSE first || '-' || last END,
      ',' ORDER BY first), '')
    END
  FROM runs
$$;
