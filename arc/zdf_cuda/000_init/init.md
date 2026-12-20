1. create an empty skeleton module `zdf_cuda` / `ZdfCUDA` that depends on `zdf`
2. using `../cudf` as a reference and mapping `table` to `ZdfCUDA::DataFrame`, `column` to `ZdfCUDA::Series`, populate `zdf_cuda/src` with a Z framework implementation of equivalent functionality:
  - cuDF format in-memory
