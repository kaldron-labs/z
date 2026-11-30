if(Z_TLS_BROTLI)
  set(z_brotli_pc_requires libbrotlienc libbrotlidec)
endif()
if(WIN32)
  set(z_tls_windows_libs crypt32 advapi32)
  set(z_tls_pc_windows_libs -lcrypt32 -ladvapi32)
endif()
z_add_library(Ztls
  EXPORTS ZtlsExports=1
  PC_REQUIRES "libcrypto >= 3.5"
  PC_REQUIRES_PRIVATE ${z_brotli_pc_requires}
  PC_LIBS_PRIVATE ${z_tls_pc_windows_libs}
  SOURCES
    ZtlsLib.cc
    ZtlsError.cc
    ZtlsAlg.cc
    ZtlsMD.cc
    ZtlsHMAC.cc
    ZtlsKDF.cc
    ZtlsAEAD.cc
    ZtlsPKOps.cc
    ZtlsRandom.cc
    ZtlsCredentials.cc
    ZtlsPK.cc
    ZtlsKEM.cc
    ZtlsHPKE.cc
    ZtlsAge.cc
    ZtlsCOSE.cc
    ZtlsTOTP.cc
    ZtlsSec.cc
    ZtlsVault.cc
    engine/ZtlsTLS13.cc
    engine/ZtlsEngineOpenSSL.cc
    engine/ZtlsEngineHPKE.cc
    engine/ZtlsCertCompression.cc
    engine/ZtlsFusion.cc
  HEADERS
    ZtlsLib.hh
    ZtlsError.hh
    Ztls.hh
    ZtlsBuf.hh
    ZtlsCredentials.hh
    ZtlsCxn.hh
    ZtlsAlg.hh
    ZtlsKDF.hh
    ZtlsAEAD.hh
    ZtlsPKOps.hh
    ZtlsHMAC.hh
    ZtlsMD.hh
    ZtlsTOTP.hh
    ZtlsRandom.hh
    ZtlsPK.hh
    ZtlsPKData.hh
    ZtlsKEM.hh
    ZtlsHPKE.hh
    ZtlsAge.hh
    ZtlsCOSE.hh
    ZtlsSec.hh
    ZtlsVault.hh
    ZtlsVaultStore.hh
    ZtlsEngine.hh
    ZtlsEngineOpenSSL.hh
    ZtlsFusion.hh
  PRIVATE_HEADERS
    ZtlsVaultSS.hh
    engine/ZtlsCertCompression.hh
)
if(WIN32)
  target_sources(Ztls PRIVATE ZtlsVaultWindows.cc)
  target_link_libraries(Ztls PRIVATE ${z_tls_windows_libs})
else()
  target_sources(Ztls PRIVATE ZtlsVaultLinux.cc)
endif()
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|i.86)$")
  set_source_files_properties(engine/ZtlsFusion.cc PROPERTIES
    COMPILE_OPTIONS "-mavx2;-maes;-mpclmul;-mvaes;-mvpclmulqdq")
endif()
target_link_libraries(Ztls PUBLIC OpenSSL::Crypto)
if(Z_TLS_BROTLI)
  target_compile_definitions(Ztls PUBLIC ZtlsUseBrotli=1)
  target_link_libraries(Ztls PRIVATE PkgConfig::ZBrotli)
endif()
add_executable(ztotp ztotp.cc)
z_target_build_options(ztotp)
target_link_libraries(ztotp PRIVATE Ztls)
z_install_programs(ztotp)
install(FILES engine/LICENSE.Apache-2.0 engine/NOTICE.txt
  DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/libzframework-tls"
  COMPONENT runtime-tls)
