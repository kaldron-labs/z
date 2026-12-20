# Round 4 · Input verification

**Preflight passed.** All 56 text inputs were readable. There are no images or additional attachments. The working tree at `38e3fd5fb` includes local edits. The digests identify the verified files.

## Target

[Detailed Implementation Plan](../plan.md#detailed-implementation-plan) spans lines 679–1460. Lines 1–678 supply design context.

Plan SHA-256 `c37f20ef8fddab310ae190713c1abad3c82d5377f6c881f338531b033a80b01b`

## Context

The list contains 54 workspace files and a [local copy](parquet_encodings.html) of the [Apache Parquet encoding specification](https://parquet.apache.org/docs/file-format/data-pages/encodings/).

| File | SHA-256 |
| --- | --- |
| [`arc/zdf_arrow/001_vector_schema/arrow_representation.md`](../../../../arc/zdf_arrow/001_vector_schema/arrow_representation.md) | `0330970f7867591a7303c5e0b7b2ee20edb4d9db9116adb0ffe3349d4e8094c3` |
| [`arc/zdf_arrow/001_vector_schema/float_capacity.md`](../../../../arc/zdf_arrow/001_vector_schema/float_capacity.md) | `a20b3d39e2393e4c4f2c7f92458d9ade0c5a221ec9362c8515efba8c16fb3784` |
| [`docs/build.md`](../../../../docs/build.md) | `f935f81afbbd24108de1fd9a61c047e337441b97896a34f903a834301ebd1384` |
| [`docs/cpp.md`](../../../../docs/cpp.md) | `ed47dd2ce858209f6f502fd27e1248e26c71afea3cc9ef951acff39e0094bbf3` |
| [`docs/framework.md`](../../../../docs/framework.md) | `a69b3807379cf43b85f5618330b707c8c18cee94f789cfa447aee8abefebe3dd` |
| [`docs/guidelines.md`](../../../../docs/guidelines.md) | `c29f9add2632dddd8a874fdd3347b6e6528708bbb12c6ecf7e07006ea5981f7e` |
| [`docs/io.md`](../../../../docs/io.md) | `922274f14ce2b1ddc6797299e6977da19ab0c09cf7f6e06d51a86a6e9beac718` |
| [`docs/style.md`](../../../../docs/style.md) | `edb4e8871441ddf97c4bdeb6cb29e2222cf67b98150638a6822ac0f6981b0538` |
| [`docs/testing.md`](../../../../docs/testing.md) | `a1307222238e8da4624585367a14c85a61413667b3e7160933b888d611cde52d` |
| [`skills/audit/SKILL.md`](../../../../skills/audit/SKILL.md) | `fa007780f5c337c409752317385b5a55a332600e4c01008c9c0b9fb5a609c599` |
| [`skills/build-and-test/SKILL.md`](../../../../skills/build-and-test/SKILL.md) | `55ae8026381ced095c2940ff4a3109bd613be7cc2fe68404a82e0ede37fe06e8` |
| [`zdb/README.md`](../../../../zdb/README.md) | `9b4bba6dd51f22052360898a997ab4c31c55c0597406de84df747ef7ea2b72bf` |
| [`zdb/src/ZdbSaga.cc`](../../../../zdb/src/ZdbSaga.cc) | `658f0e7b8bac66bcb429ab2f6675b49ab226ceb7540a3ba8b6f99e2b3c04ed2c` |
| [`zdb/src/ZdbSaga.hh`](../../../../zdb/src/ZdbSaga.hh) | `553827180cfe02044b1792733be969f53a98c77d04668534d50297a0451f1089` |
| [`zdf/README.md`](../../../../zdf/README.md) | `e79b5b15a774067e07818e8baa7bc2c4d526760670f7fb7e7c2ca63570c5251c` |
| [`zdf/src/Zdf.cc`](../../../../zdf_db/src/ZdfDBTable.cc) | `e6f4cddc361d9b4b566e83514ea1fe32379b1ac8be20cbf6117afed5a2e64aaa` |
| [`zdf/src/Zdf.hh`](../../../../zdf_db/src/ZdfDBTable.hh) | `4265af31cfb0baedbec9e15bb6346287c85b39f2f4835cd12e2a59c8aa6d6901` |
| [`zdf/src/ZdfRead.cc`](../../../../zdf_db/src/ZdfDBRead.cc) | `cd72e19bd58b6514f0edc199029bbdf302247580552b71e0e833f24b5cff4d84` |
| [`zdf/src/ZdfRead.hh`](../../../../zdf_db/src/ZdfDBRead.hh) | `40cd427e5e26110cdb316a978a6e270e5afd97c4e2ab0366f72836f8872a2afe` |
| [`zdf/src/ZdfScale.hh`](../../../../zdf_db/src/ZdfDBScale.hh) | `428a9e778a325a8f8226612adf872c1c9984cb80fbb5801102e54575c62b93e7` |
| [`zdf/src/ZdfSchema.hh`](../../../../zdf_db/src/ZdfDBSchema.hh) | `991e2139302173ae2aef30792e0e3589e1f0a4eb832618548f4d7a26e7545845` |
| [`zdf/src/ZdfSeries.hh`](../../../../zdf_db/src/ZdfDBColumn.hh) | `936af96ee9097849bd1dbe15bec353f3f2e38cafa4098ce96fa0b82464dc26c3` |
| [`zdf/src/ZdfStore.cc`](../../../../zdf_db/src/ZdfDBStore.cc) | `d46b420266a31054e47a1a49fcb48674c2db42a921c227ea53067146061874a0` |
| [`zdf/src/ZdfTypes.hh`](../../../../zdf/src/ZdfTypes.hh) | `f1dd4c63dacf3e16ccf68611790404a55663b9c5413164933b3606b7843e92b7` |
| [`zdf/test/ZdfWriteSeriesTest.cc`](../../../../zdf_db/test/ZdfWriteColumnTest.cc) | `ffa5928d739abf189d4427f948f8db8f139f7761890def7aad01051b8d86a460` |
| [`zdf_arrow/README.md`](../../../../zdf_arrow/README.md) | `5cf407431092d95632573fe10f99bb5c16a6bfbf44f50daa9f0499b7210294f2` |
| [`zdf_arrow/interop/README.md`](../../../../zdf_arrow/interop/README.md) | `4a1287452d3d86c0a0e5933a1a1905013e8cfd3af91c570cbaf2e242577dd58a` |
| [`zdf_arrow/src/ZdfArrow.cc`](../../../../zdf_arrow/src/ZdfArrow.cc) | `a03757d28371377e929dbe99d6238b1f24b8c0a4d08e1a6cbac9870d08dfed7e` |
| [`zdf_arrow/src/ZdfArrow.hh`](../../../../zdf_arrow/src/ZdfArrow.hh) | `55fb3171659a97139138c11d92e11f0fd74c2fea26b89eba326a38f79c9a10be` |
| [`zdf_arrow/src/ZdfArrowConvert.cc`](../../../../zdf_arrow/src/ZdfArrowConvert.cc) | `8f776d8f803e5bd1a62a676e2d342a9ad3138f98a639c232022fd7d74ed5c649` |
| [`zdf_arrow/src/ZdfArrowDictionary.cc`](../../../../zdf_arrow/src/ZdfArrowDictionary.cc) | `f3cf7335b7cf85394e517a2cdd8763da921694ff151d34a6931faeda66fa3ce0` |
| [`zdf_arrow/src/ZdfArrowFile.cc`](../../../../zdf_arrow/src/ZdfArrowFile.cc) | `c711559d86d0bfda1d0c2e93fa0d45bb7a72a2486cd1351ae293c9ea4b552254` |
| [`zdf_arrow/src/ZdfArrowIPC.cc`](../../../../zdf_arrow/src/ZdfArrowIPC.cc) | `a9050728a56311391fd25105e3bfa64f3f7bd8a6707f5916c768f6eb346fbf34` |
| [`zdf_arrow/src/ZdfArrowStream.cc`](../../../../zdf_arrow/src/ZdfArrowStream.cc) | `51bc524786207d78fef4b8ee01b25601aaf3cf690c5f8fe03c294342441e5256` |
| [`zdf_arrow/src/ZdfArrowWire.cc`](../../../../zdf_arrow/src/ZdfArrowWire.cc) | `7f20289fead771243244f9e0f5ccaee51846d3ed8f012b43af46b03e7d2d6f53` |
| [`zdf_arrow/src/ZdfArrowWire.hh`](../../../../zdf_arrow/src/ZdfArrowWire.hh) | `190aa3728456050db48d036943e230f17c35ea8865247d09c06a4794850e44bb` |
| [`zdf_pq/interop/README.md`](../../../../zdf_pq/interop/README.md) | `651d5474ec249353e6a53d55a0fec37dce4dba37e7eab079c8e16ca28707ca6f` |
| [`zdf_pq/itest/zdfpqpersistencetest.cc`](../../../../zdf_pq/itest/zdfpqpersistencetest.cc) | `b199a77bd84631a22853c59e9a91e7c35592ad45343a3e454cc0bc8ca5c4ea77` |
| [`zdf_pq/src/ZdfPq.cc`](../../../../zdf_pq/src/ZdfPq.cc) | `2ed4682d990fb1667bddf6466ae027df8bebfbe72c46e06feeb70eb79cedfe63` |
| [`zdf_pq/src/ZdfPq.hh`](../../../../zdf_pq/src/ZdfPq.hh) | `8a67341f7028109004f030b5ca9c48858c0fadcd256fb87f6c3baf537ae5065c` |
| [`zdf_pq/src/ZdfPqRead.cc`](../../../../zdf_pq/src/ZdfPqRead.cc) | `ad6ee1ea857e151e3607bcdb615d574af91200dbbee47f4fc4fd95e5257f4a74` |
| [`zdf_pq/src/ZdfPqWrite.cc`](../../../../zdf_pq/src/ZdfPqWrite.cc) | `af1746e4d21d056e71fa5a15cc84a97035c4f3fd9bba6b5793ba98115a11a8ef` |
| [`zdf_pq/test/ZdfPqTestData.hh`](../../../../zdf_pq/test/ZdfPqTestData.hh) | `9cb831e2b8dd6fbb1419295f641f631b30f00e46353435e39e0799284f1747fc` |
| [`zf/README.md`](../../../../zf/README.md) | `41c9f62d0f0eabaa25dde764a5e121c6b5edc558ccf6f46cc046a4bf704ec0cd` |
| [`zf/src/ZfArray.hh`](../../../../zdf/src/ZdfTable.hh) | `61dc4f481d9b3e158cc7d9979a11aac93563a6f9091defff57db44e7f8792cec` |
| [`zf/src/ZfSchemaData.cc`](../../../../zf/src/ZfSchemaData.cc) | `2fd0b6c7d6a529f624bdc073e12ff76959b6e9346afdef6499c7a3d929b42905` |
| [`zf/src/ZfStruct.hh`](../../../../zf/src/ZfStruct.hh) | `d8710c0dd4e72c4c9f6230349afbc65ab58cab3384672c81aeae4b688717161b` |
| [`zf/src/ZfTuple.cc`](../../../../zf/src/ZfTuple.cc) | `b47fcef80cda8fdd409caa3910891b9fa1cf5e1b5a2a967b3cdf7f661a97dd19` |
| [`zf/src/ZfTuple.hh`](../../../../zf/src/ZfTuple.hh) | `d5abf9f566e086cc196aa0ec754168e971defcd4aa707d40c3cbc055fc36e0fb` |
| [`zf/test/ZfArrayTest.cc`](../../../../zdf/test/ZdfTableTest.cc) | `857e2538b2238194f849cbad1b56bfae742901efbf8d00bdadc55b2f4abd5a8d` |
| [`zf/test/ZfTupleTest.cc`](../../../../zf/test/ZfTupleTest.cc) | `9fea03289a28b8bcd69b32958de726599438c09277ecd4ed2157690aec04d567` |
| [`zt/src/ZtArray.hh`](../../../../zt/src/ZtArray.hh) | `5e4f7f5be10a2c58122481b7eacb80baedf82674dc5bcc751da073cb43d2052f` |
| [`zu/src/ZuDateTime.hh`](../../../../zu/src/ZuDateTime.hh) | `9958d829f2262da571d9866904db9b25da78e3ff603104ecc60b3a5bf61ecf17` |
| [`zu/src/ZuSpan.hh`](../../../../zu/src/ZuSpan.hh) | `182bdbb8b62d1db3404bdcabd3fc0888f8fcedc1e3404c70b6a1462a235b8a53` |
| [`arc/zdf_arrow/001_vector_schema/round_4/parquet_encodings.html`](parquet_encodings.html) | `6a97c7a89bfc7a8264fb079d20c797519f07a0cc222fa349030099d5bf6f3599` |
