# Arestrix documentation

**English** · [Português](pt-BR/README.md)

> **Applies to:** Arestrix 2.5 (`2.5.0`) · Last reviewed: 2026-10-31
>
> Beta APIs, file formats and command-line flags may change before general availability.
> See the [changelog](../CHANGELOG.md) for user-visible changes.

## Start here

| Guide | English | Português |
| :--- | :--- | :--- |
| Install, build and run your first pipeline | [Getting started](en/getting-started.md) | [Primeiros passos](pt-BR/primeiros-passos.md) |
| Understand the architecture | [Architecture](en/architecture.md) | [Arquitetura](pt-BR/arquitetura.md) |
| Learn the graph model | [Graph and nodes](en/graph-and-nodes.md) | [Grafo e vértices](pt-BR/grafo-e-vertices.md) |
| Independent paths, write conflicts and junctions | [Paths and junction](en/paths-and-junction.md) | [Trilhas e junção](pt-BR/trilhas-e-juncao.md) |
| Run agents, sandboxes and telemetry | [Agents and execution](en/agents-and-execution.md) | [Agentes e execução](pt-BR/agentes-e-execucao.md) |
| Run without the UI (CI, servers) | [`arestrix-cli`](en/arestrix-cli.md) | [`arestrix-cli`](pt-BR/arestrix-cli.md) |
| Workspaces, memory, skills and MCP | [Workspaces, memory and MCP](en/workspaces-memory-skills-mcp.md) | [Workspaces, memória e MCP](pt-BR/workspaces-memoria-skills-mcp.md) |
| How memory works in detail | [How memory works](en/how-memory-works.md) | [Como funciona a memória](pt-BR/como-funciona-a-memoria.md) |
| Tour the interface | [Interface](en/interface.md) | [Interface](pt-BR/interface.md) |
| Build, test and contribute | [Development](en/development.md) | [Desenvolvimento](pt-BR/desenvolvimento.md) |
| Visual identity | [Brand](en/brand.md) | [Marca](pt-BR/marca.md) |

## Tutorials and examples

| Resource | Language | Description |
| :--- | :--- | :--- |
| [SVG agent tutorial](pt-BR/tutorials/svg-agent.md) | Português | End-to-end walkthrough: graph, skills, self-correction loop and delivery vertex. |
| [Examples](../examples/README.md) | English | Thirteen runnable projects, from a two-agent pipeline to callable subflows, flow Call vertices, asynchronous calls, parallel calls, independent paths, generated forms, memory and web-research workflows. |
| [Exemplos](../examples/README.pt-BR.md) | Português | Os mesmos projetos, com instruções em português. |

## Operations and quality

| Document | Description |
| :--- | :--- |
| [Test audit log](quality/test-audit-log.md) | Chronological test rounds, category breakdown and integrity audits (in Portuguese). |
| [Release 2.8 test plan](quality/release-test-plan.md) | Current release matrix, automated evidence and remaining acceptance tests (in Portuguese). |
| [Tracy profiling plan](quality/tracy-profiling-plan.md) | Optional Tracy build, generated-code/core instrumentation and the assisted optimization loop (in Portuguese). |
| [Memory test results](en/memory-test-results.md) · [Resultados dos testes de memória](pt-BR/resultados-testes-memoria.md) | Baseline, E20 regression, live parity/value A/B, `memory.gate` and advanced-switch measurements, with limitations and evidence. |
| [MemoryGate A/B](quality/memory-gate-ab.md) | Memory policy gate (`off`/`shadow`/`enforce`), provider-agnostic decision and A/B results (in Portuguese). |
| [Security and governance model](security/governance.md) | Credential handling, integrity verification, sandboxing and deployment boundaries. |
| [Privacy policy](../PRIVACY.md) | Local data, network access and third-party services. |
| [Dependency advisories](security/dependency-advisories.md) | Known npm advisories, exposure analysis and mitigation status. |
| [Release gate and artifacts](en/release.md) · [Gate de release](pt-BR/release.md) | Reproducible validation, SHA-256 manifest and SBOM before distribution. |
| [Enterprise deployment](../DEPLOYMENT.md) · [Implantação corporativa](../DEPLOYMENT.pt-BR.md) | Opt-in Authenticode CMake signing hooks, Windows `VERSIONINFO`/`asInvoker` manifests, reproducible builds, CPack WiX MSI, network ports and AppLocker/WDAC disk paths. |
| [Roadmap and known limitations](en/roadmap.md) · [Roadmap e limitações](pt-BR/roadmap.md) | Delivered scope, known gaps and the next planned steps. |
| [Security policy](../SECURITY.md) | Supported versions and private vulnerability reporting. |
| [Contributing](../CONTRIBUTING.md) | Development setup, tests, commit conventions and pull request checklist. |

## Product and positioning

| Document | Description |
| :--- | :--- |
| [Positioning](product/positioning.md) | The problem Arestrix solves and the design principles behind it. |
| [Feature showcase](product/showcase.md) | Screenshots and descriptions of the Studio, compiler, runner and governance screens. |
| [Comparison](product/comparison.md) | How Arestrix differs from other orchestration approaches, with scope and date. |
| [Engineering with AI agents](product/engineering-with-ai.md) | How AI-assisted engineering was used in the project. |

## Repository

- [README](../README.md) — project overview and quick start.
- [Changelog](../CHANGELOG.md) — release history and known limitations.
- [Support](../SUPPORT.md) — where to ask questions and report bugs.
- [Third-party notices](../THIRD_PARTY_NOTICES.md) — dependencies and licenses.

## Internal

| Document | Description |
| :--- | :--- |
| [Project history](internal/history/project-history.md) | Chronological project history (in Portuguese). |
