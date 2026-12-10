/*
 * (c) Copyright 2026 Huw Rogers
 * This code is licensed by the MIT license (see LICENSE for details)
 */

import java.net.InetSocketAddress;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.UUID;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Function;

import io.fixprotocol.silverflash.auth.SimpleDirectory;
import io.fixprotocol.silverflash.buffer.SingleBufferSupplier;
import io.fixprotocol.silverflash.fixp.Engine;
import io.fixprotocol.silverflash.fixp.FixpSession;
import io.fixprotocol.silverflash.fixp.SessionReadyFuture;
import io.fixprotocol.silverflash.fixp.auth.SimpleAuthenticator;
import io.fixprotocol.silverflash.fixp.messages.FlowType;
import io.fixprotocol.silverflash.frame.sofh.SofhFrameEncoder;
import io.fixprotocol.silverflash.frame.sofh.SofhFrameSpliterator;
import io.fixprotocol.silverflash.transport.TcpAcceptor;
import io.fixprotocol.silverflash.transport.TcpConnectorTransport;
import io.fixprotocol.silverflash.transport.Transport;

public final class Peer {
  private static final UUID ID = UUID.fromString("12345678-9abc-4def-b012-3456789abcde");
  private static final String CREDENTIALS = "PeerFixture";

  private static ByteBuffer message(long value) {
    ByteBuffer frame = ByteBuffer.allocate(30).order(ByteOrder.LITTLE_ENDIAN);
    frame.order(ByteOrder.BIG_ENDIAN).putInt(24).putShort((short) 0xeb50);
    frame.order(ByteOrder.LITTLE_ENDIAN).putShort((short) 16).putShort((short) 1)
      .putShort((short) 100).putShort((short) 0).putLong(value).putLong(value);
    return frame;
  }

  private static FixpSession build(Engine engine, Transport transport,
      CountDownLatch received, AtomicReference<Throwable> error) {
    return FixpSession.builder().withReactor(engine.getReactor()).withTransport(transport)
      .withBufferSupplier(new SingleBufferSupplier(ByteBuffer.allocateDirect(16384)
        .order(ByteOrder.LITTLE_ENDIAN)))
      .withMessageFrameEncoder(new SofhFrameEncoder())
      .withMessageFramer(new SofhFrameSpliterator())
      .withMessageStore(engine.getStore())
      .withExceptionConsumer(error::set)
      .withOutboundFlow(FlowType.Idempotent)
      .withOutboundKeepaliveInterval(1000)
      .withMessageConsumer((buffer, session, seq) -> {
        ByteBuffer view = buffer.duplicate().order(ByteOrder.LITTLE_ENDIAN);
        int start = view.position();
        System.out.printf("APP seq=%d value=%d schema=%d template=%d%n", seq,
          view.getLong(start + 8), view.getShort(start + 4), view.getShort(start + 2));
        received.countDown();
      })
      .withClientCredentials(CREDENTIALS.getBytes(StandardCharsets.US_ASCII))
      .withSessionId(ID)
      .build();
  }

  @SuppressWarnings({"rawtypes", "unchecked"})
  public static void main(String[] args) throws Exception {
    if (args.length != 2 || (!args[0].equals("client") && !args[0].equals("server")))
      throw new IllegalArgumentException("usage: Peer client|server PORT");
    boolean server = args[0].equals("server");
    InetSocketAddress address = new InetSocketAddress("127.0.0.1", Integer.parseInt(args[1]));
    SimpleDirectory directory = new SimpleDirectory();
    directory.add(CREDENTIALS);
    AtomicReference<Throwable> error = new AtomicReference<>();
    CountDownLatch received = new CountDownLatch(1);
    try (Engine engine = Engine.builder()
        .withAuthenticator(new SimpleAuthenticator().withDirectory(directory))
        .withExceptionConsumer(error::set).build()) {
      engine.open();
      SessionReadyFuture ready = new SessionReadyFuture(ID, engine.getReactor());
      if (server) {
        AtomicReference<FixpSession> accepted = new AtomicReference<>();
        Function<Transport, FixpSession> onAccept = transport -> {
          FixpSession session = FixpSession.builder().asServer().withReactor(engine.getReactor())
            .withTransport(transport)
            .withBufferSupplier(new SingleBufferSupplier(ByteBuffer.allocateDirect(16384)
              .order(ByteOrder.LITTLE_ENDIAN)))
            .withMessageFrameEncoder(new SofhFrameEncoder())
            .withMessageFramer(new SofhFrameSpliterator())
            .withMessageStore(engine.getStore())
            .withExceptionConsumer(error::set)
            .withOutboundFlow(FlowType.Idempotent)
            .withOutboundKeepaliveInterval(1000)
            .withMessageConsumer((buffer, owner, seq) -> {
              ByteBuffer view = buffer.duplicate().order(ByteOrder.LITTLE_ENDIAN);
              int start = view.position();
              System.out.printf("APP seq=%d value=%d schema=%d template=%d%n", seq,
                view.getLong(start + 8), view.getShort(start + 4), view.getShort(start + 2));
              received.countDown();
            }).build();
          accepted.set(session);
          session.open();
          return session;
        };
        try (TcpAcceptor listener = new TcpAcceptor(
            engine.getIOReactor().getSelector(), address, onAccept)) {
          listener.open().get(5, TimeUnit.SECONDS);
          System.out.printf("READY port=%d%n", address.getPort());
          ready.get(5, TimeUnit.SECONDS);
          System.out.println("ESTABLISHED client=Idempotent server=Idempotent encoding=eb50");
          if (!received.await(5, TimeUnit.SECONDS)) throw new IllegalStateException("no order");
          FixpSession session = accepted.get();
          session.send(message(200));
          System.out.println("RESULT ok");
          // The fixture driver closes stdin after it has verified the report.
          System.in.read();
          session.close();
        }
      } else {
        Transport transport = new TcpConnectorTransport(engine.getIOReactor().getSelector(), address);
        FixpSession session = build(engine, transport, received, error);
        session.open().get(5, TimeUnit.SECONDS);
        ready.get(5, TimeUnit.SECONDS);
        System.out.println("ESTABLISHED client=Idempotent server=Idempotent encoding=eb50");
        session.send(message(100));
        if (!received.await(5, TimeUnit.SECONDS))
          throw new IllegalStateException("no report");
        System.out.println("RESULT ok");
        session.close();
      }
      if (error.get() != null) throw new IllegalStateException(error.get());
    }
    // The pinned TcpAcceptor leaves its executor running after closing the listener.
    if (server) System.exit(0);
  }
}
