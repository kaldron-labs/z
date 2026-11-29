# Zum JWT interoperability

The Linux fixture uses OpenSSL and Python to sign an ES256 access token, then
checks that Zum accepts the signature and decodes the expected claims.

```sh
cmake -S . -B ../z-zum-interop -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DZ_COMPONENTS=um -DZ_INTEROP_MODULES=zum
cmake --build ../z-zum-interop --target zum-interop-tests --parallel 1
ctest --test-dir ../z-zum-interop -L '^zum-interop$' --output-on-failure
```
