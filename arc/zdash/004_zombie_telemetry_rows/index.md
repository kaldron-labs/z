# Zombie telemetry rows

The [dashboard](../../../zdash/src/zdash.cc) uses each publisher's completed
Hub or Queue snapshot to label missing engines, links, pools, and queues as
zombies. Their last values remain available until the user sweeps the rows.
A fresh record restores the row. Sweep removes link rows before engines so
an engine still needed to display a live child remains in the tree.

The [GTK fixture](../../../zdash/test/ZdashTest.cc) exercises Hub and Queue
snapshot completion and the sweep button while preserving a live engine.
