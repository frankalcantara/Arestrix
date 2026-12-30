# Arestrix documentation — English

[Português](../pt-BR/README.md) · [All documentation](../README.md)

> **Applies to:** Arestrix 2.7 (`2.7.0`) · Last reviewed: 2026-11-10

## Learning path

1. [Getting started](getting-started.md) — requirements, build, API keys and the first execution.
2. [Architecture](architecture.md) — Studio, engine, WebUI and the graph-to-C++ pipeline.
3. [Graph and nodes](graph-and-nodes.md) — vertex types, edges, validation and feedback loops.
4. [Agents and execution](agents-and-execution.md) — tool loop, sandboxes, telemetry and batch runs.
5. [Workspaces, memory, skills and MCP](workspaces-memory-skills-mcp.md) - persistent context and integrations.
6. [How memory works](how-memory-works.md) - full lifecycle, embeddings, continuation state, playbooks, workspace and institution.
7. [Interface](interface.md) - ribbon, backstage, canvas controls and shortcuts.
8. [Paths and junction](paths-and-junction.md) - independent paths, write conflicts and Assistant-evaluated junctions.

## Tutorials and examples

- [SVG agent tutorial](../pt-BR/tutorials/svg-agent.md) — complete walkthrough in Portuguese.
- [Examples](../../examples/README.md) - thirteen runnable projects (the web-research one uses Keenable).
- [Feature showcase](../product/showcase.md) — screenshots of the Studio, compiler, runner and governance screens.
- [Comparison](../product/comparison.md) — how Arestrix differs from other orchestration approaches.

## Reference

- [`arestrix-cli`](arestrix-cli.md) — headless execution for CI, servers and scripts.
- [Development](development.md) - repository layout, build hardening, tests and third-party policy.
- [Release gate and artifacts](release.md) - reproducible validation, SHA-256 manifest and SBOM.
- [Enterprise deployment](../../DEPLOYMENT.md) - opt-in Authenticode CMake hooks, Windows `VERSIONINFO`/`asInvoker` manifests, reproducible builds, CPack WiX MSI, ports and AppLocker/WDAC paths.
- [Brand](brand.md) — logo usage, palette and typography.
- [Portuguese documentation](../pt-BR/README.md) — the same guides in Portuguese.

## Operations

- [Roadmap and known limitations](roadmap.md) - delivered scope, gaps and next steps.
- [Release 2.8 test plan](../quality/release-test-plan.md) - current release matrix, evidence and remaining acceptance tests (in Portuguese).
- [Memory v1 test strategy](../quality/memory-v1-test-strategy.md) - layers, matrix, gates and evidence.
- [Memory v1 merge strategy](../quality/memory-v1-merge-strategy.md) - PR train and rollback.
- [Tracy profiling plan](../quality/tracy-profiling-plan.md) - optional build, instrumentation and assisted optimization (in Portuguese).
- [Memory test results](memory-test-results.md) - baseline, E20 regression, live parity/value A/B, the policy gate and advanced-switch measurements, with limitations and evidence.
- [MemoryGate A/B](../quality/memory-gate-ab.md) - memory policy gate, shadow/enforce modes and A/B results (in Portuguese).
- [Test audit log](../quality/test-audit-log.md)
- [Skill reference review](../quality/skill-reference-review.md)
- [Security and governance model](../security/governance.md)
- [Dependency advisories](../security/dependency-advisories.md)
- [Security policy](../../SECURITY.md)
- [Contributing](../../CONTRIBUTING.md)
