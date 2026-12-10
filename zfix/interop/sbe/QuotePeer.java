// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

import interop.book.BookDecoder;
import interop.book.BookEncoder;
import interop.quote.QuoteDecoder;
import interop.quote.QuoteEncoder;
import interop.quote.Side;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import org.agrona.concurrent.UnsafeBuffer;

public final class QuotePeer {
  private static final long QUOTE_ID = 0x0102030405060708L;
  private static final int CATALOG_ID = 0x01234567;
  private static final byte[] ANNOTATION = {0, (byte)0xff, (byte)0x80};
  private static final byte[] MARKER = {(byte)0xff, 0, 'Q'};
  private static final byte[] EMPTY = {};
  private static final byte[] PAYLOAD = payload();

  private static byte[] payload() {
    byte[] bytes = new byte[259];
    for (int i = 0; i < 256; ++i) bytes[i] = (byte)i;
    bytes[256] = (byte)0x80;
    bytes[257] = (byte)0xff;
    return bytes;
  }

  private static void require(boolean valid, String field) {
    if (!valid) throw new IllegalStateException("wire mismatch in " + field);
  }

  private static int writeQuote(UnsafeBuffer buffer) {
    var header = new interop.quote.MessageHeaderEncoder();
    var quote = new QuoteEncoder().wrapAndApplyHeader(buffer, 0, header).quoteId(QUOTE_ID);
    var levels = quote.levelsCount(2);
    levels.next().side(Side.Bid).price(-73).quantity(17).venue("X");
    levels.next().side(Side.Offer).price(81).quantity(300).venue("μ");
    quote.symbol("EUR/USD").note("");
    return header.encodedLength() + quote.encodedLength();
  }

  private static void readQuote(UnsafeBuffer buffer) {
    var header = new interop.quote.MessageHeaderDecoder().wrap(buffer, 0);
    require(header.blockLength() == 8 && header.templateId() == 1 &&
        header.schemaId() == 41 && header.version() == 0, "quote header");
    var quote = new QuoteDecoder().wrap(
        buffer, header.encodedLength(), header.blockLength(), header.version());
    require(quote.quoteId() == QUOTE_ID, "quote ID");
    var levels = quote.levels();
    require(levels.count() == 2, "level count");
    levels.next();
    require(levels.side() == Side.Bid && levels.price() == -73 &&
        levels.quantity() == 17 && levels.venue().equals("X"), "bid");
    levels.next();
    require(levels.side() == Side.Offer && levels.price() == 81 &&
        levels.quantity() == 300 && levels.venue().equals("μ"), "offer");
    require(quote.symbol().equals("EUR/USD") && quote.note().isEmpty(), "symbol and note");
    require(header.encodedLength() + quote.encodedLength() == buffer.capacity(), "quote length");
  }

  private static int writeBook(UnsafeBuffer buffer) {
    var header = new interop.book.MessageHeaderEncoder();
    var book = new BookEncoder().wrapAndApplyHeader(buffer, 0, header).catalogId(CATALOG_ID);
    var markets = book.marketsCount(2);
    var orders = markets.next().marketId(0x1234).ordersCount(2);
    orders.next().token(0x55667788L).lots(-7).putAnnotation(ANNOTATION, 0, ANNOTATION.length);
    orders.next().token(0x10111213L).lots(513).putAnnotation(EMPTY, 0, 0);
    markets.putMarker(MARKER, 0, MARKER.length);
    markets.next().marketId(0x6688).ordersCount(0);
    markets.putMarker(EMPTY, 0, 0);
    var checks = book.checksCount(2);
    checks.next().code(0x7fee);
    checks.next().code(0x1122);
    book.putPayload(PAYLOAD, 0, PAYLOAD.length);
    return header.encodedLength() + book.encodedLength();
  }

  private static void readBook(UnsafeBuffer buffer) {
    var header = new interop.book.MessageHeaderDecoder().wrap(buffer, 0);
    require(header.blockLength() == 4 && header.templateId() == 1 &&
        header.schemaId() == 42 && header.version() == 0, "book header");
    var book = new BookDecoder().wrap(
        buffer, header.encodedLength(), header.blockLength(), header.version());
    require(book.catalogId() == CATALOG_ID, "catalog ID");
    var markets = book.markets();
    require(markets.count() == 2, "market count");
    markets.next();
    require(markets.marketId() == 0x1234, "first market");
    var orders = markets.orders();
    require(orders.count() == 2, "order count");
    orders.next();
    require(orders.token() == 0x55667788L && orders.lots() == -7 &&
        orders.annotationLength() == ANNOTATION.length, "first order");
    byte[] annotation = new byte[ANNOTATION.length];
    orders.getAnnotation(annotation, 0, annotation.length);
    require(Arrays.equals(annotation, ANNOTATION), "order annotation bytes");
    orders.next();
    require(orders.token() == 0x10111213L && orders.lots() == 513 &&
        orders.annotationLength() == 0, "second order");
    orders.getAnnotation(EMPTY, 0, 0);
    require(markets.markerLength() == MARKER.length, "market marker length");
    byte[] marker = new byte[MARKER.length];
    markets.getMarker(marker, 0, marker.length);
    require(Arrays.equals(marker, MARKER), "market marker bytes");
    markets.next();
    require(markets.marketId() == 0x6688 && markets.orders().count() == 0 &&
        markets.markerLength() == 0, "second market");
    markets.getMarker(EMPTY, 0, 0);
    var checks = book.checks();
    require(checks.count() == 2 && checks.next().code() == 0x7fee &&
        checks.next().code() == 0x1122, "checks after nested groups");
    require(book.payloadLength() == PAYLOAD.length, "257-plus byte payload length");
    byte[] payload = new byte[PAYLOAD.length];
    book.getPayload(payload, 0, payload.length);
    require(Arrays.equals(payload, PAYLOAD), "book payload bytes");
    require(header.encodedLength() + book.encodedLength() == buffer.capacity(), "book length");
  }

  public static void main(String[] args) throws Exception {
    require(args.length == 3 && (args[1].equals("quote") || args[1].equals("book")),
        "command arguments");
    boolean quote = args[1].equals("quote");
    Path path = Path.of(args[2]);
    switch (args[0]) {
      case "write" -> {
        byte[] output = new byte[1024];
        var buffer = new UnsafeBuffer(output);
        int size = quote ? writeQuote(buffer) : writeBook(buffer);
        Files.write(path, Arrays.copyOf(output, size));
      }
      case "read" -> {
        var buffer = new UnsafeBuffer(Files.readAllBytes(path));
        if (quote) readQuote(buffer);
        else readBook(buffer);
      }
      default -> throw new IllegalArgumentException("operation must be read or write");
    }
  }
}
