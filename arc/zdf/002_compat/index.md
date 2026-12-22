# Time-series server compatibility roadmap

`codex resume 01a26576-7f4d-7400-86c0-d251b8be757e`

The [roadmap and comparison table](research.md) sequence the first feed and query, storage recovery, historical migration and client cutover for six databases. Each report names the reusable Z components and the client behavior that qualifies each milestone.

The [feed input matrix](feed_inputs.md) identifies which producers can keep their connectors, which endpoints share a decoder, and where Arrow IPC and Parquet fit.

- [InfluxDB](influxdb.md)
- [TimescaleDB](timescaledb.md)
- [ClickHouse](clickhouse.md)
- [QuestDB](questdb.md)
- [VictoriaMetrics](victoriametrics.md)
- [kdb+](kdb.md)
