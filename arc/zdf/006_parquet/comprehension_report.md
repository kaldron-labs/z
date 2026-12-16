## What this proposes

The new `zdf_pq` module would import Parquet rows into Zdf and export each resulting frame after reopening it. In the AAPL example, the symbol selects the frame and the other seven columns supply successive observations. Saving the source field declarations alongside the frame would let an exporter recover distinctions such as a decimal price and an integer trade count, even when both use a Decimal slot internally. A canonical Parquet reader would check the exported schema and values.

## How the existing system works, per this document

Zdf identifies a frame by namespace and ID, stores its version and tuple schema in the catalog, and uses fields marked as series when binding a writer. On reopen, Zdf rebuilds the tuple layout from the catalog schema. This tells the reader how a value is stored in Zdf, but a Decimal slot alone cannot tell an exporter which Parquet declaration produced it.

**C1 · Major · Goal, “Dataframe identity and non-series values” and mapping, “Export after reopening a frame.”** The goal allows several typed primary-key fields to form one frame ID. The worked example retrieves one string directly from the catalog name. For a pair such as an integer account number and a symbol, the documents never say how the pair becomes a unique ID or where the exporter recovers its component values. State the supported key shape for the first implementation or explain the reversible mapping.

**C2 · Major · Mapping, “Binding and persistence” and “Export after reopening a frame.”** One passage says to reopen with the frame key and version. The acceptance check requires export using only the frame key. Explain who retrieves the catalog version on this path and whether the caller must supply an expected version. A reader should be able to describe the inputs to the reopen test from these sections.

**C3 · Major · Mapping, “Frame identity and append checks.”** The text explains that a row with a null symbol cannot reach a writer and that a conflicting currency must be reported before the row is appended. It leaves open whether the importer stops at that row or continues with later rows. In a mixed-key file, that decision determines whether a later valid row for another frame is stored. State the outcome of one such example.

**C4 · Major · Goal, “Schema mapping” and mapping, “First interoperable reader and writer.”** The goal calls for mapping nesting, and the first reader explicitly rejects repeated fields. An optional group containing a scalar is nested without being repeated. The two documents leave the expected outcome of that case unclear. Identify the nested shapes supported in the first reader or explicitly defer them.

**C5 · Major · Goal, “Interoperability testing.”** A separate fixture is required for the Parquet logical timestamp type. Only the raw INT64 nanosecond case has an expected destination role and export declaration. Give the separate fixture's timestamp declaration, expected reopened value and export declaration so a reader can tell what this test demonstrates beyond the integer case.

**C6 · Nit · Goal, “Key Z framework facilities.”** The list names `ZfLocal`, `ZfLocalTupleCp` and `ZfLocalTupleMv` without explaining their part in the import path. The tuple-factory link in the mapping gives a place to look, but the goal does not tell a reader which operation needs a copy or move. One sentence connecting these helpers to tuple lifetime would make the list actionable.
