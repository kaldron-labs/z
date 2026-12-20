# Zdf

Native tables and typed columns share storage through reference-counted
owners. Column capacity and published span length are distinct. Arrow
and Parquet share the I/O counters in `ZdfTypes.hh`.
