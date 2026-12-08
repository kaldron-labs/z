//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>
#include <string.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>

#include <zof/ZiFile.hh>

#include <zof/ZtlsCredentials.hh>
#include <zof/ZtlsPK.hh>

#include <iostream>

#include "ZiTestResidue.hh"

using namespace ZuTestUtil;

#define Ztls_CheckRT_1(x, ...) ZuCheckRT(x, log_(__VA_ARGS__))

static void optionUsage(ZuCSpan name)
{
  std::cerr << "Usage: " << name
	    << " [-q] [-s|--save]\n\n"
	       "Options:\n"
	       "  -q\tquiet output (default when test-harnessed)\n"
	       "  -s\tsave generated keys and display them with openssl\n";
  ::exit(1);
}

static ZuCSpan progName(char **argv)
{
  ZuCSpan name{argv[0]};
  for (int i = name.length(); --i >= 0;) {
    auto c = name[i];
    if (c == '/'
#ifdef _WIN32
      || c == '\\'
#endif
    ) {
      name.offset(i + 1);
      break;
    }
  }
  return name;
}

static bool save = false;

static void parseArgs(int argc, char **argv)
{
  ZuTestUtil::parse(1, argv);
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-q")) {
      verbose = false;
      continue;
    }
    if (!strcmp(argv[i], "-s") || !strcmp(argv[i], "--save")) {
      save = true;
      continue;
    }
    optionUsage(progName(argv));
  }
}

static bool acceptCSR(void *, ZuBSpan) { return true; }
static bool rejectCSR(void *, ZuBSpan) { return false; }

template <typename T> static void checkCSR(const ZmRef<T> &sk, ZuCSpan type)
{
  ZtBArray csr;
  auto	   r = sk->saveCSR(csr);
  if (r.template is<ZeException>()) {
    ZiLog::log(ZuMv(r.template p<ZeException>()));
    Ztls_CheckRT_1(false, type, " CSR generation failed");
    return;
  }

  const unsigned char *ptr = csr.data();
  const unsigned char *end = ptr + csr.length();
  X509_REQ	      *req = d2i_X509_REQ(nullptr, &ptr, csr.length());
  Ztls_CheckRT_1(req && ptr == end, type, " CSR DER parse");
  if (!req || ptr != end) {
    X509_REQ_free(req);
    return;
  }

  Ztls_CheckRT_1(
    X509_NAME_entry_count(X509_REQ_get_subject_name(req)) == 0, type, " CSR empty subject");
  STACK_OF(X509_EXTENSION) *exts = X509_REQ_get_extensions(req);
  Ztls_CheckRT_1(!exts || sk_X509_EXTENSION_num(exts) == 0, type, " CSR has no extensions");
  sk_X509_EXTENSION_pop_free(exts, X509_EXTENSION_free);

  ZtBArray pubDER;
  r = sk->savePK(pubDER);
  Ztls_CheckRT_1(!r.template is<ZeException>(), type, " CSR public key save");
  if (r.template is<ZeException>()) {
    X509_REQ_free(req);
    return;
  }
  ptr = pubDER.data();
  end = ptr + pubDER.length();
  EVP_PKEY *source = d2i_PUBKEY(nullptr, &ptr, pubDER.length());
  EVP_PKEY *requested = X509_REQ_get_pubkey(req);
  Ztls_CheckRT_1(
    source && ptr == end && requested && EVP_PKEY_eq(source, requested) == 1, type,
    " CSR public key match");
  Ztls_CheckRT_1(
    requested && X509_REQ_verify(req, requested) == 1, type, " CSR signature verification");
  EVP_PKEY_free(requested);
  EVP_PKEY_free(source);
  X509_REQ_free(req);
}

template <typename T> static void checkKey(Ztls::Random &rng, ZuCSpan type)
{
  using namespace Ztls::PK;

  ZmRef<T> sk;

  if constexpr (ZuIsSame<T, RSAPrivate>{}) {
    sk = new T{rng, 2048};
  } else if constexpr (ZuIsSame<T, ECPrivate>{}) {
    sk = new T{rng, OIDs::ECGroupSecp256r1};
  } else if constexpr (ZuIsSame<T, Ed25519Private>{}) {
    sk = new T{rng};
  }

  checkCSR(sk, type);
  Ztls_CheckRT_1(!Ztls::PK::csr(sk->key, nullptr, rejectCSR), type, " CSR sink failure ignored");

  ZtBArray asn;
  {
    auto r = sk->save(asn);
    if (r.template is<ZeException>()) {
      ZiLog::log(ZuMv(r.template p<ZeException>()));
      Ztls_CheckRT_1(false, type, " SK save failed");
      return;
    }
  }
  if (save) {
    ZiFile file;
    if (file.open(ZtString<>{} << type << ".der", ZiFile::Write) == Zi::OK) {
      file.write(&asn[0], asn.length());
      Ztls_CheckRT_1(
	!system(ZtString<>{} << "openssl pkey -inform DER -in " << type << ".der -text -noout"),
	type, " openssl SK inspection failed");
    }
  }
  ZmRef<AnyKey> sk2_;
  LoadSK	loader{rng};
  {
    auto r = loader.load(asn);
    if (r.template is<ZeException>()) {
      ZiLog::log(ZuMv(r.template p<ZeException>()));
      Ztls_CheckRT_1(false, type, " SK load failed");
      return;
    }
    sk2_ = ZuMv(r).template p<ZmRef<AnyKey>>();
  }
  bool skTypeOK = dynamic_cast<T *>(sk2_.ptr());
  Ztls_CheckRT_1(skTypeOK, type, " wrong SK type loaded");
  if (!skTypeOK) return;
  ZmRef<T> sk2{ZuMv(sk2_)};
  ZtBArray asn2;
  {
    auto r = sk2->save(asn2);
    if (r.template is<ZeException>()) {
      ZiLog::log(ZuMv(r.template p<ZeException>()));
      Ztls_CheckRT_1(false, type, " re-saved SK failed");
      return;
    }
  }
  Ztls_CheckRT_1(asn == asn2, type, " SK ASN.1 DER match");
  {
    using PK = T::PK;
    auto r = sk2->mkPK();
    if (r.template is<ZeException>()) {
      ZiLog::log(ZuMv(r.template p<ZeException>()));
      Ztls_CheckRT_1(false, type, " public key generation failed");
      return;
    }
    auto pk = ZuMv(r).template p<0>();
    Ztls_CheckRT_1(
      !Ztls::PK::csr(pk->key, nullptr, acceptCSR), type, " public-only CSR generation succeeded");
    ZtBArray asn3;
    pk->save(asn3);
    if (save) {
      ZiFile file;
      if (file.open(ZtString<>{} << type << "_public.der", ZiFile::Write) == Zi::OK) {
	file.write(&asn3[0], asn3.length());
	Ztls_CheckRT_1(
	  !system(
	    ZtString<>{} << "openssl pkey -pubin -inform DER -in " << type
			 << "_public.der -text -noout"),
	  type, " openssl PK inspection failed");
      }
    }

    LoadPK	  loader;
    ZmRef<AnyKey> pk2_;
    {
      auto r = loader.load(asn3);
      if (r.template is<ZeException>()) {
	ZiLog::log(ZuMv(r.template p<ZeException>()));
	Ztls_CheckRT_1(false, type, " PK load failed");
	return;
      }
      pk2_ = ZuMv(r).template p<ZmRef<AnyKey>>();
    }
    bool pkTypeOK = dynamic_cast<PK *>(pk2_.ptr());
    Ztls_CheckRT_1(pkTypeOK, type, " wrong PK type loaded");
    if (!pkTypeOK) return;
    ZmRef<PK> pk2{ZuMv(pk2_)};
    ZtBArray  asn4;
    {
      auto r = pk2->save(asn4);
      if (r.template is<ZeException>()) {
	ZiLog::log(ZuMv(r.template p<ZeException>()));
	Ztls_CheckRT_1(false, type, " re-saved PK failed");
	return;
      }
    }
    Ztls_CheckRT_1(asn3 == asn4, type, " PK ASN.1 DER match");

    {
      auto    data = ZuBSpan{"foobarbaz"};
      uint8_t digest[Ztls::MD<>::Size];
      {
	Ztls::MD<> md;
	md.update(data);
	md.finish(digest);
      }
      bool verified = false;
      bool verifyReturned = false;
      auto r = sk->sign(
	rng, digest, [&type, &pk, &digest, &verified, &verifyReturned](ZuBSpan signature)
      {
	verifyReturned = true;
	auto r = pk->verify(digest, signature);
	if (r.template is<ZeException>()) {
	  ZiLog::log(ZuMv(r.template p<ZeException>()));
	  Ztls_CheckRT_1(false, type, " signature verification failed");
	  return;
	}
	verified = r.template p<0>();
	Ztls_CheckRT_1(verified, type, " signature verification");
      });
      if (r.template is<ZeException>()) {
	ZiLog::log(ZuMv(r.template p<ZeException>()));
	Ztls_CheckRT_1(false, type, " signing failed");
	return;
      }
      Ztls_CheckRT_1(verifyReturned, type, " signature callback");
    }
  }
}

static void pemChain()
{
  ZuTestScopeRT(pemChain);
  ZiFile::Path name;
  name << "ZtlsPKTest-" << ZuBoxed(Zm::getPID()) << ".pem";
  auto	 path = ZiFile::append(ZiFile::tmpDir(), name);
  ZtString<> pathText{path};
  ZiFile file;
  auto	 opened = file.open(path, ZiFile::Write | ZiFile::Exclusive, 0600);
  ZuCheckRT(opened == Zi::OK);
  if (opened != Zi::OK) return;
  ZuGuard	 cleanup{[&file, &path]()
  {
    file.close();
    ZiFile::remove(path);
  }};
  Ztls_::Context ctx{};
  constexpr char first[] = "-----BEGIN CERTIFICATE-----\nYQ==\n-----END CERTIFICATE-----\n";
  constexpr char last[] = "-----BEGIN CERTIFICATE-----\nYg==\n-----END CERTIFICATE-----\n";
  for (unsigned i = 0; i < ZtlsCertChainBuiltin; ++i)
    ZuCheckRT(file.write(first, (sizeof(first) - 1)) == Zi::OK);
  file.close();
  ZuCheckRT(Ztls::loadCerts(&ctx, pathText.data()));
  ZuCheckRT(ctx.certificates.length() == ZtlsCertChainBuiltin);

  auto append = [&file, &path](ZuCSpan text)
  {
    if (file.open(path, ZiFile::Append) != Zi::OK) return false;
    auto result = file.write(text.data(), text.length());
    file.close();
    return result == Zi::OK;
  };
  ZuCheckRT(append(last));
  ZuCheckRT(Ztls::loadCerts(&ctx, pathText.data()));
  auto intact = [&ctx]()
  {
    if (ctx.certificates.length() != ZtlsCertChainBuiltin + 1) return false;
    for (unsigned i = 0; i < ctx.certificates.length(); ++i) {
      const auto &der = ctx.certificates[i];
      if (der.length() != 1 || der[0] != (i < ZtlsCertChainBuiltin ? 'a' : 'b')) return false;
    }
    return true;
  };
  ZuCheckRT(intact());
  ZuCheckRT(append("-----BEGIN CERTIFICATE-----\n!\n-----END CERTIFICATE-----\n"));
  ZuCheckRT(!Ztls::loadCerts(&ctx, pathText.data()));
  ZuCheckRT(intact());
  ZuCheckRT(file.open(path, ZiFile::WriteOnly) == Zi::OK);
  ZuCheckRT(file.truncate(ZiFile::Offset(INT_MAX) + 1) == Zi::OK);
  file.close();
  ZuCheckRT(!Ztls::loadCerts(&ctx, pathText.data()));
  ZuCheckRT(intact());
}

static void testRSA(Ztls::Random &rng)
{
  ZuTestScopeRT(rsa);
  checkKey<Ztls::PK::RSAPrivate>(rng, "rsa");
  Ztls::PK::RSAPrivate key{rng, 2048};
  // OpenSSL requires an RSA-modulus-sized decryption output buffer.
  uint8_t secret[16], ciphertext[256], recovered[256];
  ZuGuard clear{[&secret, &recovered]()
  {
    ZuClear(secret, sizeof(secret));
    ZuClear(recovered, sizeof(recovered));
  }};
  ZuCheckRT(rng.random(secret));
  auto publicResult = key.mkPK();
  ZuCheckRT(!publicResult.template is<ZeException>());
  if (publicResult.template is<ZeException>()) return;
  auto		 pub = ZuMv(publicResult).template p<ZmRef<Ztls::PK::RSAPublic>>();
  constexpr char label[] = "age-encryption.org/v1/ssh-rsa";
  auto		 encrypted = pub->oaepEncrypt(secret, label, ciphertext);
  ZuCheckRT(!encrypted.template is<ZeException>());
  if (encrypted.template is<ZeException>()) return;
  ZuCheckRT(encrypted.template p<size_t>() == sizeof(ciphertext));
  auto decrypted = key.oaepDecrypt(ciphertext, label, recovered);
  ZuCheckRT(!decrypted.template is<ZeException>());
  if (!decrypted.template is<ZeException>()) {
    ZuCheckRT(decrypted.template p<size_t>() == sizeof(secret));
    ZuCheckRT(!memcmp(secret, recovered, sizeof(secret)));
  }
  ZuCheckRT(key.oaepDecrypt(ciphertext, ZuBSpan{"wrong"}, recovered).template is<ZeException>());
}

static void testEC(Ztls::Random &rng)
{
  ZuTestScopeRT(ec);
  checkKey<Ztls::PK::ECPrivate>(rng, "ec");
}

static void testED25519(Ztls::Random &rng)
{
  ZuTestScopeRT(ed25519);
  checkKey<Ztls::PK::Ed25519Private>(rng, "ed25519");
  Ztls::PK::Ed25519Private key{rng};
  uint8_t		   seed[32], digest[Ztls::MD<Ztls::SHA512>::Size];
  uint8_t		   mapped[32], derived[32];
  ZuGuard		   clear{[&seed, &digest]()
  {
    ZuClear(seed, sizeof(seed));
    ZuClear(digest, sizeof(digest));
  }};
  ZuCheckRT(!key.exportSK(seed).template is<ZeException>());
  Ztls::MD<Ztls::SHA512> sha512;
  sha512.update(seed);
  sha512.finish(digest);
  Ztls::PK::X25519Private x{
    ZuBSpan{digest, 32}
  };
  ZuCheckRT(!x.exportPK(derived).template is<ZeException>());
  ZuCheckRT(!key.exportX25519(mapped).template is<ZeException>());
  ZuCheckRT(!memcmp(mapped, derived, sizeof(mapped)));
  uint8_t invalid[32];
  memset(invalid, 0xff, sizeof(invalid));
  ZuCheckRT(!Ztls::PK::ed25519ToX25519(invalid, mapped));
}

int main(int argc, char **argv)
{
  parseArgs(argc, argv);

  ZiTestResidue::init("ZtlsPKTest");
  ZiLog::init("ZtlsPKTest");
  ZiLog::level(0);
  ZiTestResidue::setLogSink();
  ZiLog::start();

  Ztls::Random rng;
  rng.init();

  ZuTestMain();
  ZuTestCall(pemChain);
  ZuTestCall_("rsa", testRSA, rng);
  ZuTestCall_("ec", testEC, rng);
  ZuTestCall_("ed25519", testED25519, rng);

  ZiLog::stop();
}
