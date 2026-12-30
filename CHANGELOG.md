# Changelog

All notable changes to Arestrix are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
Pre-release identifiers follow SemVer (`2.3.0-beta.2`); the marketing name is **Beta 2.3**.

## [Unreleased]

### Changed

- **Submodules:** i18next `v27.2.17` (`979d0bd`; major release with `fallbackLng`/`returnEmptyString`
  defaults validated and `src/i18n/index.ts` adapted to the stricter `t()` overloads), simdjson
  `v5.6.0-6-g347314131` (`347314131`), Taskflow `v4.1.0-51-g2c1e1325` (`2c1e1325`), Tracy
  `v0.15.1-7-gde70b370` (`de70b370`) and Monaco Editor submodule `0418f243` (npm package remains
  `0.57.0`). FastWebUI remains at `2.5.0-beta.4` (`a8e95c1`).
- **Skill references:** NVIDIA SkillSpector updated to `v2.14.0-286-gce871164` (`ce871164`) and
  Cloudflare security-audit-skill to `ff8913c` after the reference review. `arestrix-skill-guard`
  now requires exact install-artefact provenance, runtime-generated text coverage, complete scanner
  coverage and explicit threat-model/untrusted-data handling; the policy lock advances
  `ruleSetVersion` 3 → 4 and recalculates `policyVersion`, so approved skills are re-audited
  automatically. Review log, notices and lock updated.

### Security

- Updated the i18next runtime to `v27.2.17`, including the language-code/namespace validation and
  placeholder security fixes from the 27.x line, and refreshed the SkillSpector reference with the
  new supply-chain, taint-scope and report-handling rules.

## [2.10.0] - 2026-11-13

### Added

- Debian package (`arestrix_<version>_amd64.deb`) built from the same validated
  staging tree as the portable package. It installs the portable layout in
  `/usr/lib/arestrix`, exposes `arestrix`, `arestrix-cli`, `arestrix-gateway`
  and `arestrix-memory` in `/usr/bin`, adds a desktop entry and hicolor icons,
  and ships Debian documentation (`copyright`, `changelog.Debian.gz` and links
  to the README, CHANGELOG and SBOM). `package_release.py --format deb` builds
  it; `--format both` produces the Linux tarball and the `.deb`. The builder
  validates the package with `dpkg-deb --info`, `dpkg-deb -x`, CLI/memory smoke
  tests on the extracted tree and `desktop-file-validate`. The `native-linux`
  CI job now builds and validates the `.deb` on every pull request.
- Linux install instructions for Debian/Ubuntu in both READMEs and the release
  guide.
- **Export project** in the Backstage Export screen creates an
  `<project>.arestrix.zip` archive for backup, transport or sharing. The archive
  contains the project folder with a top-level folder name, skips runtime
  (`.arestrix`), Git, builds, dependency caches, databases, model weights,
  environment files and keys.

### Changed

- Project folders are now the only save format. The legacy compressed
  `.arestrix` package was removed from Save As, the Open screen, the file
  picker and the WebUI file bridge; an old `.arestrix` package can no longer be
  opened by the Studio.
- Debian metadata declares `libc6 (>= 2.38)`, `libstdc++6 (>= 13)` and
  `libgcc-s1`, with GTK 3/WebKitGTK 4.1 and a C++ compiler as recommends. The
  builder reads the GLIBC/GLIBCXX symbols referenced by the binaries and
  refuses to package when `control` understates them.

## [2.9.0] - 2026-11-13

### Added

- `arestrix-cli memory brief`: prints the exact runtime brief for a task type,
  intent, theme and budget, with delivered path/traversal ids, without calling a
  model. `arestrix-cli memory route`: applies the runtime `ModelRouter` decision
  from a pipeline's `globalDefaults.routing` and the project validation stats.
- Curated advanced-switch corpus (`tests/fixtures/memory-advanced-v1.json`) and
  deterministic harness (`scripts/memory_advanced_eval.py`) covering path
  serving, beam traversal, interdomain bridge hypotheses and local/frontier
  routing. Report: `docs/quality/memory-advanced-ab.md`.
- Corpus derived from the 14 projects under `examples/` and deterministic
  harness (`scripts/memory_examples_eval.py`), with 3 repetitions per project.
  It measures path serving, traversal, bridges and routing without changing the
  original projects. Report: `docs/quality/memory-examples-advanced-ab.md`.
- Real binary-routing A/B (`scripts/routing_binary_eval.py`) with
  `deepseek-flash` as the local tier and `deepseek-v4-pro` as the frontier:
  7 tasks, 2 repetitions, approval 1.000 on all arms, weighted cost 20,444.40
  for binary vs 27,805.00 for frontier (26.5% lower) and 5.43x the local arm.
  Quality was tied with the local model. Report:
  `docs/quality/routing-binary-ab.md`.
- Real embedding validation with EmbeddingGemma 2 and Qwen3-Embedding-4B on a
  local OpenAI-compatible endpoint, plus a reproducible quality/latency harness
  (`scripts/memory_embeddings_eval.py`). On a 16-document corpus,
  EmbeddingGemma 2 reached recall@1 0.875 and 134 ms p50; Qwen3 at 768 reached
  0.813 and 8.5 s on CPU. Both passed `embeddings test` and 4/4 reindexing.
  Report: `docs/quality/memory-embeddings-live.md`.
- Ready-made agent templates in the Node Library with a dedicated **Agents**
  category. Agent templates preserve the full `agentSettings` round-trip
  (prompt, preferred model, memory, skills, tools and validation rules), can be
  saved to the asset library, and are audited with the agent configuration in
  the hash. Library agents are inserted as **pre-configured** vertices: they use
  the normal `agent` runtime but their configuration is read-only in the
  Inspector, keeping them distinct from the editable agent vertices. A
  pre-configured agent can be duplicated into an editable derived vertex without
  changing the library preset. The first built-ins are the Document Analyst,
  Content Reviewer and Research Synthesizer. Custom templates can be deleted
  from the library and the full-agent preset now asks for confirmation before
  replacing the graph.
- Pipeline/project composition as a library asset. From the **Agents** section,
  the current pipeline can be saved to the library, another project's
  `pipelines/*.json` can be imported, or a project folder can be selected and
  its `pipelines/main.json` is used; importing it creates one visible vertex
  with the `agent` presentation backed by a hidden internal subflow. The runtime
  keeps using the existing call/subflow mechanism, so the canvas shows an agent
  while the graph remains a pipeline internally. Pipeline assets now have their
  own library kind (`pipeline`) instead of overloading `agent-template`; the
  visible agent exposes a named pipeline input and the output names extracted
  from the packaged pipeline's output vertices, without revealing the internal
  call/subflow. The pipeline subflow now returns a structured JSON result and
  `runFlowCall` writes one file per named output (`.arestrix/out/<node>.<output>.txt`)
  in addition to the combined result. The visible agent also supports named,
  typed pipeline parameters (text, number, boolean and list); they are sent as a
  JSON object alongside the primary input. Packaged pipelines may now contain
  nested subflows and internal call edges: the generator emits prefixed native
  functions and namespaces recursively, with a maximum nesting depth.
- Library asset versioning and updates. Saving changed content under the same
  asset keeps its identity and bumps the patch version, recording the previous
  release in `history` and a `changelog` note. Vertices inserted from a library
  keep `librarySource` (`libraryId`, `assetId`, `hash`, `version`); when the asset
  hash changes, the Inspector shows the old and new versions and an **Update from
  library** action. Updating a composed pipeline replaces the visible interface,
  reconciles typed parameters, rebuilds output ports and updates the hidden
  internal subflow in one undoable command, without touching the library asset.
  The library picker lists the release history, and **Publish version** saves the
  current pipeline as a new version of an existing editable pipeline asset.
- Library license and commercial-entitlement foundation. GitHub sources now
  normalize SPDX aliases and validate the manifest license against a normalized
  allowlist (including expressions such as `MIT OR Apache-2.0`). Assets created
  by the user normalize their declared license. Assets can declare an optional
  `access.requiresEntitlement` policy; offline entitlements are Ed25519-signed
  claims verified with WebCrypto, and `LibraryService.checkAssetEntitlement`
  evaluates product, tier, asset scope and expiry. Assets without the policy
  remain fully usable, so existing libraries are unaffected.
- Claim-extraction agent selector in File → Properties → Project → Memory. The
  active pipeline's agent nodes are registered in `AssistantSession` and listed
  through `memory_claim_agents`; the target is stored as `{ id, graph, node }`,
  with an explicit default-model fallback. `memory claims extract` registers the
  project pipeline before running, and the extraction uses one model call
  without tools so `--json` output stays clean.
- Assistant `memory_inspect` now exposes the `institution` level. It reads the
  local `institution:<id>` scope from the workspace database when the workspace
  has an institutional parent, and returns `configured=false` with a reason
  otherwise; the remote `arestrix-memory` service remains token-authenticated.
- MemoryGate 3-repetition A/B confirmation with Jev: 120 executions per suite;
  parity approval 1.000 with 1.48x tokens and 1.08x latency, value approval
  1.000 vs 0.000 with 1.58x tokens and 1.09x latency. Reports:
  `tests/fixtures/memory-ab-live-gate-enforce-jev-report.json` and
  `tests/fixtures/memory-ab-live-value-gate-enforce-jev-report.json`.
- Linux release validation on Ubuntu 24.04/WSL2: native C++20 build and CTest,
  Vitest/TypeScript, gateway smoke, tutorial and 14 examples, CPU llama.cpp
  runtime (download, SHA-256, extraction, loopback router and chat completion),
  Studio GUI under WSLg and the `linux-x64` portable tarball. The `native-linux`
  CI job now runs gateway smoke and the tutorial/examples E2E. Report:
  Rodada #008 in `docs/quality/test-audit-log.md`.

### Fixed

- The Studio now opens the GTK/WebKit WebView before the browser fallback on
  Linux, so it works where `xdg-open` exits with 0 without opening anything
  (WSL without interoperability). Machines without GTK 3/WebKitGTK 4.1 still fall
  back to the default browser; the Windows path is unchanged.
- Native Linux/macOS build outputs in the repository root (`arestrix`,
  `arestrix-cli`, `arestrix-gateway`, `arestrix-memory`) are ignored by Git so the
  release gate sees a clean tree.

- Beam traversal now resolves anchors from natural-language queries by
  tokenizing the prompt when the whole phrase is not a canonical alias. Before
  this, a normal `taskType + prompt` query usually abstained.
- `routing.mode=shadow` with no validation history now records the frontier
  suggestion but keeps executing the current tier; it no longer switches to the
  frontier while in shadow.
- The claim-extraction target selector now compares saved targets semantically,
  so a valid `{ id, graph, node }` is not reported as missing when the JSON keys
  are serialized in another order.

### Security

- GitHub Actions dependencies are pinned through
  `.github/workflows/actions.lock` (`gh actions-lock`). Workflows keep readable
  tags while CI and the release pipeline run the exact locked commit, including
  transitive dependencies. `ci.yml` gains a `lockfile` job that fails when the
  lockfile drifts from the workflows, now required for merges into `main`, and
  the `github-actions` Dependabot ecosystem now waits 7 days before proposing a
  fresh action release.
- Workflows are audited by `zizmor` (pinned `1.32.0`, `npm run check:workflows`)
  in a new CI job, also required for merges into `main`. It covers what the
  lockfile does not: excessive permissions, credential persistence, template
  injection and cache poisoning. Two `cache-poisoning` findings in `deploy.yml`
  are suppressed with a written justification; the residual risk is documented in
  `.github/AUTOMATION.md`.

## [2.8.0] - 2026-11-11

### Added

- Project memory scenarios (**Consult**, **Consult and Decide**, **Learn with
  approval**) in File → Properties → Project → Memory. Memory is on by default,
  advanced fields live in the same Properties screen (no separate button), and
  editing any advanced field derives the internal **Custom** state. Added
  `memory.gate.mode=brief` for the Consult scenario.
- `memory.gate` policy gate with `off`, `shadow` and `enforce` modes: a typed
  `none`/`brief`/`search`/`learn` decision, deterministic relevance plus an
  optional provider/model (Jev, local or hosted), `memory_gate` trace steps, a
  search cap and a validator safety floor that never discards a brief containing
  a required value.
- Native Jev System One adapter for the gate (`POST /v1/systemone`, one Choice
  question, `jev-latest` default, `JEV_API_KEY`); the real Jev API is typed and
  not `/chat/completions`-compatible.
- Optional Tracy build (`ARESTRIX_ENABLE_TRACY`, `CppCore/dev.py --tracy`) with
  a first `agent.run` zone and no-op macros when disabled. The full C++ suite
  passes in both modes and the release configuration stays `OFF`.
- Live A/B v2 executor (`scripts/e2e_memory_ab_live.py`) and the 2026-11-11
  DeepSeek run: 120 executions over frozen knowledge, approval 60/60 in both
  arms. The ON arm cost 2.58x tokens and 1.69x latency because the agent issues
  its own memory searches; the report is
  `tests/fixtures/memory-ab-live-report.json`. A memory-dependent variant
  (token `AB-7731`, only in curated knowledge) scored 60/60 in ON versus 0/60 in
  OFF (delta 1.000; `tests/fixtures/memory-ab-live-value-report.json`).
- Automated LIB-M-01 evidence capture
  (`scripts/capture-libraries-homologation.mjs`): seeded PENDING/APPROVE/REJECT
  assets, light/dark themes and 1024/1800 px widths.
- Skill policy upgrades now trigger a Studio modal that lists imported skills
  approved under an older `policyVersion` and re-audits all of them with the
  current Skill Guard. The Windows installer warns when the installed policy
  differs and records `skill-policy-version.txt` for the next upgrade.

### Removed

- The external code-signing integration, its artifact configurations and policy
  document were removed. Releases are published unsigned and signing is no
  longer a release blocker.

### Changed

- `scripts/build_examples.py` now regenerates only examples 01–05 and preserves
  06–14; previously it deleted every numbered example before rebuilding.
- All example projects now inherit the **Consult and Decide** default (memory on,
  gate in `enforce`). Examples 04 and 05 keep their explicit `learn` override,
  with the gate in `shadow` so their memory-search/playbook demonstration still
  behaves as before.
- Documented that the Studio claim-extraction agent screen is blocked until
  `registerStudioClaimAgent` is wired for Studio agents/graphs; a configured
  target currently fails closed with "agente de memoria ... nao registrado no
  Studio".
- Tagged `v*` releases are now published as stable GitHub releases; pushes to
  `main` continue to update the rolling `latest` pre-release.
- SkillSpector reference updated to `e48d771` (v2.12.0-1542) after review;
  `policyVersion` was recomputed and no local rule changes were required.

## [2.7.0] - 2026-11-10

### Added

- **Memory fix5 phase 0:** read-only `arestrix-cli memory doctor` with six
  diagnostics, SQL fixture `tests/fixtures/memory-v4` checked by canonical dump,
  `prefix_hash` in the trace/episode metadata, two-connection test hook,
  concurrency stress baseline and `memory-fix5-baseline.json`.
- **Memory fix5 phase 1:** `MemoryStore::WriteTxn` (`BEGIN IMMEDIATE` with
  savepoints and busy retry), schema v5 with unique active `edge_hash`, atomic
  `promoteProposal`, `ingestSource`, `importCognitiveJson` and `purge`, operation
  keys with `memory_operation`, `doctor --repair-overlaps`, and the
  `memory-fix5-concurrency-phase1.json` result (8×500 promotions, zero
  overlaps/duplicates).

### Changed

- Claim extraction no longer contains provider/protocol configuration or HTTP
  calls. `MemoryClaimExtractor` delegates to the Studio local agent through
  `ClaimIntelligenceFn`; the local agent owns prompt, provider and model choice.
  Projects can select an agent or graph with `memory.claimExtraction.agent`;
  without it, extraction uses the Studio default model (today, DeepSeek Flash
  4.1 1017 in this installation). A configured but unregistered agent fails
  explicitly instead of silently switching models.
- **Memory fix5 phase 5 (start):** schema v9 adds the telemetry credit tables
  (`memory_credit_event`, `memory_item_utility`, `memory_credit_audit`,
  `memory_validator_audit`). `knowledge_version` no longer changes when only
  usage columns change in `memory_edge` (`utility`, `success_count`,
  `failure_count`, `last_used`) or `memory_playbook`
  (`success_count`, `failure_count`, `confidence`); `memory_path_stats` and
  `memory_path_event` no longer participate in the version trigger. Knowledge
  columns, `status` and `dormant_at` still invalidate the version. Validator
  verdicts now write idempotent `citation` or `presence_low_res` events and
  update `memory_item_utility` in one telemetry transaction; `item_key` resolves
  edges through `claim_key` and prefixes lessons, playbooks, passages, paths and
  facets. With `memory.utility.source='ledger'`, hybrid and lexical-only recall
  multiply each candidate score by its ledger utility; the default `edge` source
  preserves the previous ranking. `seedLegacyCredit` imports legacy edge/playbook counters once
  as `legacy_seed`, and `rebuildUtility` rebuilds the aggregate from events.
  `memory utility status|seed|rebuild|rekey` exposes the ledger in the CLI.
  `rekey` moves events recorded as `edge:<id>` to the edge `claim_key` after a
  later backfill computes it, merging duplicates and rebuilding the aggregate.
  Failure events now store the positive failure magnitude; the previous
  negative delta made a single rejection raise the item utility.
  Credit is capped per origin and item/class inside `originWindowDays`; excess
  credit is recorded with zero delta and `capped=1`. If a telemetry write fails, events
  go to `credit-outbox.jsonl` and the next validation drains them once.
  Ablation audits can now be evaluated from observed baseline/no-memory/ablate
  arms: decisive items receive the reassigned failure, infrastructure failures
  and unstable repetitions stay inconclusive, and repeated audits are
  idempotent. Validator reviews compute the Wilson interval and weight, and
  telemetry stores task snapshots with size and expiry checks. The CLI exposes
  `memory audit-credit` and `memory validator-audit` for listing audits,
  reporting status counts and recording independent review verdicts. The audit
  sampler now selects rejected tasks by suspect items or `sampleRate`, records
  non-auditable reasons (`no_snapshot`, `snapshot_expired`, `package_in_input`,
  `external_effects`, `validator_suspended`), enforces the daily audit/token
  caps, and delegates arm execution through `CreditAuditExecutorFn`. With
  `memory.creditAudit.enabled`, each agent node stores its pre-brief input as a
  telemetry snapshot, and tasks whose episodes used MCP or `call_agent` are
  marked `external_effects`. `creditAuditContainerPlan()` defines the
  per-arm container contract: configurable image, read-only root, `tmpfs` for
  `/tmp`, an isolated `/workspace`, no network, dropped capabilities, no host
  fallback, only the six local tools and no secrets or memory databases.
  `rt::runCreditAuditInContainers` executes baseline, no-memory and one
  ablation arm per delivered item in those containers. When no single ablation
  flips the verdict and the no-memory arm approves, it also runs pairwise
  ablations of the top `pairwiseTopM` suspects. The arm command comes
  from `creditAudit.containerCommand` or `ARESTRIX_AUDIT_ARM_COMMAND`, receives
  the arm description in `ARESTRIX_AUDIT_ARM_JSON`, and returns
  `ok`/`infra`/`tokens` as JSON. With `ARESTRIX_GATEWAY_DB` set, the sampler
  checks and reconciles a daily `memory-audit:<project>` token budget with
  `hard_stop`; without a gateway it keeps using the local daily cap. Tests now
  cover arm-workspace isolation, budget denial, MCP/`call_agent` tasks marked
  `external_effects`, expired snapshots, the snapshot size ceiling and the
  validator weight applied to credit events. A full MG15 T4b scenario now
  checks the 0.500/0.600 before state, the 0.667/0.333 reassignment, idempotent
  replay, no-memory failure, unstable repetitions and infrastructure failure.
  Additional coverage keeps utility independent per task class, proves the
  legacy seed is idempotent, and verifies that ten approvals from one origin
  cap at `maxCreditPerOrigin` with nine `capped=1` events while another origin
  still contributes normally. A later backfill now updates the existing edge's
  `claim_key`; `rekey` then merges old `edge:<id>` events into that key,
  including duplicates from the same trace. `purge_telemetry` now receives the
  credit keys of forgotten items and removes their credit events and utility
  rows in the same telemetry transaction. The validator gate now has test
  coverage for the bootstrap window, divergence suspension and promotion with
  weight 0.95. With audit enabled, playbook demotion ignores rejections whose
  trace already received an applied credit audit, so an exonerated lesson is
  not counted again. A suspect item that is sampled out keeps its utility
  unchanged and produces no audit row.
  `prepareCreditAuditWorkspaces()` materializes one copied workspace per arm
  under the telemetry directory, skips `.arestrix`, `.git`, build output and
  dependency caches, and `cleanupCreditAuditWorkspaces()` removes it after the
  audit. The sampler now checks the registered container probe and records
  `no_container` instead of auditing when Docker is unavailable.
- **Memory fix5 phase 4:** schema v8 adds `memory_prefix_epoch`; `buildBrief`
  now exposes a deterministic `stableBlock`, prefix key/identity, epoch and
  `removalSeqStart`; `briefInfoToJson` carries the delivered id sets to
  `runAgent`; and the agent checks `memory_removal_log` before every turn,
  redacting removed items from the system prompt and tool history. The stable
  block is ordered by `(kind, id)` and independent of utility/volatile context.
  Source forget, proposal promotion and edge invalidation publish a new prefix
  epoch immediately. `memory.prefixEpochs` accepts `enabled`,
  `cacheTtlSeconds`, `maxPending` and `minIntervalSeconds`; generated agents
  configure the policy and publish when the idle TTL or pending threshold is
  reached. A skill/template change yields a new `prefix_identity` without
  advancing the epoch when the published content hash is unchanged, and the
  prefix trace step records identity, epoch and `delivered_ids_source`.
  With `memory.prefixEpochs` enabled, only the latest published epoch enters
  the cacheable block; additions after it stay in the dynamic block until the
  next epoch. A confirmed removal publishes a new epoch from the runtime and
  redaction removes the whole memory line from the system prompt/tool history,
  not only its marker. `scripts/e2e_memory_removal.py` covers a lesson, an
  active facet and a served path removed mid-run, with the following request
  free of all three. `e2e_memory_deepseek_long.py --with-epochs` adds the epoch
  arm and records cached-token ratio and distinct `prefix_hash`/`prefix_identity`
  per node.
- **Memory fix5 phase 3:** schema v7 adds `memory_lineage`,
  `memory_tombstone`, `memory_job`, `memory_removal_log` and
  `memory_edge.retracted_at`; `memory forget` erases one source version or all
  versions of a URI inside one `WriteTxn`, retracts unsupported claims,
  tombstones derivations, deletes passages/evidence and queues idempotent
  `purge_telemetry`, which redacts literal copies of 96+ bytes from episodes.
  `purge --drop-tombstones` removes tombstones explicitly, `memory sources
  ingest --allow-forgotten` is the audited manual re-ingestion path, and
  `doctor` reports tombstones, jobs and a critical lineage/orphan check.
  Playbook and consolidated-lesson jobs now have executors.
- Knowledge databases open with `PRAGMA synchronous=FULL`; telemetry keeps
  `NORMAL`. The concurrency stress p95 moved from 0.188 s to 0.203 s against the
  Phase 0 baseline.
- **Memory fix5 phase 2:** versioned predicate catalog (`predicates.v1.json`)
  embedded in the binary, D11 cardinality (21 multi, 4 functional, 4 structural),
  project catalog merge with audited overrides, `context_key` and `claim_key`
  migration v6, canonical context/claim keys, unknown-predicate `warn`/`strict`
  behavior, structural predicate rejection, catalog-aware overlap checks,
  `doctor --list-multi-closures`, `memory reopen`, and a single Studio-local
  intelligence boundary for claim extraction. The 8×500 stress remains at zero
  overlaps/duplicates with p95 around 0.24 s and the fixture backfill reports
  the expected multi closures.

### Fixed

- **Memory lineage completeness:** lesson edges, proposals and playbooks now
  record `memory_lineage` from their claim, episode or agent source, and
  `backfillLineage` rebuilds those links for existing databases. A project that
  mixes source ingestion with agent-authored lessons no longer fails `doctor`
  with orphan lineage.

## [2.6.0] - 2026-11-02

### Added

- **Memory-backed context compaction:** `memory.contextCompaction` (off by
  default) lets the agent replace finished turns with a deterministic derived
  block that keeps `[MEMO:<id>]` citations from active lessons, claims, paths,
  facets, cited passages and validated traces. The switch preserves the current
  task, the system prompt and the last N messages, never splits a tool-call pair,
  sanitizes text before summarizing, and falls back to the original history on
  empty memory, provider error or budget overflow. The trace records before/after
  characters and tokens, compacted turns, memory ids and the fallback reason. Real
  DeepSeek A/B: ON `ORION-42` with 13,780 prompt tokens; compacted `ORION-42` with
  12,884 (6.5% fewer; 5.5–7.1% across repeated runs), same memory id, no
  knowledge writes.
- **Prompt-reduction validation:** `scripts/e2e_memory_prompt_reduction.py`
  compares a long-context prompt against a short prompt backed by memory. With
  the same answer quality (`ORION-42`), the memory arm used 3.228 prompt tokens
  versus 24.718, an 87% reduction, under a token budget guard.
- **Real-provider memory validation:** `scripts/e2e_memory_deepseek_long.py`
  runs a long DeepSeek interaction with memory ON/OFF over a controlled fixture;
  ON retrieves `ORION-42`, OFF returns `UNKNOWN`, and the report records calls,
  tokens, brief and hits with a token budget guard.
- **Studio assistant memory access:** `memory_inspect` now exposes sources,
  facets, paths, path serving, traversal, evidence, maintenance, health and
  routing settings; new read-only `memory_search` and confirmed
  `memory_retire_path` tools let the default assistant consult and curate the
  new memory without bypassing confirmations. Bridge hypotheses remain
  informational and are not promoted into automatic edges.
- **Final memory evaluation (multigraph plan, E20):** `scripts/memory_evaluation.py`
  runs the reproducible baseline, hybrid-fallback, facets/traversal,
  paths/serving and routing-shadow variants over the same frozen fixture and
  context budget, records tokens, calls, brief and hits in
  `tests/fixtures/memory-eval-v1-report.json`, and keeps `pathServing`,
  `traversal`, `routing.mode` and `bridges` disabled by default. The corpus
  includes homonyms, negation/validity, duplicate sources, no-evidence,
  no-traversal and convergence-without-relation cases.
- **Interdomain bridges (multigraph plan, E19):** maintenance can detect
  convergence of approved traces on the same entity across distinct lenses and
  record a pending `bridge_hypothesis` proposal with candidate claims, paths and
  conditions. Detection is budgeted, deduplicated by entity/lens pair and never
  creates an edge; discarded-event counts are returned in the report and the
  `memory bridges detect` CLI.
- **Model routing (multigraph plan, E18):** `routing.mode` supports `off`,
  `shadow` and `binary`; decisions use a Beta estimate per `task_type` from
  validated outcomes, expected cost, a `p_min` threshold and local-only privacy.
  Binary mode can switch the executed model, shadow records the comparison
  without changing it, and escalation records the frontier fallback. The switch
  is off by default.
- **Beam traversal and coverage (multigraph plan, E17):** with
  `memory.traversal` enabled, query anchors come from aliases, FTS and optional
  vector candidates; a bounded beam expands the graph only when no path was
  served, returns a context pack with per-item justification and records the
  coverage vector (best path utility, sustained fraction, conflicts, intent
  distance, abstention) in the trace. `memory_search` accepts `mode: graph`;
  limits cover depth, beam, expanded candidates, time and characters.
- **Path serving and shortcuts (multigraph plan, E16):** with
  `memory.pathServing` enabled, the brief and `memory_search` try eligible
  active paths before graph retrieval, deliver `[MEMO:path:<id>]` blocks with
  claim sources, expand citations of a path to its claims (and vice versa), and
  record exploration in the trace. Derived `via_caminho` edges are
  reconstructible shortcuts, excluded from search, conflicts and evidence, and
  follow the path state. The switch stays off pending the recorded A/B result.
- **Canonical paths and invalidation (multigraph plan, E15):** approved traces
  consolidate into canonical claim paths, with idempotency per `trace_id`,
  activation after a configurable number of distinct inputs, Beta utility with
  time decay and a prior, and dependency invalidation. A path whose claim stops
  being active is suspended in the same maintenance pass; explicit `memory paths
  list|show|retire` commands and the project memory UI expose path state.
- **Memory baseline (multigraph plan, E0):** `tests/fixtures/memory-baseline/` freezes a
  three-agent project with a curated knowledge set (five lessons, three facts, one active
  playbook), and `scripts/memory_baseline.py` replays it with a deterministic provider,
  writing `baseline.json` with tokens, turns, retries, brief size, injected/consulted/cited
  hits, per-table row counts and schema fingerprints. `--check` fails on any undocumented
  drift. See `docs/internal/memoria-linha-de-base.md`.
- The multigraph implementation plan is now versioned at
  `docs/internal/plano-memoria-multigrafo.md`, with E0 marked done.
- **Independent artifact verdict (multigraph plan, E1):** `validationRules` now reach the
  runtime. After an agent succeeds, `rt::validateArtifacts` resolves `{itemId}`, checks minimum
  size and content pattern, and records the verdict in `memory_validation` linked to the
  episode, with a canonical rule version and artifact hash. The playbook gate consumes these
  verdicts in real runs.
- `memory report` now reads the telemetry database and shows validated/unvalidated runs and
  the approval rate per `task_type`.
- **Lenses and facets (multigraph plan, E14):** every edge carries a lens,
  facets are deterministic descriptions of the active supporting claims and
  regenerate by `claims_hash`, and `memory_search` filters facts by lens.
  Facet embeddings use a separate symmetric-role prefix and fingerprint.
- **Claim extraction from cited passages (multigraph plan, E13):** maintenance
  selects used passages from approved executions, asks a local
  OpenAI-compatible extractor for JSON claims, validates literal quotes, dates,
  units, predicates and entity identity, and stores pending `claim` proposals
  with passage/extractor evidence. Promotion writes a lensed edge and merges or
  invalidates only temporally overlapping single-valued claims.
- **Local sources and passages (multigraph plan, E12):** with
  `memory.sources` enabled, files read by agents and declared paths are ingested
  after execution without an LLM. Markdown, code and text are segmented
  deterministically, secrets are redacted, versions are preserved as
  `superseded`, and `memory_search` returns cited `[MEMO:psg:<id>]` passages.
- **Knowledge version and full traces (multigraph plan, E11):** knowledge writes
  bump a monotonic `knowledge_version` in the same transaction, while telemetry
  writes do not. Every memory-enabled vertex execution records a trace with the
  version consulted, brief/search candidates and scores, delivered and used
  items; `memory trace show <run> <node>` inspects it.
- **Recurrence milestone (multigraph plan, E10):** episodes record
  `intent_template_hash` (the vertex prompt template, never the user prompt), and
  `memory report --recurrence` reports verdict/approval, distinct inputs, intent
  pairs, citation and reuse per `task_type` against configurable thresholds.
- **A/B executor (multigraph plan, E9):** `memory ab run` freezes project knowledge into a
  read-only copy, runs the paired ON/OFF arms for every suite task and repetition, tags telemetry
  rows with the arm and repetition, retries infrastructure failures up to twice, and emits a paired
  report with a 95% CI and the frozen knowledge fingerprint. The Studio action that only compared
  brief size is now labelled "Preview brief size".
- **Prompt cache requested (multigraph plan, E8):** with `memory.promptCache` enabled, Anthropic
  requests carry skill + brief as an ephemeral `cache_control` system block while the execution
  context stays uncached; OpenAI-compatible requests keep the stable skill/brief/context order for
  automatic prefix caching. `memory report` shows the fraction of input tokens served by cache.
- **Embedding representation contract (multigraph plan, E7):** Qwen3-Embedding gets the versioned
  query instruction and no document prefix; `embeddingRevision` and `embeddingTruncateDim` are
  configurable and enter the fingerprint. MRL vectors are truncated, renormalized to norm 1 and
  rejected when NaN/Inf or zero-norm; EmbeddingGemma 2 accepts 768/512/256/128 and Qwen3 32–2560.
  Ready profiles store 768 dimensions for both models.
- **Unified effective memory theme (multigraph plan, E6):** explicit `theme`, legacy
  `domains[0]`, active skill name, vertex label and vertex id, resolved by the same
  accent-folding identifier rule in TypeScript and C++. The vertex window shows the theme origin,
  and changing the active skill without an explicit theme changes the lesson filter.
- **Typed agent failures (multigraph plan, E5):** `rt::AgentFailure` carries the enumerated
  `errorClass`; the generated wrapper checks it before proposing a lesson, so infrastructure
  failures (429/5xx/auth/gateway/config/sandbox) never become knowledge. Proposals carry
  `errorClass` in the payload, and failure text is normalized (UUIDs, timestamps, long numbers)
  before deduplication.
- **Self-contained evidence (multigraph plan, E4):** `memory_evidence` is now an evidence
  snapshot table in the knowledge database (target kind/id, action, episode, validator, artifact
  and excerpt hashes, summary) with no foreign key to episodes or edges. Promotions, demotions,
  invalidations and direct creates write snapshots, so telemetry pruning no longer removes the
  proof. `memory report` and the project panel expose evidence counts and missing active targets.
  Telemetry schema version is now `3`.
- **Automatic pending indexing (multigraph plan, E3):** after every persistent run, and in the
  maintenance worker, pending embeddings are indexed outside the read path with a 10 s / 64 object
  budget. Provider failures never fail the run. `partial` indexes now serve hybrid search: indexed
  items get vector scores while unindexed items still enter lexically; `stale`/`pending`/`failed`
  remain lexical. `memory health` and the project panel show indexed and pending counts.
- **Consulted vs used (multigraph plan, E2):** `memory_hit.consulted` and
  `memory_usage.invalid_citations` split search results from real citations. `memory_search`
  returns `[MEMO:id]` per item plus the citation instruction, and citations of IDs not delivered
  in the run are ignored and counted. The report separates injected, consulted, cited from the
  brief and cited from search. Telemetry schema version is now `2`.

### Changed

- With `globalDefaults.memory.validatedReinforcement` enabled, the agent outcome only updates
  `last_used`; utility and success/failure counters wait for the independent verdict
  (`recordValidation`). Disabled by default, preserving the 2.5.0 behavior.

### Fixed

- Generated pipelines with memory-enabled agents no longer fail to compile: the task
  lambdas capture `arx_item_id`, used by `buildBrief`. This affected every memory graph,
  including `scripts/e2e_memory.py`.
- `scripts/e2e_memory.py` now reads usage, hits and episodes from the telemetry database,
  checks agent failures as lesson proposals and no longer expects the removed Blackboard
  prompt block.

## [2.5.0] - 2026-10-31

### Added

- **Project memory simplification (Phases A-C):** per-vertex `off`/`consult`/`learn` modes, project
  memory defaults, proposal-based lessons, separate telemetry, memory validation, `task_type`,
  token-budgeted briefs and context A/B.
- **Continuation state (D1 v2):** project-declared keys with `project`/`task_type`/`item` scopes,
  JSON-schema validation after sanitization, TTL, CAS, `replace`/`versioned` history and
  `memory_state_get/set/list/history`; CLI `memory state` and the Studio **State** tab.
- **Signal quality (B2-B6):** cited `[MEMO:<id>]` usage tracking, utility separated from confidence,
  enumerated `errorClass` with infrastructure failures excluded from lesson proposals, and
  validator-gated playbooks with distinct-input promotion, 24h rate limit, unpromote and auto-demote.
- **Embedding index v2:** full fingerprint (endpoint/model/dimension/prefixes/metric/version),
  `ready`/`stale`/`pending`/`partial`/`failed`, reindexing that discards old fingerprints and
  lexical fallback; EmbeddingGemma 2 and Qwen3-Embedding-4B profiles.
- **A/B v2:** versioned 12/4/4 suite, seeded interleaved order, paired validator approval, 95%
  Student-t intervals and secondary token/turn/cost/latency deltas; CLI `memory ab validate|order|report`.
- **Cost and semantics controls:** prompt-cache token accounting in `run_usage`; single-valued and
  multi-valued fact predicates; briefs guided by `task_type`, theme and vertex prompt template with
  SQL theme filtering and cache invalidation.
- **Studio assistant memory tools:** `memory_inspect` for project/workspace/vertex levels and
  confirmed `memory_review_proposal`, `memory_declare_state_key` and `memory_unpromote_playbook`.

### Changed

- Memory and CLI documentation rewritten around the three modes, continuation state, proposals,
  fingerprint states and the A/B protocol.
- Legacy `AgentBlackboard`, `SemanticMemoryEngine`, legacy JSON import and the native
  `arestrix.memoria` server removed. No migration is provided for old projects.

### Pending

- The memory plan (Phases A-C) is complete. Phase D (advanced multigraph: facets, domain knowledge,
  claim paths and model routing) is a separate program outside this plan. See `docs/en/roadmap.md`.
- The A/B execution harness, institution level in the Studio assistant and live embedding-provider
  validation are tracked there as operational pendings.

## [2.4.0] - 2026-10-29

### Added

- **Context compression for the agent loop:** tool observations are routed by content kind and
  compacted before the next model turn. JSON uses a structure-aware crusher (array/string caps),
  logs keep the first/last lines and deduplicate repeated patterns, and code keeps imports,
  signatures, types and top-level comments while pruning bodies. Thresholds are expressed in
  estimated tokens; the whole pass is skipped below them.
- **Reversible cache (`CCR`) and `retrieve`:** every compressed block is stored byte-for-byte in
  `%LOCALAPPDATA%\Arestrix\ccr` (outside the repository), with a 7-day TTL and a 256 MB cap per
  project plus global pruning. The model sees a `[CCR:<token>]` note and can call `retrieve` to get
  the original; an already compressed block is never compressed again.
- **Prose compression (optional, ONNX):** a BPE/ByteLevel tokenizer for Kompress-v2-base and
  fp32/int8 ONNX adapters. Prose is inferred in 2048-token windows, which keeps memory bounded and
  avoids the DirectML crash on long sequences; blocks above 8192 tokens are left intact instead of
  being truncated.
- **GPU acceleration (DirectML):** optional `ARESTRIX_WITH_ONNX_DML` build. DXGI enumerates adapters
  and the runtime picks the discrete GPU by dedicated VRAM (the adapter at index 0 is often the
  Intel iGPU). On the development GTX 1650, warm inference went from ~0.45 s to ~0.10 s at 394
  tokens and from ~3.1 s to ~0.77 s at 1,579 tokens, with identical output. The provider falls back
  to CPU when the GPU or `DirectML.dll` is unavailable.
- **Machine-aware model recommendation and download:** `prose_model_status` reports CPU, RAM, disk
  and GPUs; the recommendation chooses GPU/fp32/int8. The model is downloaded from a pinned
  Hugging Face revision with SHA-256, `.part` resume, atomic install, progress and cancellation.
  The Properties panel shows the hardware, the recommendation and the download controls.
- **CLI support:** `arestrix-cli compress <file> [--prose] [--json]` diagnoses the compressor and
  reports the provider; `compress --status` prints CPU/RAM/disk/GPUs, the chosen adapter and the
  recommendation.
- **Example 14 - compressed context:** a static vertex writes an 80-event JSON; the agent reads it,
  receives the compacted form plus `[CCR:...]`, uses `retrieve` to recover the whole original and
  exports a summary containing the final sentinel `SENTINELA-14-FIM`.
- **Release ships ONNX Runtime + DirectML:** `scripts/fetch_onnxruntime.py` pins ONNX Runtime
  DirectML 1.24.4 and DirectML 1.15.4 by SHA-256 and builds a normalized runtime. The deploy caches
  it, builds with `--onnx-dml`, packages with `--require-onnx --require-directml`, copies the three
  DLLs and the licenses into the installer, and the installer smoke test checks `onnx`/`dmlBuild`.
  The generated pipeline executable also links the ONNX import library and finds the DLLs next to
  the installed app.

### Fixed

- Prose blocks above the tokenizer limit no longer lose their tail: the block is returned unchanged
  instead of being compressed into a prefix.
- DirectML no longer takes down the process on long sequences: inference is chunked and direct
  adapter calls above 2048 tokens fail closed.
- Generated pipelines link `dxgi.lib` (GPU detection in the core) and, when present,
  `onnxruntime.lib`; the runtime DLLs are copied next to the generated executable.

## [2.3.0-beta.2] - 2026-10-28

### Added

- **Path-end badges and write-conflict warnings:** when the graph has more than one entry or exit,
  the vertices where paths start and end carry `INÍCIO`/`FIM` badges (`START`/`END` in en-US), so
  disjoint paths that run in parallel are visible without changing the topology. The status bar counts
  the paths of the active graph and, when there is more than one, the Console announces them before
  compiling; its **Trilhas** button colors each path on the canvas. The context menu of an `FIM`
  vertex offers **Unir trilhas com o Assistente…**, which hands the Assistant the enumerated paths
  (labels, types, skills, artifacts and the author's first C++ comment) so it can decide semantically
  whether and where they should converge — the applied operations are a single undo step. The same
  action works inside a subflow (the request carries `parent_path`), and a deterministic fallback,
  **Sugerir junção (análise local)**, scores declared signals (folder, artifact type, skill, MCP
  server, shared name terms) and only adds the junction when they are enough, always explaining the
  criterion. The `[TRACE]` console line now reports `concurrency=`, the peak number of tasks running
  at the same time. Two vertices with no flow path between them that declare the same Output
  destination or MCP output file raise a `resource_conflict` **warning** — never an error — shown by
  *Validate DAG* and logged in the Console before each run. The assistant's C++ validator
  (`GraphDocument::validate`) applies the same rule, so `validate_graph` reports it too.
- **Paths and junction guide + Example 13:** new `docs/en/paths-and-junction.md` and
  `docs/pt-BR/trilhas-e-juncao.md` document the flow projection, the badges, the write conflict and
  both junction paths. `examples/13-trilhas-independentes` is a runnable, model-free project with two
  disjoint three-vertex paths, each delivering to `exports/`.
- **Submodule update guard:** the new `Submodule updates` workflow runs weekly (and on demand),
  compares every submodule gitlink with its upstream branch and opens or updates the
  `chore/submodule-updates` pull request. The merge stays manual; only fast-forward updates are
  applied, diverged submodules are reported and reference-skill changes point to the required review.
  `npm run submodule:check` / `submodule:update` now cover every submodule in `.gitmodules` using the
  same rules.

### Changed

- **Skill guard references:** NVIDIA SkillSpector advanced from `v2.12.0-630-g69d7d059` to
  `v2.12.0-1159-g2b9f4512` (`2b9f451`). The reviewed `SKILL.md` adds the rule that scans stay on
  `--no-llm` unless the user asks for LLM analysis and that CLI providers are never selected on the
  agent's own initiative; `skill-validation-policy.json` carries the new commit, tree, hash and
  `policyVersion`, so existing skill approvals return to `PENDING` until re-audited.
- **Dependency stack:** upgraded to Vite 8.3.5 (rolldown), TypeScript 7.0.2, Vitest 5.0.5,
  three 0.186.1, lucide 1.61.0, `@hpcc-js/wasm` 2.36.0 and `puppeteer-core` 25.16.0. The Vite config
  now uses `import.meta.dirname`, the lucide SVG converter follows the 1.x `IconNode` format, and the
  TypeScript config drops the removed `baseUrl` option.
- **Submodules:** monaco-editor advanced to `dbf1945` (`v0.57.0-26`) and simdjson to `9c00353`
  (`v5.0.5`).

## [2.3.0-beta.1] - 2026-10-27

### Added

- **Assistant nested graph editing:** `add_node`, `update_node`, `remove_node`, `move_node`, `connect`,
  `disconnect`, `clear_graph`, `get_graph`, `get_node`, `validate_graph`, `attach_skill` and `attach_mcp`
  accept an optional `parent_path` with the chain of subflow/module ids. Nested edits return a single
  `set_child_graph` operation, so one Ctrl+Z restores the previous subgraph. Nested MCP governance is
  validated recursively.
- **Assistant workspace and project tools:** the default-model chat can list approved workspace **skills**,
  read them, attach them to agent vertices, discover **MCP** servers and their tools, and attach only
  **audited MCP servers** to agents or `mcp` vertices through `attach_mcp`. The Studio MCP ledger is
  mirrored to `.workspace/governance/mcp-ledger.json` so the native assistant refuses rejected or
  unaudited servers in the attach flow and in `validate_graph`. The project **name, version, description
  and output folder** can be updated after confirmation. Skill snapshots keep the audit metadata so the
  Studio validator can still enforce the governance ledger.

### Changed

- **File menu / Backstage:** the **Open** screen now follows the Microsoft Office file picker,
  with a locations list, search, recency groups, vector icons and the columns **Name / Date
  modified / Type / Size**.
- **File menu / Backstage:** **Info**, **New Project**, **Save**, **Export** and **Studio Options**
  were reviewed and aligned with the Office shell: shared form panels, action cards, vector icons,
  consistent primary/secondary buttons, and light/dark parity.
- **Studio Options** is now a settings hub for **Studio**, **Workspace** and **Catalogs**; folder and
  approved-skill/MCP lists moved to the single owner, **Workspace Properties**.
- **Screenshots and docs:** added the redesigned Open screen capture and refreshed the interface,
  properties and showcase documentation.
- **Library Phase 1:** the embedded GitHub-branded skill catalog is now the **Arestrix Library**.
  Fictional repository URLs were removed, the library import path runs through the Skill Guard
  auditor before touching a vertex, and `modal:open-github-repos` now deep-links to
  **Properties → Studio/Workspace → Libraries**.
- New **Libraries** section in Studio and Workspace Properties: create a local library and register
  a repository source directly in the Properties shell. Real GitHub synchronization remains an
  explicit, audited step planned for the next phases.
- **Library Phase 2:** asset model (`skill`/`mcp`), `LibraryStore`, `LibraryService`,
  `LibraryAuditGate` and adapters. The built-in and Workspace catalogs can be imported into a
  library with audit, hash and policy metadata; edits create immutable derivatives, and approved
  assets can be installed into `.workspace/skills`/`.workspace/mcps`. Synchronization only reads
  metadata; asset blobs will be downloaded on demand after project selection in Phase 5.
- Libraries section now exposes **Import built-in catalog** / **Import Workspace catalog** and
  shows the number of indexed assets.
- **Library Phase 3:** library/asset tree inside the Properties shell, with search, type filter,
  provenance/audit detail and actions to re-audit, duplicate/edit, install and remove. Libraries
  can also be exported, imported from a file and cloned. Studio, Workspace and Project now share
  the same library model; Project gets an enable/pin section (`ProjectLibraryStore`) whose pins
  will be consumed by the agent/graph selector in Phase 4.
- **Library Phase 4 (skills/MCPs):** `LibraryPickerModal` with audited asset selection, derive and
  create-new actions; the agent Skills tab now reads real library assets and re-audits before
  inserting a snapshot with `derivedFrom`/audit metadata. The agent Tools modal can install an MCP
  asset from a library into the Workspace and refresh the MCP picker. Project pins filter and
  prioritize the picker.
- **Library Phase 4.1:** the agent Skills editor detects when the library asset behind a snapshot
  changed, shows an update banner and can apply the re-audited library version after confirmation.
  Vertex templates are now library assets (`agent-template`): custom templates can be saved to a
  library with schema audit, and `TemplateModal → Libraries` registers and inserts a library
  template into the graph.
- **Library Phase 5:** real GitHub source through the native C++ `fetch_library_source` endpoint,
  with host allowlist, commit pin, SPDX license check, size limits, short cache and optional PAT
  from `ARESTRIX_GITHUB_TOKEN`/`GITHUB_TOKEN`. Source synchronization reads only the manifest/tree;
  assets are created as `PENDING`, downloaded on demand after selection, audited and only then
  promoted. Rejections discard the downloaded content. The Properties UI can register a source
  with a ref, sync it, download/audit an asset and install it.
- **Library Phase 6:** removed the legacy `GitHubReposModal` and `GitHubSkillsRegistry`; the
  built-in catalog now lives in `BuiltinLibraryCatalog`. Ribbon, Backstage, Defaults and the node
  modal open **Properties → Libraries** directly. Legacy `arestrix_github_skills_repos` entries are
  migrated to real `ILibrarySource` entries, and the legacy tests were replaced by library tests.
- **Library test automation:** `npm run test:libraries` runs the full frontend E2E
  (source → sync → download → audit → install → derive → template → pins) plus the filtered C++
  GitHub-source tests. `npm run test:libraries:live` adds a live GitHub manifest check.
- **Library Phase 7 (homologation):** `npm run homologation:libraries` runs a deterministic
  frontend + native gate against a local GitHub mock and writes report, matrix, environment,
  request log and stage logs under `release/homologation/<runId>/`; `--live` adds a real GitHub
  manifest smoke. The test-only override requires `ARESTRIX_TEST_MODE=1` and loopback URLs. Three
  UI/install/offline cases remain manual; keyboard navigation and focus are approved.
- **Dark theme canvas:** switching the application theme now synchronizes the graph canvas
  background. In the dark canvas, vertices use a graphite body (`#1f2937`) with light title and
  port labels instead of the light white card.

### Fixed

- **Assistant parity with the current Studio:** the default-model chat now knows and creates
  **Call** vertices and `call` edges (with `maxCalls`, timeout, error policy and async settings),
  edits **Interaction** and **Call** settings, applies the same call/interaction rules as the
  Studio validator, lists artifacts from `exports/` and `workspace/`, and confines artifact reads
  to the project. When the default AI is missing, the banner opens **Properties → Studio →
  Studio model** instead of the project defaults.
- **Assistant run governance:** an Assistant-initiated run is now handed to the Studio's
  `PipelineRunner`, so the same `GraphValidator` gate (topology plus the skills/MCP audit ledger)
  applies before the pipeline starts, instead of calling the backend directly.

## [2.2.0-beta.1] - 2026-10-27

### Added

- Unified light/dark modal design tokens (`office-modals.css`) covering overlay, title bar, tabs,
  surfaces, text, borders, inputs, buttons, cards, tables, code panels and scrollbars.
- Office-style Properties hub in Backstage with shared screens for Studio, Workspace and Project,
  scope navigation, editable sections, origin badges and shortcuts to the existing specialist editors.
- Settings foundation for the Properties screens: Studio, Workspace and Project stores,
  `SettingsResolver` with Studio → Workspace → Project → Vertex precedence, secure
  `studio.config.json`/`workspace.config.json` read-write endpoints with local fallback, and
  origin badges on resolved values. No secret value is persisted in either configuration file.
- Studio Properties editing (stage 3): language, canvas background and the Studio/Assistant default
  model can now be changed with dirty-state tracking, Cancel/Save and immediate persistence. The
  default model is written to the same `ARESTRIX_DEFAULT_*` environment variables used by the native
  backend. Credentials and the AI Gateway are editable with write-only key fields.
- Project Properties editing (start of stage 5): project name, version, description and output folder
  can now be edited with the shared draft/save flow. Saving updates the manifest, the graph metadata
  and the active-project indicator.
- Studio credentials and AI Gateway editing: provider keys are write-only (status only, never displayed),
  the AI Gateway URL/virtual key/fail-closed flag can be updated, and corporate locked policies remain
  read-only. Secrets continue to live only in the OS environment/vault, never in JSON or localStorage.
- Project defaults and environment editing: provider/model, sandbox limits, allowed tools and memory
  flags can be overridden in the project; `.env` entries are sanitized so only `${VAR}` references are
  persisted and literal secrets are never shown or written to `arestrix.project.json`.
- Workspace sandbox and audit editing: isolation, network, memory and timeout defaults plus
  auto-verification and strict mode are editable. `workspace.config.json` is now read/written inside
  `.workspace/`, matching the manifest produced by `WorkspaceManager`. Rebuilding `.workspace` preserves
  edited properties, and “Restaurar padrões” resets only sandbox and audit settings.
- Legacy settings entries now deep-link to the new Properties screens: Backstage Options language and
  governance, Ribbon pipeline/tools defaults and the Assistant defaults alias open the owning scope and
  category instead of the old monolithic modal.
- Vertex Sandbox, Model, Code Mode/Tools and Memory dialogs now extend the shared `BaseModal` Office
  shell, with the same title bar, resizable window and standard footer while keeping explicit
  inheritance and per-vertex overrides.
- Studio Advanced now documents the Windows/Linux `studio.config.json` paths and can restore visual
  preferences without touching language, model or credentials. Fixed explicit light-canvas persistence
  when the previous fallback preference was dark.
- Project General now edits the SQLite database path alongside name, version, description and output
  folder. The Project Manager settings tab is now a read-only summary that deep-links to Project
  Properties, removing the duplicated editor.
- Global theme preference (Light / Dark / Follow system) is available in Studio Properties. The dark
  theme now covers the ribbon, task pane, console, status bar, Backstage and Office modals, while the
  canvas background remains an independent preference.

### Removed

- Database backup/dump subsystem: `DatabaseBackupService`, `backupMode` (DDL + data / schema-only),
  the shutdown SQL dump (`storage/database.sql`) and the memory snapshot (`storage/memory.dump.json`)
  export/restore cycle. Arestrix no longer exports, versions or restores database backups; that
  responsibility is external to the product. Local integrity checks (corrupt-database quarantine) and
  telemetry retention moved to `MemoryDatabaseGuard`, and the safe `.gitignore` now also blocks
  `*.sql`, `*.dump.json` and `*.db.corrupt-*`.

### Changed

- All Studio dialogs now share the Office 365 modal shell: neutral title bar, elevated surface,
  10px radius, 34px tabs, 32px form controls, right-aligned 58px footer and compact Fluent buttons.
- Modal title bars now use the Arestrix SVG mark and SVG window controls instead of emoji/ad-hoc
  glyphs.
- Legacy inline modal colors are remapped to the shared tokens in dark mode, including MCP cards,
  template cards, Graphviz viewport, importers and runner surfaces.

### Fixed

- Graphviz export dialog recenters after being shown, using its real percentage-based dimensions.
- Project Manager recent-projects tab now resolves the existing `project_manager_modal.tab_recents`
  translation instead of displaying the raw i18n key.
- Explicit light-canvas persistence no longer falls back to a previous dark preference.

### Known limitations

- The dark theme was validated at 1600×1000 and 1024×768 on the main shell and Properties screens;
  secondary legacy editors may still need contrast polish.
- Clean-machine install/upgrade/uninstall, Linux packaging, signed remote catalog and the full
  acceptance matrix remain pending.

## [2.1.0-beta.1] - 2026-10-26

### Added

- Windows PE version metadata (`ProductName`, `ProductVersion`, `FileVersion`, `CompanyName`) for all
  shipped executables, required by Windows packaging metadata.
- Windows Inno Setup installer (5B2, work in progress): `scripts/package_release.py --installer`
  builds a per-user setup from the validated staging tree and runs an environment preflight:
  WebView2/VC++ are hard requirements; Git, Git identity, GitHub credential, MSVC Build Tools and
  provider API keys are reported without exposing values, and missing optional items ask for
  confirmation (silent installs log the report). The setup creates Start menu/desktop shortcuts
  (desktop checked by default and optional), registers an `App Paths` entry and is published
  alongside the portable ZIP. Upgrades reuse the same `AppId` and previous install
  directory/tasks, replacing only application files so user projects are preserved. The deploy
  workflow installs Inno Setup and uploads the setup plus its SHA-256 sidecar. Clean-machine
  install/upgrade/uninstall, silent install and Intune/SCCM validation remain pending for a future
  validation gate.
- Canvas background preference: the floating canvas HUD can switch the graph canvas between the
  default light background and a pure black background with a slate grid. The choice is persisted
  in `localStorage` (`arestrix_canvas_background`) and reapplied on startup without modifying the
  graph or project files.

### Changed

- Running a pipeline no longer expands the console automatically. A collapsed terminal stays
  collapsed for the whole run; the user opens it explicitly when needed.
- The floating graph visualization controls (layout, follow, clear, fit, zoom and grid) are hidden
  while a pipeline is compiling or executing and return when it succeeds or fails.
- Ribbon visual refresh (stages 1–2): the title bar, tab strip and every ribbon tab (Home, Insert,
  Agents, Connectors, Data, Run and contextual tabs) now use the Office 365 visual language
  (neutral chrome, elevated white panel, 34px tabs, Segoe UI typography, larger command buttons,
  compact labels and a unified vector SVG icon set). Emoji command icons were removed from the
  ribbon; the remaining status glyphs are limited to autosave/Git state and validation feedback.

### Known limitations

- `2.1.0-beta.1` is a development pre-release. The Windows installer is
  included, but clean-machine install/upgrade/uninstall, silent install and Intune/SCCM validation
  remain pending. Linux packages, the signed remote catalog and the full acceptance matrix in
  [docs/quality/beta2-test-plan.md](docs/quality/beta2-test-plan.md) also remain pending.

## [2.0.0-beta.1] - 2026-10-26

Beta 2 focuses on a single SVG graph layer, a cleaner post-run editing experience and console
usability.

### Changed

- The graph now has a single visual layer. `NodeView` and `ConnectionView` keep logic, geometry and
  state only; the duplicate Three.js vertex/edge meshes, raycasts, text SDF factories and the
  `troika-three-text` dependency were removed. WebGL remains only for the grid and rubber-band.
- Finishing a run returns every vertex to edit mode (opaque, selectable, draggable). The result is
  preserved as a compact header badge (`✓ duration`, `✕ duration` or `—`), with status, duration and
  time in its tooltip. Starting a new run or the canvas broom clears the badges.
- The console collapse button now uses the same `ᐱ`/`ᐯ` glyph as the ribbon, including when the panel
  is collapsed by the splitter or reopened automatically.
- Terminal and telemetry lines are selectable and copyable again; the global `user-select: none`
  rule no longer blocks marking text in `.console-line`.
- The virtual `webui.js` runtime script is injected after Vite HTML processing, removing the
  `can't be bundled without type="module"` build warning while preserving the tag in the final HTML.

### Fixed

- Late telemetry can no longer re-enable execution visuals after a pipeline finishes; vertices stay
  in edit mode and the trace overlay only reapplies results.
- Memory snapshots now resolve `.arestrix/memory/memory.db` from the project root, never from the
  process working directory. Export refuses to create an empty database and preserves an existing
  snapshot; startup quarantines a corrupt memory database after `PRAGMA quick_check` before
  restoring it.
- `memory_search` now enforces the vertex `domains` and the requested result limit. Generic facts
  without an explicit domain are hidden from restricted agents, and expired temporal edges are no
  longer returned.
- Consulted memories are recorded in `memory_hit` even when they were discovered by `memory_search`
  and were not injected in the brief. Hit summaries now expose `consulted` and `usedInjected`.
- `contextBudgetTokens = 0` now disables the memory brief instead of meaning "unlimited budget".
- Memory writes are sanitized before persistence: lessons, episodes, edges and the Blackboard
  redact known secrets (OpenAI/Stripe, Google, AWS, GitHub, Slack, Bearer, URL parameters and PEM
  private keys). Snapshots are sanitized before Git export, including legacy rows.
- Removed the dead `generateBatchSource` path and the legacy `AgentBlackboard`/
  `SemanticMemoryEngine` usage from active generation. The classes remain only for old-data
  compatibility and are marked as legacy. Documentation now reflects the real memory behavior.
- The contextual ribbon now edits only fields the C++ generator consumes. Inherited agent
  temperature/timeout are materialized when overridden, Switch cases are inserted before the
  `default` and participate in undo/autosave, critical sections generate one `tf::Semaphore` per
  `criticalSectionId` (with `parameters.maxConcurrency`), Subflow navigation uses the real graph
  stack, MCP testing executes the configured tool, and ribbon dialogs replace `prompt`/`confirm`.
  The ribbon body grows with its content and respects the window width.
- SVG vertices now capture pointerdown on the whole visual surface. Text titles, the type label, the
  header icon and the status pills were painted above the body and swallowed the click, so selecting
  a vertex sometimes required two or three attempts; ports and action-bar buttons keep their own
  interactions. Selection events also carry the node data consistently, and quick-action buttons now
  route selection through the canvas so the selection ring and Delete/Backspace stay in sync.
- Double-clicking a Subflow/Module on the SVG layer now dives into it (the SVG overlay previously
  swallowed the canvas `dblclick`), and entering/leaving a hierarchy level fits the new level in the
  viewport. A vertex drag now starts only after a 4px threshold, so a click with hand jitter no
  longer moves the vertex or creates spurious undo entries, and the drag is finalized when the
  pointer is released over an input port or the `pointerup` is lost. Wheel zoom again anchors on the
  real cursor position when the canvas is offset by the ribbon/breadcrumbs, and interaction/camera
  listeners are removed on disposal. Vertex titles now wrap into up to two lines instead of
  overflowing the card (the shared text helper never inserted line breaks), and a truncated title
  exposes the full label through a native SVG tooltip.
- `.workspace/` directories are now ignored by Git and excluded from portable packages. They hold
  workspace assets with machine-specific absolute paths (for example
  `C:/Projetos/.../.workspace/workspace.config.json`) and must never be published in a release.
- Project auto-commit no longer depends on a machine-wide Git identity. When `user.name`/`user.email`
  are absent (clean machines and CI runners), the commit uses a one-shot
  `Arestrix <arestrix@localhost>` fallback via `git -c ... commit` instead of failing with
  "Author identity unknown". No local config is persisted, so a global identity configured later
  still applies; the native test no longer requires a pre-configured OS identity.
- `DefaultIntelligenceService` now honors an injected API caller even when the provider key is not
  set. Tests and embedders no longer silently fall back to the static 80/85 heuristic on clean
  environments; the HTTP path still requires a real key.
- Cross-platform CI hardening: skill-reference SHA-256 hashes now normalize CRLF before hashing
  (Windows CRLF checkouts and Linux LF checkouts agree; the policy lock was regenerated), Vitest
  forces the canonical `pt-BR` locale instead of relying on `navigator.language`, and the native test
  translation unit includes `<cstring>` so `std::memset` compiles with GCC.
- The interaction host stdin reader is now intentionally kept for the process lifetime. Destroying
  its mutex/condition variable at shutdown while the detached reader thread was still blocked made
  successful host interactions exit non-zero on POSIX (the Linux CTest job exposed it).

### Added

- Automated Windows x64 portable deploy: `.github/workflows/deploy.yml` runs the release gate,
  builds the portable ZIP with `package_release.py` and publishes it to GitHub Releases. Pushes to
  `main` update the rolling `latest` pre-release; `v*` tags publish/update their own release. The
  release carries the ZIP, `.zip.sha256`, `SHA256SUMS`, `SBOM.json`, `release-manifest.json` and
  `release-report.json`, so testers can run the Studio from any folder without a development
  checkout. Both READMEs now point to the `latest` build.
- Pull-request CI: `.github/workflows/ci.yml` runs quality/static checks, Vitest + Studio build,
  native Windows CTest and native Linux CTest. The four jobs are required status checks on `main`;
  the repository owner keeps an `always` bypass for urgent direct pushes. Dependabot is enabled for
  npm, GitHub Actions and Git submodules, and both workflows now use Node 24 with `checkout@v7`,
  `setup-node@v7`, `setup-python@v7` and `action-gh-release@v3`.
- Arestrix Skill Guard: the `security-audit-skill` (Cloudflare) submodule, a project skill at
  `.agents/skills/arestrix-skill-guard/`, and a second deterministic audit layer for supply chain,
  persistence, credential access, tool abuse, data isolation and resource exhaustion. Skill
  approvals now carry a `policyVersion`; changing the NVIDIA/Cloudflare references or the local rule
  set invalidates old ledger entries and requires re-audit (existing custom skills appear as
  `PENDING` after this upgrade). `npm run check:skill-references` pins
  commits, trees and `SKILL.md` hashes; the review runbook is in
  `docs/quality/skill-reference-review.md`.
- Institution memory service: the new `arestrix-memory` executable exposes the
  `MemoryInstitutionService` contract over authenticated HTTP (`/v1/status`, `/v1/context`,
  `/v1/lessons`, `/v1/policies`) and MCP (`tools/list`, `tools/call`, stdio and `/mcp`). Tokens come
  from `--tokens-file`, `--tokens-json` or `ARESTRIX_INSTITUTION_TOKENS`, stay in memory only and
  fail closed when absent. `scripts/e2e_memory_institution.py` covers roles, HTTP and MCP.
- Per-vertex memory write governance: `writeKeys`, `maxLessonsPerRun` (default 20),
  `maxLessonChars` (default 4000) and a global 5000-active-lesson cap. The limits are
  configurable both on the vertex and in **Global Defaults → Memory**.
- Project memory purge and retention: `retentionDays` (default 180; 0 = keep) in
  **Global Defaults → Memory**, shutdown pruning, `arestrix-cli memory prune|purge`,
  `secure_delete=ON`, full purge of hits/evidence/audit and `VACUUM`.
- Memory snapshot v2 exports the full cognitive graph (scopes, closure, nodes, temporal edges
  and working rows), imports transactionally, preserves IDs/timestamps/confidence/status and
  rebuilds FTS5. Snapshot v1 remains importable and is also restored in a transaction.
- Generated pipelines resolve the memory database from `ARESTRIX_PROJECT_ROOT` (honoring
  `ARESTRIX_MEMORY_DB` first), use `ARESTRIX_RUN_ID` for hits/usage, retry short SQLite
  `SQLITE_BUSY`/`SQLITE_LOCKED` races, and enforce a unique key on `memory_hit`.
- L2 schema foundation: `memory_proposal`, `memory_embedding`, `memory_playbook` and
  `memory_alias`; `memory_episode` now stores task type, outcome, tool sequence, files,
  artifacts, evidence, success signals and redaction count.
- Deterministic L2 extractor turns successful/failed episodes into pending proposals (lesson,
  fact, entity, playbook, summary). Promotion is manual with evidence checks and audit, exposed
  in the Studio Memory Center and via `arestrix-cli memory proposals list|accept|reject`.
- Optional hybrid retrieval: OpenAI-compatible `/v1/embeddings` provider (default
  `embeddinggemma-2`, 768d, asymmetric search/document prefixes, off), SQLite BLOB vector
  index, incremental reindex and reciprocal-rank fusion of lexical, graph and vector
  candidates. Lexical fallback is always preserved; `memory embeddings status|test` and
  `memory reindex` are available in the CLI, with configuration/test/reindex in the Studio.
- Deterministic memory consolidation: alias-based entity resolution, duplicate lesson/fact
  merge with evidence preservation, `SUPERSEDES`/`CONTRADICTS`/`GENERALIZES`, fact expiration,
  decay into `dormant_at`, and hit-based reinforcement. Conflicts and decay are visible in the
  Studio; `memory consolidate` runs the same pipeline from the CLI.
- Opt-in background consolidation per project (`consolidationMode=off|idle|after_episodes`,
  idle/episode thresholds, dormant days), only for persistent memory. The worker runs outside the
  recall path, exposes runs/last run/next trigger/error in the Studio, and stops deterministically
  when the project or process closes.
- Authenticated `GET /metrics` on `arestrix-memory`, with Prometheus counters for REST/MCP requests,
  MCP notifications, 401 failures, response classes, uptime and version. `/metrics` requires a
  `viewer` bearer token and adds no high-cardinality labels.
- Procedural playbooks: successful trajectories compile by `task_type`, become `candidate` on
  the first evidence and `active` on the second, track success/failure counts and evidence,
  are recovered into the memory brief within budget, appear in the Studio and persist in
  snapshot v2. Failures never create a new playbook.
- Workspace memory: separate `.workspace/memory/memory.db`, project-reads-workspace
  inheritance, explicit evidence-backed promotion of lessons/facts/playbooks with audit, CLI
  and Studio flows, and sibling isolation. Institution contract adds in-memory tokens,
  viewer/editor/admin roles and immutable ancestor policies; `arestrix-memory` exposes it over
  authenticated HTTP, `/mcp` and MCP stdio.
- **Strictly Optional Git Synchronization (100% Local by Default):** Git/GitHub synchronization is now opt-in (`enabled: false` by default for new projects). If disabled, all project files, SQLite databases (`storage/database.sqlite`), and cognitive memory (`.arestrix/memory/memory.db`) reside exclusively on local disk with zero Git operations, zero network overhead, and zero dump exports.
- **Configurable Backup Mode (Privacy & LGPD/GDPR Compliance):** Projects support two backup modes: "DDL + Data" (full tabular export) and "DDL Only / Schema Only" (table structure without rows), preventing sensitive data and PII from reaching Git.
- **Deterministic Plaintext Dumps & Ghost Commit Elimination:** Volatile timestamp headers were removed from SQL and JSON memory dumps. Files are only updated on disk if their actual contents have changed, preventing packfile bloat and delta churn.
- **95 MB Dump Ceiling Protection (GitHub GH001 Hard Limit Safeguard):** `DatabaseBackupService` enforces a strict 95 MB size check to avoid pushing files exceeding GitHub's 100 MB hard limit.
- **Native Pre-Commit Secret Scanning:** `GitSyncService` scans staged diffs for common API keys (`sk-...`, `AIza...`, `AKIA...`, `ghp_...`) and blocks commits with a clear error if exposed secrets are detected.
- **Expanded `.gitignore` Rules:** Automatic exclusions for local AI model weights (`*.gguf`, `*.safetensors`, `*.bin`, `*.onnx`, `models/`), columnar datasets (`*.parquet`, `*.arrow`, `*.feather`, `*.h5`), media, and runtime caches.
- **Timed Git Push and Rate-Limit Protection (GitHub Abuse Prevention):** Decoupled local commit from remote push. Pipeline execution (`F5`) now records fast local commits without consuming remote GitHub network quotas.
- **Batched Timed Push Timer:** Background timer (default every 10 minutes) automatically batches and pushes pending changes or unpushed commits when detected.
- **Immediate Manual Push Action:** Dedicated one-click Push button on Quick Access Toolbar (QAT) and within `GitAccountModal` automation settings.
- **Git History Audit:** Verified entire repository history confirming `.arestrix` directories have never been tracked or committed.

- Project memory is now stored in SQLite (`.arestrix/memory/memory.db`) by `MemoryStore` and
  `MemoryService`, with scopes, nodes, temporal edges, episodes, evidence, audit and working state.
- Temporal multigraph queries (`as of`, invalidation, recursive neighbours) and FTS5 node search.
- `memory_usage` records API prompt/completion tokens, calls, latency and injected memory context
  for each agent; `scripts/memory_report.py` summarises it.
- Agents can use `memory_search` and `memory_record_lesson` when memory is enabled.
- Context briefs are bounded by `contextBudgetTokens` (~4 characters per token).
- `examples/04-memoria` and `scripts/e2e_memory.py` verify persistence, injection, filters,
  automatic failure lessons and API usage.
- MCP servers accept HTTP/Streamable HTTP and custom headers with `${VAR}` expansion, enabling
  hosted APIs such as Keenable (`X-API-Key`) without storing secrets in the project.
- `examples/05-matematica-com-memoria` wires a Keenable research vertex to a mathematics writer
  that uses project memory and delivers Markdown.
- Documentation now covers the AMG SQLite store, memory tools/budget/metrics, the new example and
  the headless `arestrix-cli` (`run`, `gen`, CI, exit codes and troubleshooting).
- AI Gateway records memory impact per request (`memory_enabled`, context chars, estimated memory
  tokens, agent/run) from native C++ headers and exposes it in `/v1/usage` and the usage report.
- The C++ agent emits one `usage` telemetry event per run, so the Standalone Runner diagnostics
  receive real prompt/completion/total tokens and memory context without Python or JS parsers.
- Memory runtime now records sanitized success/failure episodes, injected/used memory hits,
  retries and task outcomes. The brief compiler orders newer/higher-confidence lessons first and
  never emits partial Blackboard JSON.
- Studio **Global Defaults → Memory** now exposes Measurement / A-B mode and metric recording; the
  `ARESTRIX_MEMORY_DISABLE` / `ARESTRIX_MEMORY_METRICS` variables remain the automation fallback.
- `arestrix-cli` adds automation commands: `env set|reset|list|check`, `check`, `--project`,
  `--json`, `--timeout` and `--report`. Environment variables share the Studio's secure user store.
- `arestrix-cli doctor`, native `memory report`, `mcp list|test|tools` and
  `project info|graphs|validate` cover preflight, memory inspection, MCP diagnostics and project
  validation without Python or the Studio.
- `arestrix-cli` adds `--ci`, shell completion and sequential `run --batch` with checkpoint and
  `--resume`.
- Documentation now covers the instrumented memory (episodes, hits, outcomes, A/B, gateway impact),
  the complete CLI automation surface and native `memory report`.
- Legacy `AgentBlackboard`/`SemanticMemoryEngine` JSON files are imported into SQLite.
- `arestrix-cli --no-user-env` (and `ARESTRIX_DISABLE_USER_ENV=1`) skips the persisted user
  credential store, so CI and hermetic tests use only the explicit process environment.
- On Windows, `arestrix.exe` now hides the console window when launched outside a terminal
  (double-click or shortcut). It keeps the console attached when launched from a terminal and always
  mirrors the backend log to `%LOCALAPPDATA%\Arestrix\logs\studio.log` (rotated at 5 MB).
- Agents can call agents declared in the graph through dashed **call edges**. The runtime exposes
  `call_agent` only for the declared targets, returns the callee's answer synchronously, and enforces
  `maxCalls`, `ARESTRIX_MAX_CALL_DEPTH` and `ARESTRIX_MAX_TOTAL_CALLS`. Call targets are callable-only
  vertices and never become scheduled Taskflow tasks.
- The graph schema adds `EdgeKind`/`CallSettings`, the agent `call` output port, dashed violet
  rendering, an Inspector **Delegation** section and call-graph validation.
- `examples/06-chamada-agente` and the examples E2E cover a coordinator calling a specialist,
  including the `call_agent` tool, the call result and the output artifact.
- The graph editor can author **interaction** vertices: a safe form schema (text, textarea, number,
  boolean, choice, multi-choice, date), channel, timeout, who answers and a sensitive-answer flag,
  with a rose card and an Inspector form builder.
- The interaction runtime validates the form and reads headless answers from `--answers`
  (`ARESTRIX_INTERACTION_ANSWERS`), writes `.arestrix/out/<nodeId>.txt`/`.json`, fails closed without
  a channel, and can be invoked by an agent through a call edge.
- `arestrix-cli run --answers <file.json>` and `examples/07-interacao` cover the headless flow,
  including the fail-closed case.
- Studio runs interactions through a bidirectional stdin/stdout host channel: the runtime emits
  `[ARX_INTERACTION]`, the Studio opens a safe form modal and answers through the
  `answer_interaction` RPC. Timeout, cancel and `fail`/`default`/`abort` policies are enforced.
- The interaction modal builds controls from the declared field types with DOM/textContent only;
  model-generated HTML/JavaScript is never rendered. Sensitive text fields are masked.
- The Studio Runner panel shows **Aguardando resposta** while an interaction is pending and resumes
  the status when it closes.
- `arestrix-cli run` prompts field by field in an interactive terminal (`:q` cancels); piped/non-TTY
  runs without `--answers` still fail closed. CLI and Studio use the same host protocol; exported
  runners need an interactive host or `ARESTRIX_INTERACTION_ANSWERS`.
- Every interaction attempt is audited at
  `.arestrix/runs/<runId>/interactions/<requestId>.json` with form, answers, channel, timestamps and
  `answeredBy`; sensitive values stay out of telemetry/logs. `runner_manifest.json` lists interaction
  requirements and warns when an exported runner has no interactive host.
- The examples E2E verifies the audit file for both answered and fail-closed interactions.
- Interaction forms can be generated by the vertex (`schemaSource: "vertex"`): a model receives the
  markdown context, `inputContext` and bounded artifact contents, returns a JSON schema, and the
  runtime validates ids/types/labels/options/limits before showing it. Invalid schemas or model
  failures apply `generator.fallback` (`fail` or `free_text`); HTML/JS is never rendered.
- The Inspector now edits schema source, generator provider/model/temperature/fallback and context
  artifacts; the modal lists artifacts and masks sensitive text fields.
- `examples/08-formulario-gerado` and the examples E2E cover a generated form, its audit, artifact
  context and the `free_text` fallback when the model returns an invalid schema.
- **Parallel delegation (phase 4A):** when a model requests several `call_agent` calls in the same
  turn, the Agent loop executes them concurrently and returns the tool results in the requested
  order; depth and call budgets are inherited per thread. Mixed turns stay sequential and
  `ARESTRIX_PARALLEL_CALLS=0` disables the parallel path.
- `examples/09-chamadas-paralelas` and the E2E cover two specialists delegated in one turn, with the
  call graph still closed to the declared targets.
- **Callable subflow (phase 4B):** a `subflow` target with a `childGraph` is compiled into a native
  function in the same executable. The runtime registers it, passes the call input as `inputContext`
  to child agents/interactions, runs the nested graph and returns the child output artifact. Nested
  call edges/subflows are rejected in v1.
- `examples/10-subflow-chamavel` and the E2E cover a coordinator calling a subflow, the nested worker
  receiving the call input, the child artifact and the returned text.
- **Flow Call vertex (phase 4C):** the new `call` vertex executes a declared callable target inside
  the Taskflow flow. It has exactly one outgoing call edge, gathers a fixed/previous/file/none input,
  invokes the closed-world runtime synchronously, writes `.arestrix/out/<call-id>.txt` and hands the
  answer to the next vertex. It does not expose `call_agent` to a model.
- `examples/11-call-vertex` and the E2E cover a preparer, the Call vertex and the called specialist,
  including the input crossing the flow boundary and the exported answer.
- **Call notifications (phase 4D):** completed/failed calls publish a non-blocking notification to
  `.arestrix/runs/<runId>/notifications.jsonl` and to the `notification` telemetry event; the Studio
  shows it as a toast. Notifications carry IDs/status/metadata, never input or output, and can be
  disabled per call edge or with `ARESTRIX_NOTIFICATIONS=0`. Calls remain synchronous in v1.
- **Asynchronous calls (phase 4E):** when a call edge allows async, `call_agent` accepts
  `async: true`, starts the target in the background and returns a pending `callId`; the agent polls
  with `call_result`, which returns `pending` or the final JSON. Async is opt-in per edge, can be
  disabled with `ARESTRIX_ASYNC_CALLS=0`, and pending calls are drained before process exit.
- `examples/12-chamadas-assincronas` and the E2E cover a coordinator starting, polling and delivering
  an async specialist result.
- **Open trace (phase 4F):** every run writes `.arestrix/runs/<runId>/trace.json` with tasks, calls
  (including parent/child call IDs), interactions, status and timing, never input/output. The Studio
  loads the latest trace after the run, highlights traversed dashed call edges and prints a compact
  call tree in the console. The E2E asserts the trace records the async specialist call.
- **Release gate (phase 5A):** `scripts/release_check.py` runs the canonical `dev.py --full --e2e`
  gate from a clean tree and generates `release/release-manifest.json`, `SHA256SUMS`, `SBOM.json` and
  `release-report.json`. `release_manifest.py` hashes the actual binaries/dist/runtime files and
  inventories native submodules and npm components. The Windows signing script now includes
  `arestrix-gateway.exe`.
- **Portable package (phase 5B1):** `scripts/package_release.py` stages the Studio binaries, UI,
  CppCore sources, runtime library, Taskflow/simdjson headers, examples and documentation in the
  layout expected by `locateRuntime`/`BuildService`. It runs a CLI smoke test, writes
  `package-manifest.json` and package-local `SHA256SUMS`, copies the SBOM and creates a ZIP or
  `.tar.gz`. MSI/MSIX installers remain for 5B2.
- **Database disaster recovery and Git sync safety:** binary SQLite databases are excluded from Git
  tracking in accordance with GitHub Acceptable Use Policies; `DatabaseBackupService` exports clean
  text SQL dumps (`storage/database.sql`) and cognitive memory snapshots (`storage/memory.dump.json`)
  on shutdown, and automatically restores them upon loading projects or cloning repositories.

## [1.5.0-beta.1] - 2026-10-19

Beta 1.5 focuses on local AI models and enterprise usage governance.

### Added

- Pre-approved GGUF model catalog with resumable downloads, SHA-256 verification and per-model
  provenance (`verifiedAt`, `verifiedWith`). Qwen2.5 7B/14B passed real tool-calling tests.
- Managed local runtime: on-demand llama.cpp download/extraction, native `llama-server` router mode,
  generated preset, loopback-only binding, ephemeral API key, health checks and logs.
- Hardware detection (RAM, CPU threads, GPUs/VRAM), model recommendation, VRAM-aware `--models-max`
  and automatic CPU fallback when the primary backend fails to start.
- Runtime version upgrades with cleanup of old versions, local asset validation and a Windows
  Authenticode signing script.
- Local Models screen with runtime install/start/stop, per-model download/verify/delete, quick setup
  for the recommended model and "Use in Assistant".
- On-prem `arestrix-gateway`: OpenAI/Anthropic-compatible proxy with virtual keys, budgets by
  key/project/user/provider/model, rate limits, usage ledger, Prometheus metrics and fail-closed
  runner integration.
- AI Gateway settings in Global Defaults, plus an enterprise policy lock
  (`ARESTRIX_AI_GATEWAY_POLICY=locked`).
- Mistral provider support (API, Studio, vertex settings and gateway route).
- `dev.py` verification modes: `--test-all`, `--check`, `--gateway-smoke`, `--e2e` and `--full`;
  a fake-upstream HTTP smoke test for the gateway.

### Changed

- Version and documentation banners moved to Beta 1.5 (`1.5.0-beta.1`).
- The `third_party/webui` submodule was replaced by `third_party/FastWebUI`
  (https://github.com/frankalcantara/FastWebUI), a faster, API-compatible fork of WebUI
  (`2.5.0-beta.4`). `CMakeLists.txt`, `dev.py` and the license check were updated accordingly; on
  Windows the build now also compiles `src/webview/win32_wv2.cpp`.- Hosted providers can be routed through the AI Gateway; local providers (`local`/`jev`) remain
  direct and exempt from budgets.

### Known limitations

- Linux end-to-end validation and CI remain pending.
- Final distribution (remote signed catalog, installer packaging) remains
  pending and depends on external key/certificate decisions.
- `arestrix-gateway` is single-node SQLite, without streaming, web admin or SSO; TLS is delegated to
  a reverse proxy.
- Pricing for unknown models defaults to zero; operators must maintain the price table. Token budgets
  still apply.
- A signed remote catalog (Ed25519/minisign) is not implemented yet; the catalog is embedded in the
  signed application binary.

## [1.0.0-beta.1] - 2026-10-19

First public beta of Arestrix Studio and the native C++20 pipeline compiler.

### Added

- Visual Studio canvas for designing multi-agent pipelines as a directed graph.
- Native C++20 / Taskflow code generation and compilation from the visual graph.
- Standalone runner export with execution timeline, diagnostics and telemetry.
- Model Context Protocol (MCP) client with a tool registry and per-vertex tool selection.
- Local/OpenAI-compatible model endpoints (Ollama, LM Studio, llama.cpp, vLLM) configurable per
  project and per vertex, with native model discovery. No inference runtime is bundled or started.
- Projects, workspaces, persistent memory, local skills and skill catalogs.
- Bilingual interface and documentation (`en-US` and `pt-BR`).
- Worked examples covering an SVG agent pipeline, support triage and a composed
  "project of projects" workflow.
- Automated test suites for the frontend, the C++ runtime and the examples.

### Security

- Credential resolution through Windows DPAPI and Azure Key Vault / Managed Identity.
- SHA-256 HMAC integrity manifest verified at runner startup (fail-closed).
- Sandbox confinement for tool-assisted file operations.
- Pre-commit secret scanning and third-party license verification.

### Changed

- Repository versioning is now centralized in `version.txt` and checked by
  `npm run check:version`.
- Repository governance files and GitHub collaboration templates were added.
- Documentation was reorganized under `docs/`, with a bilingual hub, semantic file names,
  version banners and separate product, quality and security sections.
- READMEs were shortened to focus on what the project is, how to run it and where to find the
  detailed documentation.
- Screenshots were converted to WebP and resized to reduce repository and page weight.

### Known limitations

- Binaries generated from a graph currently target Windows. The Studio itself runs on
  Windows and Linux.
- Beta APIs, project formats and command-line flags may change before general availability.
- Third-party license verification is automated; a consolidated `THIRD_PARTY_NOTICES.md`
  is planned for a follow-up release.
- The `braces` advisory documented in `docs/security/dependency-advisories.md` affects the build chain only;
  no fixed release is available upstream yet.

[2.3.0-beta.2]: https://github.com/frankalcantara/Arestrix/releases/tag/v2.3.0-beta.2
[2.3.0-beta.1]: https://github.com/frankalcantara/Arestrix/releases/tag/v2.3.0-beta.1
[2.2.0-beta.1]: https://github.com/frankalcantara/Arestrix/releases/tag/v2.2.0-beta.1
[2.1.0-beta.1]: https://github.com/frankalcantara/Arestrix/releases/tag/v2.1.0-beta.1
[2.0.0-beta.1]: https://github.com/frankalcantara/Arestrix/releases/tag/v2.0.0-beta.1
[1.5.0-beta.1]: https://github.com/frankalcantara/Arestrix/releases/tag/v1.5.0-beta.1
[1.0.0-beta.1]: https://github.com/frankalcantara/Arestrix/releases/tag/v1.0.0-beta.1
