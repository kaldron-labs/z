-- This code is licensed by the MIT license (see LICENSE for details)
-- Run with ON_ERROR_STOP as a reader after applying display-v1.sql.

SET TIME ZONE 'Pacific/Auckland';

DO $$
DECLARE
  mismatch text;
BEGIN
  SELECT string_agg(label, ', ' ORDER BY label) INTO mismatch
  FROM (VALUES
    ('uint8 maximum', zdb.uint8_text('\xff'), '255'),
    ('uint16 maximum', zdb.uint16_text('\xffff'), '65535'),
    ('uint32 maximum', zdb.uint32_text('\xffffffff'), '4294967295'),
    ('uint64 maximum', zdb.uint64_text('\xffffffffffffffff'), '18446744073709551615'),
    ('uint128 maximum', zdb.uint128_text('\xffffffffffffffffffffffffffffffff'),
      '340282366920938463463374607431768211455'),
    ('int8 minimum', zdb.int8_text('\x00'), '-128'),
    ('int8 maximum', zdb.int8_text('\xff'), '127'),
    ('int128 minimum', zdb.int128_text('\x00000000000000000000000000000000'),
      '-170141183460469231731687303715884105728'),
    ('int128 maximum', zdb.int128_text('\xffffffffffffffffffffffffffffffff'),
      '170141183460469231731687303715884105727'),
    ('positive decimal unit', zdb.decimal_text('\x80000000000000000000000000000001'),
      '0.000000000000000001'),
    ('negative decimal unit', zdb.decimal_text('\x7fffffffffffffffffffffffffffffff'),
      '-0.000000000000000001'),
    ('decimal zero', zdb.decimal_text('\x80000000000000000000000000000000'), '0'),
    ('decimal sentinel', zdb.decimal_text('\x00000000000000000000000000000000'), 'NaN'),
    ('negative decimal limit', zdb.decimal_text('\x34c4b357a5793b85f675ddc000000001'),
      '-99999999999999999999.999999999999999999'),
    ('positive decimal limit', zdb.decimal_text('\xcb3b4ca85a86c47a098a223fffffffff'),
      '99999999999999999999.999999999999999999'),
    ('decimal trailing zeros', zdb.decimal_text('\x80000000000000001121d33597384000'), '1.2345'),
    ('pre-epoch nanosecond', zdb.time_text('\x7fffffffffffffff800000003b9ac9ff'),
      '1969-12-31T23:59:59.999999999Z'),
    ('earliest UTC year', zdb.datetime_text('\x7ffffff1886e09008000000000000000'),
      '0001-01-01T00:00:00.000000000Z'),
    ('latest UTC year', zdb.time_text('\x8000003afff4417f800000003b9ac9ff'),
      '9999-12-31T23:59:59.999999999Z'),
    ('outside UTC year range', zdb.time_text('\x8000003afff441808000000000000000'),
      '(253402300800,0)'),
    ('negative nanoseconds', zdb.time_text('\x7ffffffffffffffe7fffffffffffffff'), '(-2,-1)'),
    ('overlarge nanoseconds', zdb.time_text('\x8000000000000000800000003b9aca00'),
      '(0,1000000000)'),
    ('time sentinel', zdb.time_text('\x00000000000000008000000000000000'),
      '(-9223372036854775808,0)'),
    ('empty bitmap', zdb.bitmap_text('\x'), ''),
    ('zero bitmap words', zdb.bitmap_text('\x00000000000000000000000000000000'), ''),
    ('bitmap bit 64', zdb.bitmap_text('\x00000000000000000000000000000001'), '64'),
    ('bitmap word boundary', zdb.bitmap_text('\x800000000000001500000000000000030000000000000000'),
      '0,2,4,63-65'),
    ('null integer', zdb.uint8_text(NULL), NULL),
    ('null decimal', zdb.decimal_text(NULL), NULL),
    ('null time', zdb.time_text(NULL), NULL),
    ('null bitmap', zdb.bitmap_text(NULL), NULL),
    ('malformed unsigned', zdb.uint16_text('\xff'), NULL),
    ('malformed signed', zdb.int8_text('\xffff'), NULL),
    ('malformed decimal', zdb.decimal_text('\x'), NULL),
    ('malformed time', zdb.time_text('\x0000000000000000'), NULL),
    ('malformed bitmap', zdb.bitmap_text('\xff'), NULL),
    ('vector ordinality',
      (SELECT string_agg(zdb.uint8_text(value), ',' ORDER BY ordinal)
        FROM unnest(ARRAY['\xff'::bytea, '\x00'::bytea, '\x01'::bytea])
          WITH ORDINALITY AS vector(value, ordinal)), '255,0,1'),
    ('metadata version',
      (SELECT zdb.uint32_text(value) FROM zdb.meta WHERE id = 'storageVersion'), '1')
  ) AS cases(label, actual, expected)
  WHERE actual IS DISTINCT FROM expected;

  IF mismatch IS NOT NULL THEN
    RAISE EXCEPTION 'display-v1 mismatch: %', mismatch;
  END IF;
END
$$;
