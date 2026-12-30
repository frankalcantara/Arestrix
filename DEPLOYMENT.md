# Enterprise Deployment Guide

[Português (Brasil)](DEPLOYMENT.pt-BR.md) · [Documentation Hub](docs/README.md) · [Release Gate](docs/en/release.md)

> **Audience:** Enterprise IT, Network Administrators, DevSecOps and Endpoint Engineering (Intune / SCCM / Active Directory GPO / AppLocker / WDAC).
>
> **Zero barrier for open-source users:** Every enterprise signing and packaging mechanism below is **strictly opt-in**. Developers and individual users can clone, build (`python CppCore/dev.py`) and run Arestrix or compile pipelines without certificates, WiX Toolset, or administrative rights.

---

## 1. Responsibility Model

Arestrix is MIT-licensed open-source software in C++20. Organizations typically use Arestrix in two ways:

1. **Compiling Arestrix itself internally** (`arestrix.exe`, `arestrix-cli.exe`, `arestrix-gateway.exe`, `arestrix-memory.exe`, `arestrix-mcp-biblioteca.exe`) for engineering workstations and CI/CD servers.
2. **Using Arestrix to generate standalone pipeline executables** (`pipeline_app.exe` exported as `<runner>.exe`) for internal distribution to end-user workstations.

Because any recompilation or customization invalidates upstream digital signatures, **Authenticode code signing and internal distribution remain under the organization's PKI and IT controls**. The repository provides native CMake hooks, Windows resource/manifest embedding, reproducible build flags, CPack WiX MSI generation, and Intune/SCCM packaging scripts so IT teams can integrate their internal CA without patching Arestrix.

---

## 2. Windows Metadata, Execution Manifest and Reproducible Builds

To minimize false positives from Windows Defender, corporate EDR solutions, and Windows UAC installer-detection heuristics, Arestrix embeds standard PE metadata automatically on Windows builds (for both Arestrix binaries and generated pipeline executables):

### 2.1 Version Metadata (`VERSIONINFO` / `.rc`)

- **Arestrix executables (`CMakeLists.txt` + `CppCore/resources/version.rc.in`):** Every Windows executable (`arestrix.exe`, `arestrix-cli.exe`, `arestrix-gateway.exe`, `arestrix-memory.exe`, `arestrix-mcp-biblioteca.exe`) embeds `FileDescription`, `ProductName`, `CompanyName`, `FileVersion`, `ProductVersion`, `InternalName`, `OriginalFilename` and `LegalCopyright` derived from `version.txt`.
  - Enterprises compiling internally may optionally customize publisher metadata for internal inventory/EDR policies:
    ```powershell
    cmake -S . -B build -G Ninja `
      -DARESTRIX_COMPANY_NAME="Contoso IT" `
      -DARESTRIX_PRODUCT_NAME="Arestrix (Internal)" `
      -DARESTRIX_LEGAL_COPYRIGHT="Internal Build - Contoso"
    ```
- **Generated pipeline executables (`BuildService.cpp`):** When compiling a graph with MSVC, Arestrix automatically generates and links `pipeline_app.rc` (`VS_VERSION_INFO`) populated from `arestrix.project.json` (`runner.title`/`name`, `runner.version`/`version`, `runner.packaging.publisher`, `runner.outputName`) with safe fallbacks. This also allows `intune_detection_rule.ps1` to verify installed versions via `VersionInfo.ProductVersion`.

### 2.2 Execution Manifest (`app.manifest` — Least Privilege)

- **Arestrix executables (`CppCore/resources/app.manifest`)** and **generated pipeline executables (`BuildService.cpp`)** both embed an explicit XML application manifest declaring:
  - `<requestedExecutionLevel level="asInvoker" uiAccess="false"/>` — prevents Windows Installer Detection heuristics from triggering unexpected UAC elevation prompts on non-admin workstations (even when a runner is named e.g. `update_reports.exe` or `setup_audit.exe`).
  - Windows 10/11 `<compatibility>` GUID (`{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}`).
  - `<longPathAware>true</longPathAware>`.

### 2.3 Reproducible Builds

Enabled by default (`-DARESTRIX_REPRODUCIBLE_BUILD=ON`) to strip local workstation paths and timestamps from binaries, simplifying SHA-256 hash auditing for SecOps teams:

| Compiler | Active Flags | Opt-out |
| :--- | :--- | :--- |
| **MSVC (Arestrix CMake)** | `/Brepro` (compiler & linker), `/PDBALTPATH:%_PDB%`, and on VS 2022+ (`MSVC_VERSION >= 1930`) `/experimental:deterministic` + `/pathmap:<src>=.` + `/pathmap:<build>=build` | `-DARESTRIX_REPRODUCIBLE_BUILD=OFF` (or `dev.py --no-reproducible`) |
| **GCC / Clang (Arestrix CMake)** | `-ffile-prefix-map=<src>=.` and `-ffile-prefix-map=<build>=build` | `-DARESTRIX_REPRODUCIBLE_BUILD=OFF` |
| **Generated Runners (`BuildService`)** | MSVC: `/Brepro` + `/PDBALTPATH:%_PDB%`; GCC/Clang: `-ffile-prefix-map` | Set env `ARESTRIX_REPRODUCIBLE_BUILD=0` |

---

## 3. Authenticode Code Signing

### 3.1 Build-Time Signing Hooks in CMake (Opt-In)

Signing is **disabled by default** (`-DARESTRIX_SIGN_BINARIES=OFF`). When enabled, CMake invokes [`cmake/sign_binary.cmake`](cmake/sign_binary.cmake) as a `POST_BUILD` step on every Windows executable **before** copying binaries to the repository root.

> **Security rule:** PFX passwords are read **exclusively** from the `ARESTRIX_SIGN_PFX_PASSWORD` environment variable at build time and are never written into `CMakeCache.txt` or `build.ninja`.

#### Option A: Certificate in Windows Certificate Store (Recommended for CI/HSM/AD CS)

```powershell
$env:ARESTRIX_SIGN_THUMBPRINT    = "0123456789ABCDEF0123456789ABCDEF01234567"
$env:ARESTRIX_SIGN_TIMESTAMP_URL = "http://timestamp.digicert.com" # or internal RFC 3161 TSA

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DARESTRIX_SIGN_BINARIES=ON `
  -DARESTRIX_SIGN_CERT_STORE=My `
  -DARESTRIX_SIGN_MACHINE_STORE=OFF
cmake --build build
```

You can also trigger the same hook through `dev.py`:

```powershell
$env:ARESTRIX_SIGN_THUMBPRINT = "0123456789ABCDEF0123456789ABCDEF01234567"
python CppCore/dev.py --no-run --sign
```

#### Option B: `.pfx` File + Password via Environment Variable

```powershell
$env:ARESTRIX_SIGN_PFX           = "C:\secure\corp-codesign.pfx"
$env:ARESTRIX_SIGN_PFX_PASSWORD  = "<secret-from-vault>"
$env:ARESTRIX_SIGN_TIMESTAMP_URL = "http://tsa.internal.corp/rfc3161"

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DARESTRIX_SIGN_BINARIES=ON
cmake --build build
```

#### Option C: Air-Gapped / Offline Networks

Set `ARESTRIX_SIGN_TIMESTAMP_URL` to `NONE` (or empty string) to omit `/tr`, and optionally set `-DARESTRIX_SIGN_VERIFY=OFF` if the build host does not yet trust the internal root CA:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DARESTRIX_SIGN_BINARIES=ON `
  -DARESTRIX_SIGN_THUMBPRINT="0123456789ABCDEF..." `
  -DARESTRIX_SIGN_TIMESTAMP_URL=NONE `
  -DARESTRIX_SIGN_VERIFY=OFF
cmake --build build
```

#### Summary of Signing Variables (CMake & PowerShell Scripts)

| Variable | Default | Purpose |
| :--- | :--- | :--- |
| `ARESTRIX_SIGN_BINARIES` (CMake) | `OFF` | Enables `POST_BUILD` Authenticode signing for Arestrix executables. |
| `ARESTRIX_SIGN_THUMBPRINT` | *(empty)* | SHA-1 thumbprint of the signing certificate in the Windows store (`/sha1`). |
| `ARESTRIX_SIGN_PFX` | *(empty)* | Path to a `.pfx` file (`/f`). Used when thumbprint is empty. |
| `ARESTRIX_SIGN_PFX_PASSWORD` (env only) | *(empty)* | Password for `.pfx` (`/p`). Never persisted in CMake cache. |
| `ARESTRIX_SIGN_TIMESTAMP_URL` | `http://timestamp.digicert.com` | RFC 3161 TSA URL (`/tr`). Set to `NONE` or `""` for air-gapped signing. |
| `ARESTRIX_SIGN_CERT_STORE` | `My` | Certificate store name (`/s`). |
| `ARESTRIX_SIGN_MACHINE_STORE` | `OFF` | Adds `/sm` to read from `LocalMachine\<store>` instead of `CurrentUser`. |
| `ARESTRIX_SIGN_VERIFY` | `ON` | Runs `signtool verify /pa /v` after signing. |
| `ARESTRIX_SIGNTOOL_EXECUTABLE` (CMake) | *(auto-detected)* | Explicit path to `signtool.exe` (auto-searches `PATH` and Windows Kits 10). |

### 3.2 Batch Signing Existing Binaries and Generated Runners

Use [`scripts/sign-windows.ps1`](scripts/sign-windows.ps1) to batch-sign Arestrix binaries, MSI installers, optional local runtime binaries, or exported standalone runner folders:

```powershell
# 1. Batch-sign all built Arestrix executables
$env:ARESTRIX_SIGN_THUMBPRINT    = "0123456789ABCDEF0123456789ABCDEF01234567"
$env:ARESTRIX_SIGN_TIMESTAMP_URL = "http://tsa.internal.corp/rfc3161"
pwsh scripts/sign-windows.ps1

# 2. Batch-sign an exported standalone runner directory (.exe + .msi + .msix)
$runnerArtifacts = Get-ChildItem -Path ".\my-project\dist\runner" -Include "*.exe","*.msi","*.msix" -Recurse |
    Select-Object -ExpandProperty FullName
pwsh scripts/sign-windows.ps1 -Path $runnerArtifacts

# 3. Also sign optional local llama.cpp runtime files
pwsh scripts/sign-windows.ps1 -RuntimePath "$env:LOCALAPPDATA\Arestrix\runtime"
```

### 3.3 Complementary Cryptographic Integrity (Ed25519 Runner Manifest)

In addition to Windows Authenticode PE signing, Arestrix supports Ed25519 manifest signing for exported standalone runners (`runner_manifest.json` + `runner_manifest.json.sig`):

- At export time: set `ARESTRIX_RUNNER_SIGNING_KEY` (or `ARESTRIX_RUNNER_SIGNING_KEY_FILE`) with a 32-byte hex Ed25519 seed.
- At Studio compile time: optionally embed the trusted public key via `-DARESTRIX_RUNNER_TRUST_ANCHOR=<64-hex-pubkey>`.
- Verification CLI: `arestrix-cli verify-runner <runner_manifest.json> --public-key <hex> --required`.

---

## 4. Enterprise Packaging & Silent Deployment (MSI / MSIX / Intune / SCCM / GPO)

### 4.1 Generating an Arestrix `.msi` Installer via CPack + WiX

Prerequisites: build the frontend (`npm ci && npm run build`), build the native targets with CMake, and have **WiX Toolset** (`candle.exe`/`light.exe` or WiX v3/v4 supported by CMake's WIX generator) installed on the packaging machine.

```powershell
# 1. Build frontend and native C++20 targets (optionally with signing enabled)
npm ci
npm run build
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DARESTRIX_SIGN_BINARIES=ON `
  -DARESTRIX_COMPANY_NAME="Contoso IT" `
  -DARESTRIX_CPACK_WIX_INSTALL_SCOPE=perMachine
cmake --build build

# 2. Generate the MSI installer with CPack
cpack --config build/CPackConfig.cmake -G WIX -B release

# 3. Sign the generated MSI with the same corporate certificate
$msi = Get-ChildItem release\Arestrix-*.msi | Sort-Object LastWriteTime -Descending | Select-Object -First 1
pwsh scripts/sign-windows.ps1 -Path $msi.FullName
```

> **Note:** Set `-DARESTRIX_CPACK_WIX_INSTALL_SCOPE=perUser` if you prefer per-user MSI installation without elevation, or override `-DARESTRIX_CPACK_WIX_UPGRADE_GUID=<GUID>` if you maintain a separate internal fork.

#### Silent Deployment of Arestrix MSI (Intune / SCCM / Active Directory GPO)

```cmd
:: Silent per-machine install with verbose log
msiexec.exe /i "Arestrix-2.10.0-win64.msi" /qn /norestart ALLUSERS=1 /l*v "%TEMP%\arestrix_install.log"

:: Silent uninstall
msiexec.exe /x "Arestrix-2.10.0-win64.msi" /qn /norestart /l*v "%TEMP%\arestrix_uninstall.log"
```

### 4.2 Packaging Exported Standalone Runners (MSI / MSIX + Intune)

When exporting a project with `runner.packaging.format` set to `"msi-installer"` or `"msix-package"`, Arestrix generates the complete packaging kit inside the runner output folder (`dist/runner/`):

- **MSI (`msi-installer`):** `installer.wxs`, `build_msi.ps1`, `build_msi.bat`, `intune_detection_rule.ps1`, `intune_install_command.txt`, `SHA256SUMS`.
  - Running `pwsh build_msi.ps1` compiles `<AppId>.msi`. If `ARESTRIX_SIGN_THUMBPRINT` or `ARESTRIX_SIGN_PFX` is set in the environment, `build_msi.ps1` automatically signs **both** the runner `.exe` (before embedding) and the resulting `.msi`.
  - Default silent deployment command:
    ```cmd
    msiexec.exe /i "<AppId>.msi" /qn ALLUSERS=1 /norestart /l*v "%TEMP%\<AppId>_install.log"
    ```
- **MSIX (`msix-package`):** `AppxManifest.xml`, `package_msix.ps1`, `intune_detection_rule.ps1`, `SHA256SUMS`.
  - Running `pwsh package_msix.ps1` packs `<AppId>.msix` via `MakeAppx.exe` and signs it automatically when `ARESTRIX_SIGN_THUMBPRINT` or `ARESTRIX_SIGN_PFX` is set.
- **Intune Detection Rule:** Upload the generated `intune_detection_rule.ps1` as a custom PowerShell detection script. It verifies both the installed binary's embedded `VersionInfo.ProductVersion` and the Windows Uninstall registry keys.

### 4.3 Optional Corporate Policy Enforcement via GPO / MDM

To lock all workstations and runners onto your on-prem `arestrix-gateway` (blocking direct calls to external AI providers):

```text
ARESTRIX_AI_GATEWAY_URL=https://gateway.internal.corp
ARESTRIX_AI_GATEWAY_KEY=av_<virtual-key>
ARESTRIX_REQUIRE_AI_GATEWAY=1
ARESTRIX_AI_GATEWAY_POLICY=locked
```

Combine these machine environment variables with firewall egress restrictions allowing workstations to reach only `gateway.internal.corp:443`.

---

## 5. Runtime Network Matrix (Firewall & Proxy Rules)

Arestrix does **not** phone home, collect analytics, or upload crash reports. Every network connection is either loopback-only or initiated by an explicit configuration.

### 5.1 Local Listening Ports (Inbound)

| Binary / Process | Bind Address & Port | Protocol | Exposure | Notes |
| :--- | :--- | :--- | :--- | :--- |
| `arestrix.exe` (Studio) | `127.0.0.1:<ephemeral>` | HTTP / WebSocket | Loopback only | Embedded FastWebUI/CivetWeb bridge to Edge WebView2 (Windows) or WebKitGTK (Linux). |
| `llama-server.exe` (managed local LLM, optional) | `127.0.0.1:<ephemeral>` | HTTP | Loopback only | Started only when user enables the managed local runtime. |
| `arestrix-gateway.exe` (optional) | `127.0.0.1:8787` (default; configurable) | HTTP | Loopback by default | Place behind a TLS reverse proxy (nginx/Caddy/IIS) for LAN/corporate deployment. |
| `arestrix-memory.exe serve` (optional) | `127.0.0.1:8790` (default; `--host`/`--port`) | HTTP (`/mcp` + REST) | Loopback by default | Requires Bearer token (`ARESTRIX_INSTITUTION_TOKENS` or `--tokens-file`). Use TLS reverse proxy for LAN. |
| `arestrix-memory.exe mcp` / `arestrix-mcp-biblioteca.exe` | None | stdio (JSON-RPC) | Local IPC only | No sockets opened. |

### 5.2 Outbound Connections (Egress)

| Feature | Destination | Protocol / Port | When Active |
| :--- | :--- | :--- | :--- |
| **Corporate AI Gateway** | Configured `ARESTRIX_AI_GATEWAY_URL` | HTTPS / TCP 443 (or custom) | Recommended corporate topology; eliminates direct provider egress from workstations. |
| **Direct AI Providers** | Configured provider endpoints (`api.openai.com`, `api.anthropic.com`, `generativelanguage.googleapis.com`, `api.deepseek.com`, `api.groq.com`, `api.mistral.ai`, etc.) | HTTPS / TCP 443 | Only when direct provider mode is used (not behind `arestrix-gateway`). |
| **External Local LLM** | `http://localhost:11434/v1` (or `LOCAL_LLM_BASE_URL`) | HTTP / TCP 11434 | Only when an external OpenAI-compatible local server (e.g., Ollama) is configured. |
| **Azure Key Vault (optional)** | `https://<vault>.vault.azure.net` + IMDS `http://169.254.169.254` | HTTPS 443 / HTTP 80 | Only when `runner.vault.provider` is `azure-key-vault` or `hybrid`. |
| **Remote MCP Servers (optional)** | User/project-configured URLs | HTTPS 443 (SSE / Streamable HTTP) | Only for remote MCP servers explicitly approved in the workspace/project. |
| **Git Synchronization (optional)** | Configured Git remote (GitHub, GitLab, Azure DevOps, Bitbucket) | HTTPS 443 / SSH 22 | Only when project Git sync is enabled. |
| **On-Demand Model / Runtime Downloads** | `github.com`, `objects.githubusercontent.com`, `huggingface.co` | HTTPS / TCP 443 | Only when a user explicitly downloads llama.cpp, GGUF models, or Kompress prose weights. Can be blocked completely in air-gapped networks. |
| **Authenticode Timestamping (Build/CI only)** | `ARESTRIX_SIGN_TIMESTAMP_URL` (default `http://timestamp.digicert.com`) | HTTP/HTTPS (RFC 3161) | Build machines only when signing is enabled; disable with `NONE` in air-gapped CI. |

---

## 6. Runtime Disk Write Paths (AppLocker / WDAC / EDR Reference)

Use the table below to design **Publisher rules** (preferred, using your internal code-signing certificate) and minimal **Path rules / AV exclusions**:

| Purpose | Windows Path | Linux Path | Notes |
| :--- | :--- | :--- | :--- |
| **Arestrix install (CPack MSI, per-machine)** | `C:\Program Files\Arestrix\` | `/usr/lib/arestrix/` (`.deb`) | Read-only at runtime. Prefer Publisher allow-rule in AppLocker/WDAC. |
| **Arestrix install (Inno Setup, per-user)** | `%LOCALAPPDATA%\Programs\Arestrix\` | N/A | Read-only at runtime. |
| **Exported Runners (WiX MSI, per-machine)** | `C:\Program Files\Arestrix\Runners\<AppId>\` | Custom | Read-only binary directory; sign `<runner>.exe` for WDAC/AppLocker Publisher trust. |
| **Studio user configuration** | `%APPDATA%\Arestrix\studio.config.json` | `~/.config/arestrix/studio.config.json` (`$XDG_CONFIG_HOME`) | JSON preferences only; **never** stores API keys. |
| **Studio logs** | `%LOCALAPPDATA%\Arestrix\logs\studio.log` | `~/.local/state/arestrix/studio.log` (`$XDG_STATE_HOME`) | Rotated at 5 MB (`studio.log.1`). |
| **Local runtime, models & CCR cache** | `%LOCALAPPDATA%\Arestrix\{runtime,models,ccr}\` | `~/.local/share/arestrix/{runtime,models,ccr}/` (`$XDG_DATA_HOME`) | Overridable via `ARESTRIX_DATA_DIR`. Note: `runtime\` contains `llama-server.exe` if local models are used. |
| **Project compilation & runner build** | `<projectRoot>\.arestrix\build\` | `<projectRoot>/.arestrix/build/` | Studio/CLI writes `main.cpp`, `pipeline_app.rc`, `pipeline_app.manifest`, `pipeline_app.exe` here during development. **AppLocker/WDAC note:** Engineering workstations that compile pipelines need compiler/build-dir allowance; end-user workstations running pre-built signed runners do **not** compile and need no build-dir exclusion. |
| **Project memory & telemetry SQLite** | `<projectRoot>\.arestrix\memory\` | `<projectRoot>/.arestrix/memory/` | SQLite `.db`, `-wal`, `-shm` files. |
| **Agent sandboxed workspace** | `<projectRoot>\workspace\` | `<projectRoot>/workspace/` | Confined file read/write area for pipeline agents. |
| **Exported runner staging** | `<projectRoot>\dist\runner\` | `<projectRoot>/dist/runner/` | Default output of `Export Standalone Runner`. |
| **Windows Credential Manager (DPAPI)** | Windows Credential Vault (`Arestrix/<name>`) | N/A | Encrypted by OS DPAPI; never written to project files. |

---

## 7. Recommended Enterprise Rollout Checklist

1. **Build in CI:** Compile Arestrix with `-DARESTRIX_ENABLE_HARDENING=ON`, `-DARESTRIX_REPRODUCIBLE_BUILD=ON`, and `-DARESTRIX_SIGN_BINARIES=ON` using your corporate code-signing certificate.
2. **Package & Sign MSI:** Run `cpack --config build/CPackConfig.cmake -G WIX -B release` and sign the resulting `.msi`.
3. **Configure AppLocker / WDAC:** Create a **Publisher rule** trusting your internal Code Signing CA (preferred over broad path exclusions).
4. **Separate Developer vs. End-User Rings:**
   - **Developer workstations:** Install Arestrix Studio + MSVC Build Tools (to author and compile pipelines).
   - **End-user workstations:** Deploy only the signed **Standalone Runner MSI/MSIX** via Intune/SCCM/GPO — no compiler, no Studio, no local build directory needed.
5. **Enforce AI Gateway (optional):** Deploy `arestrix-gateway` behind an internal TLS reverse proxy and distribute `ARESTRIX_AI_GATEWAY_URL`, `ARESTRIX_REQUIRE_AI_GATEWAY=1`, and `ARESTRIX_AI_GATEWAY_POLICY=locked` via GPO/MDM.
6. **Audit Hashes & SBOM:** Retain `release/SHA256SUMS`, `release/SBOM.json`, and each runner's `SHA256SUMS` + `runner_manifest.json.sig` in your artifact repository.

---

## Related Documentation

- [Release gate and artifacts](docs/en/release.md) — release verification, portable archive, Inno Setup and `.deb`.
- [Security and governance model](docs/security/governance.md) — zero-secret core, sandboxing and threat model boundaries.
- [AI Gateway operator guide](CppCore/gateway/README.md) — virtual keys, budgets and Prometheus metrics.
- [Privacy policy](PRIVACY.md) — local-first storage and network transparency.
