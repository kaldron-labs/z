//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>
#include <iostream>

#include <zlib/ZpktEnv.hh>
#ifdef Z_PACKET_CHECK_UTCP
#include <zlib/ZutcpChecksum.hh>
#endif

static auto configuration(ZuCSpan path, bool dpdk)
{
  using Node = ZfCf::AnyNode;
  auto root = ZfCf::newNode<Node::Object>(nullptr);
  Node *config = root.ptr();
  auto &fields = config->data<Node::Object>();
  fields.push(Node::Field{"module", ZfCf::newNode<Node::String>(config, path)});
  fields.push(Node::Field{"interfaces", ZfCf::newNode<Node::Object>(config)});
  if (dpdk) {
    auto eal = ZfCf::newNode<Node::Object>(config);
    Node *options = eal.ptr();
    for (auto key : {"noPCI", "noHuge", "noShconf", "noTelemetry"})
      options->data<Node::Object>().push(Node::Field{
	key, ZfCf::newNode<Node::String>(options, "true")});
    fields.push(Node::Field{"eal", ZuMv(eal)});
  }
  return root;
}

static bool verifyEnvironment(const char *path, bool dpdk)
{
  ZmRef<Zpkt::Env> env = new Zpkt::Env;
  ZtString<> missing;
  missing << path << ".missing";
  try {
    env->init(configuration(missing, dpdk));
    std::cerr << "Packet environment accepted a missing module " << missing << '\n';
    return false;
  } catch (const ZeException &error) {
    ZeLogBuf message;
    error.fn()(message, error);
    ZtString<> text{message.data(), message.length()};
    if (!strstr(text.ndata(), "failed to load") || !strstr(text.ndata(), missing.ndata())) {
      std::cerr << error << '\n';
      return false;
    }
  }

  try {
    env->init(configuration(path, dpdk));
  } catch (const ZeException &error) {
    std::cerr << error << '\n';
    return false;
  }
  auto finalized = env->final();
  if (finalized.is<void>()) return true;
  std::cerr << finalized.p<ZeException>() << '\n';
  return false;
}

int main(int argc, char **argv)
{
#ifdef Z_PACKET_CHECK_UTCP
  const uint8_t sample[]{0x12, 0x34};
  if (Zutcp::TCPChecksum::sum(sample, sizeof(sample)) != 0x1234) return 1;
#endif
  if (argc < 3 || !(argc & 1)) return 2;
  for (int i = 1; i < argc; i += 2)
    if (!verifyEnvironment(argv[i + 1], ZuCSpan{argv[i]} == "dpdk")) return 3;
}
