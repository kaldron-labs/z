# Node.js script guidelines

The [framework guidelines](../../../docs/framework.md#non-c-scripts-and-programs)
require Node.js and ECMAScript modules for new development and maintenance of
repository-owned non-C++ scripts and programs. They specify extensionless entry
points, Linux shebangs, Windows PowerShell wrappers, standalone execution where
possible, packaging for non-code dependencies, and a preference for `pnpm`.

Programs kept in sync with third-party interoperability frameworks retain
their upstream language and are downloaded on demand. The
[migration plan](../074_node_script_migration/plan.md) applies that rule to
the current inventory.

The [Node.js guide](../../../docs/node.md) adopts the JavaScript conventions
from `kaldron-demo/cli/AGENTS.md`. The [flat ESLint configuration](../../../tools/zverify/dev/eslint-config)
adopts the recommended Node rules and overrides from
`kaldron-demo/factory_sim/eslint.config.js` and applies Z's runtime and styling
requirements to extensionless sources.
